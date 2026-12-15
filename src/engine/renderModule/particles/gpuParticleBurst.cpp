#include "gpuParticleBurst.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "renderModule/backends/meshFactory.h"
#include "renderModule/render.h"
#include "resourceModule/shaderManager.h"
#include <algorithm>
#include <cmath>

namespace IKIGAI::RENDER {
using namespace PARTICLES;
namespace {
	constexpr double Step = Runtime<3>::Step;
	// Matches hashBits in ballistic.glsl. The highest lifetime stratum determines completion without a readback.
	uint32_t hashBits(uint32_t value) {
		value ^= value >> 16;
		value *= 0x7feb352du;
		value ^= value >> 15;
		value *= 0x846ca68bu;
		return value ^ (value >> 16);
	}
	float lifetimeSample(uint32_t slot, uint32_t count, uint32_t key) {
		float jitter = float(hashBits(slot ^ key) >> 8) * (1.f / 16777216.f);
		return (float(slot) + jitter) / float(count);
	}
	bool bounded(const Source& s) {
		return s.mode == SourceMode::Constant || s.mode == SourceMode::Uniform;
	}
	bool zero(const Source& s) {
		return s.mode == SourceMode::Constant && s.min == Value {};
	}
	std::string incompatibility(const Definition& definition) {
		if (definition.dimension != 3 || definition.emitters.size() != 1) {
			return "requires one 3D emitter";
		}
		const auto& e = definition.emitters.front();
		if (e.effects.particleBudget || e.effects.lodEnd > 0 || e.renderer.impactDecal || e.effects.hasForces() || e.effects.collision
			|| e.effects.distanceEmission || e.effects.prewarm > 0 || e.renderer.ribbon.enabled || e.renderer.softDistance > 0
			|| e.renderer.distortion > 0 || e.renderer.lighting != Lighting::Unlit || e.renderer.maxDistance > 0 || e.renderer.frustumCulling
			|| !e.renderer.sortByDepth) {
			return "requires stateful simulation or extended rendering";
		}
		if (!definition.parameters.empty() || !e.events.empty() || e.eventsOnly) {
			return "parameters or event routing";
		}
		if (e.local || !e.inheritScale || e.inheritVelocity != 0 || e.kinematic) {
			return "simulation space or inherited motion";
		}
		if (e.renderer.screen || !e.renderer.mesh.empty() || !e.renderer.material.empty() || e.renderer.blend != Blend::Additive
			|| e.renderer.alignment == Alignment::AxisLocked || e.renderer.columns != 1 || e.renderer.rows != 1) {
			return "requires a standard additive world billboard";
		}
		if (e.bursts.size() != 1 || e.bursts[0].time != 0 || e.bursts[0].interval != 0 || !e.bursts[0].count || !e.capacity || !zero(e.rate)
			|| e.delay != 0) {
			return "requires one burst at the start of each cycle";
		}
		if (e.spawn.size() != 3 || e.spawn[0].type != ModuleType::Shape || e.spawn[1].type != ModuleType::Initialize
			|| e.spawn[2].type != ModuleType::RadialVelocity) {
			return "unsupported spawn module sequence";
		}
		const auto& shape = e.spawn[0].shape;
		const auto& init = e.spawn[1];
		if (shape.type != ShapeType::Sphere || shape.rotation != Value {} || shape.radius <= 0) {
			return "requires an unrotated sphere";
		}
		if (!bounded(init.lifetime) || !bounded(e.spawn[2].value) || !zero(init.velocity) || !zero(init.rotation)
			|| init.size.mode != SourceMode::Constant || init.color.mode != SourceMode::Constant) {
			return "unsupported spawn value source";
		}
		if (e.update.size() != 2 || e.update[0].type != ModuleType::Acceleration || e.update[0].value.mode != SourceMode::Constant
			|| e.update[1].type != ModuleType::IntegrateMotion) {
			return "requires constant acceleration followed by motion integration";
		}
		const double ticks = e.duration / Step;
		if (ticks < 1 || ticks > UINT32_MAX || std::abs(ticks - std::round(ticks)) > 1e-6 || init.lifetime.max[0] > e.duration) {
			return "requires non-overlapping bursts on fixed-step boundaries";
		}
		return {};
	}
	struct alignas(16) SimulationUniform {
		MATH::Matrix4f birth = {};
		Value accelerationAge = {};
		Value offsetRadius = {};
		Value ranges = {};
		std::array<uint32_t, 4> counts = {};
	};
	struct alignas(16) DrawUniform {
		MATH::Matrix4f projection = {};
		Value right = {};
		Value up = {};
		Value forward = {};
		Value sizePivot = {};
		Value color = {};
		Value region = {};
	};
	static_assert(sizeof(SimulationUniform) == 128 && sizeof(DrawUniform) == 160);
}
struct GpuParticleBurst::Program {
	SimulationUniform simulation = {};
	DrawUniform draw = {};
	std::shared_ptr<ShaderInterface> compute = {};
	std::shared_ptr<ShaderInterface> billboard = {};
	std::shared_ptr<MeshInterface> quad = {};
	uint32_t cycleTicks = 0;
	uint32_t cycles = 0;
	uint64_t emitterKey = 0;
	bool depthTest = true;
};
struct GpuParticleBurst::Buffers {
	std::shared_ptr<StorageBufferInterface> instances = {};
	std::shared_ptr<StorageBufferInterface> arguments = {};
	std::shared_ptr<UniformBufferInterface> simulation = {};
};
std::optional<GpuParticleBurst> GpuParticleBurst::create(const Definition& definition, uint64_t seed, std::string& reason) {
	reason = incompatibility(definition);
	if (!reason.empty()) {
		if (!definition.emitters.empty()) {
			reason = definition.emitters.front().id + ": " + reason;
		}
		return {};
	}
	const auto& e = definition.emitters.front();
	if (!RESOURCES::ServiceManager::Check<Renderer>()) {
		reason = e.id + ": renderer unavailable";
		return {};
	}
	auto& renderer = RESOURCES::ServiceManager::Get<Renderer>();
	const auto features = renderer.gpuFeatures();
	const auto count = std::min(e.capacity, e.bursts.front().count);
	const bool compactOnGpu = features.Compute && features.DrawIndirect && features.BufferUsageFlags && features.BufferTransfer
		&& renderer.getDriver()->supportsVertexPulling() && (count - 1) / 64 + 1 <= features.MaxComputeWorkGroupCountX;
	auto program = std::make_shared<Program>();
	try {
		auto& shaders = RESOURCES::ServiceManager::Get<RESOURCES::ShaderLoader>();
		if (compactOnGpu) {
			program->compute = shaders.loadResource("/shaders/particles/burst.shader");
		}
		program->billboard = shaders.loadResource(compactOnGpu ? "/shaders/particles/billboard.shader" : "/shaders/particles/ballistic.shader");
		if ((compactOnGpu && !program->compute) || !program->billboard) {
			throw std::runtime_error("missing particle shader");
		}
		MeshData quad;
		const std::vector<MATH::Vector2f> corners = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
		quad.vertexCount = 4;
		const std::array<uint32_t, 6> indices = { 0, 1, 2, 2, 3, 0 };
		quad.indices = indices;
		quad.layout.streams = { { 0, sizeof(MATH::Vector2f), VertexInputRate::PerVertex } };
		quad.layout.attributes = { { 0, 0, VertexFormat::Float2, 0 } };
		quad.streams = { VertexStreamData::From(0, corners) };
		program->quad = CreateMesh(quad);
	} catch (const std::exception& error) {
		reason = e.id + ": " + error.what();
		return {};
	}
	const auto& shape = e.spawn[0].shape;
	const auto& init = e.spawn[1];
	const auto& radial = e.spawn[2].value;
	auto& sim = program->simulation;
	sim.accelerationAge = e.update.front().value.min;
	sim.offsetRadius = shape.offset;
	sim.offsetRadius[3] = shape.radius;
	sim.ranges = { init.lifetime.min[0], init.lifetime.max[0], radial.min[0], radial.max[0] };
	sim.counts = { count, 0, shape.surface ? 1u : 0u, 0 };
	program->draw.sizePivot = { init.size.min[0], init.size.min[1], e.renderer.pivot.x, e.renderer.pivot.y };
	program->draw.color = init.color.min;
	program->draw.forward[3] = e.renderer.alignment == Alignment::Velocity ? 1.f : 0.f;
	program->depthTest = e.renderer.depthTest;
	program->cycles = e.loops;
	program->cycleTicks = uint32_t(std::llround(e.duration / Step));
	program->emitterKey = hash(e.id);
	GpuParticleBurst result;
	result.mProgram = std::move(program);
	result.restart(seed);
	return result;
}
void GpuParticleBurst::restart(uint64_t seed) {
	mSeed = seed;
	mTick = 0;
	mNextCycle = 0;
	mBirthTick = 0;
	mLastLifetime = 0;
	mAccumulator = 0;
	mDirty = true;
	mState = State::Playing;
	mResume = State::Playing;
}
void GpuParticleBurst::play() {
	if (mState == State::Complete || mState == State::Draining) {
		restart(mSeed);
	}
	else {
		resume();
	}
}
void GpuParticleBurst::pause() {
	if (mState == State::Playing || mState == State::Draining) {
		mResume = mState;
		mState = State::Paused;
	}
}
void GpuParticleBurst::resume() {
	if (mState == State::Paused) {
		mState = mResume;
	}
}
void GpuParticleBurst::stop(bool clear) {
	mAccumulator = 0;
	if (clear) {
		mLastLifetime = 0;
	}
	mState = isAlive() ? State::Draining : State::Complete;
}
bool GpuParticleBurst::isComplete() const {
	return mState == State::Complete;
}
bool GpuParticleBurst::isAlive() const {
	return float(double(mTick - mBirthTick) * Step) < mLastLifetime;
}
void GpuParticleBurst::tick(double dt, const MATH::Matrix4f& transform) {
	if (!std::isfinite(dt) || dt < 0) {
		throw std::invalid_argument("Invalid particle dt");
	}
	if (mState == State::Paused || isComplete()) {
		return;
	}
	const double total = mAccumulator + dt;
	mAccumulator = total > 8 * Step ? 8 * Step + std::fmod(total - 8 * Step, Step) : total;
	const auto steps = std::min(8u, uint32_t((mAccumulator + 1e-10) / Step));
	mAccumulator = std::max(0., mAccumulator - steps * Step);
	mTick += steps;
	uint64_t cycle = mTick / mProgram->cycleTicks;
	if (mProgram->cycles) {
		cycle = std::min(cycle, uint64_t(mProgram->cycles - 1));
	}
	if (mState == State::Playing && cycle >= mNextCycle) {
		mBirthTick = cycle * mProgram->cycleTicks;
		mNextCycle = cycle + 1;
		mBirthTransform = transform;
		uint64_t key = mSeed ^ mProgram->emitterKey;
		mBurstKey = hashBits(uint32_t(key) ^ hashBits(uint32_t(key >> 32)) ^ hashBits(uint32_t(cycle)) ^ uint32_t(cycle >> 32));
		const auto& sim = mProgram->simulation;
		const auto count = sim.counts[0];
		mLastLifetime = sim.ranges[0] + (sim.ranges[1] - sim.ranges[0]) * lifetimeSample(count - 1, count, mBurstKey);
		mDirty = true;
	}
	mDirty |= steps != 0;
	if (!isAlive() && (mState == State::Draining || (mProgram->cycles && mTick >= uint64_t(mProgram->cycles) * mProgram->cycleTicks))) {
		mState = State::Complete;
	}
}
MATH::Vector3f GpuParticleBurst::origin() const {
	const auto point = mBirthTransform * MATH::Vector4f(0, 0, 0, 1);
	return { point.x, point.y, point.z };
}
void GpuParticleBurst::prepare(Renderer& renderer) {
	if (!isAlive() || !mDirty) {
		return;
	}
	auto sim = mProgram->simulation;
	sim.birth = MATH::Matrix4f::Transpose(mBirthTransform);
	sim.counts[1] = mBurstKey;
	sim.accelerationAge[3] = float(double(mTick - mBirthTick) * Step);
	if (!mProgram->compute) {
		if (mBuffers.use_count() != 1) {
			mBuffers = std::make_shared<Buffers>();
		}
		mBuffers->simulation = renderer.createUniformBuffer(sim);
		mDirty = false;
		return;
	}
	// ECS copies share the last immutable snapshot until either copy advances.
	if (mBuffers.use_count() != 1) {
		auto buffers = std::make_shared<Buffers>();
		buffers->instances = renderer.createStorageBuffer(nullptr, sim.counts[0], 2 * sizeof(Value), BufferUsage::STORAGE);
		const DrawIndexedIndirectCommand initial { 6, 0, 0, 0, 0 };
		buffers->arguments
			= renderer.createStorageBuffer(&initial, 1, sizeof(initial), BufferUsage::STORAGE | BufferUsage::INDIRECT | BufferUsage::TRANSFER_DST);
		mBuffers = std::move(buffers);
	}
	else {
		renderer.fillBuffer(mBuffers->arguments, offsetof(DrawIndexedIndirectCommand, InstanceCount), sizeof(uint32_t), 0);
	}
	renderer.setShader(mProgram->compute);
	renderer.setStorageBuffer(0, mBuffers->instances);
	renderer.setStorageBuffer(1, mBuffers->arguments);
	renderer.setUniformBuffer(3, renderer.createUniformBuffer(sim));
	renderer.dispatch((sim.counts[0] - 1) / 64 + 1, 1, 1);
	mDirty = false;
}
void GpuParticleBurst::draw(Renderer& renderer, const MATH::Matrix4f& view, const MATH::Matrix4f& projection,
	const std::shared_ptr<TextureInterface>& texture, const std::string& piece) const {
	if (!isAlive() || !mBuffers || !texture) {
		return;
	}
	auto uniforms = mProgram->draw;
	uniforms.projection = projection;
	auto camera = MATH::Matrix4f::Inverse(MATH::Matrix4f::Transpose(view));
	auto birth = mBirthTransform;
	for (int axis = 0; axis < 3; ++axis) {
		uniforms.right[axis] = camera(axis, 0);
		uniforms.up[axis] = camera(axis, 1);
		uniforms.forward[axis] = camera(axis, 2);
	}
	for (int axis = 0; axis < 2; ++axis) {
		const MATH::Vector3f basis { birth(0, axis), birth(1, axis), birth(2, axis) };
		uniforms.sizePivot[axis] *= MATH::Vector3f::Length(basis);
	}
	auto uv = texture->getPieceUV(piece);
	uniforms.region = { uv.mX, 1 - uv.mY, uv.mW, -uv.mH };
	renderer.setShader(mProgram->billboard);
	renderer.setUniformBuffer(2, renderer.createUniformBuffer(uniforms));
	renderer.setTexture(8, texture);
	renderer.setCull(CullFace::NONE);
	renderer.setDepth({ mProgram->depthTest ? DepthFunction::LESS_EQUAL : DepthFunction::ALWAYS, false });
	renderer.setBlending({ BlendMode::SRC_ALPHA, BlendMode::ONE });
	renderer.resetScissor();
	if (!mProgram->compute) {
		renderer.setUniformBuffer(3, mBuffers->simulation);
		renderer.draw(mProgram->quad, PrimitiveMode::TRIANGLES, mProgram->simulation.counts[0]);
		return;
	}
	renderer.setStorageBuffer(0, mBuffers->instances);
	renderer.setPrimitiveMode(PrimitiveMode::TRIANGLES);
	renderer.execute([mesh = mProgram->quad] { mesh->bind(); });
	renderer.drawIndexedIndirect(mBuffers->arguments, 0, 1, sizeof(DrawIndexedIndirectCommand));
	renderer.execute([mesh = mProgram->quad] { mesh->unbind(); });
}
}
