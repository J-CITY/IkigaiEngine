#include "ribbonRenderer.h"
#include "coreModule/ecs/components/gpuParticleSystem3DComponent.h"
#include "coreModule/ecs/components/particleSystemComponent.h"
#include "coreModule/ecs/components/trailComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "renderModule/backends/interface/materialInterface.h"
#include "renderModule/backends/interface/meshInterface.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "renderModule/backends/meshFactory.h"
#include "renderModule/render.h"
#include "resourceModule/particleManager.h"
#include "ribbonMeshBuilder.h"
#include "sceneModule/scene.h"
#include <algorithm>

namespace IKIGAI::RENDER {
using namespace MATH;
namespace {
	struct Batch {
		const PARTICLES::Renderer* style = nullptr;
		const RESOURCES::ParticleAsset::DrawResources* resources = nullptr;
		std::vector<RibbonPoint> points = {};
		float depth = 0;
	};

	void gatherParticles(Batch& batch, const PARTICLES::EmitterDefinition& emitter, const PARTICLES::EmitterState<3>& state, Matrix4f world) {
		// A slot is recycled when a particle dies, so its array index is not its birth order.
		std::vector<const PARTICLES::Particle<3>*> particles;
		particles.reserve(state.particles.size());
		for (const auto& particle : state.particles) {
			particles.push_back(&particle);
		}
		const size_t count = std::min<size_t>(batch.style->ribbon.maxPoints, particles.size());
		std::partial_sort(particles.begin(), particles.begin() + count, particles.end(), [](auto* a, auto* b) { return a->id > b->id; });
		float scale = 1.f;
		if (emitter.local) {
			for (int axis = 0; axis < 3; ++axis) {
				const auto length = Vector3f::Length({ world(0, axis), world(1, axis), world(2, axis) });
				if (!emitter.inheritScale && length > 1e-8f) {
					for (int row = 0; row < 3; ++row) {
						world(row, axis) /= length;
					}
				}
				if (axis == 0 && emitter.inheritScale) {
					scale = length;
				}
			}
		}
		batch.points.reserve(count);
		for (size_t i = count; i > 0; --i) {
			const auto& p = *particles[i - 1];
			Vector3f position = { p.position[0] + p.offset[0], p.position[1] + p.offset[1], p.position[2] + p.offset[2] };
			if (emitter.local) {
				const auto v = world * Vector4f(position.x, position.y, position.z, 1);
				position = { v.x, v.y, v.z };
			}
			const float premultiply = batch.style->blend == PARTICLES::Blend::Premultiplied ? p.color[3] : 1.f;
			const Vector4f color = { p.color[0] * premultiply, p.color[1] * premultiply, p.color[2] * premultiply, p.color[3] };
			batch.points.push_back({ position, color, std::abs(p.size[0]) * scale });
		}
	}

	std::shared_ptr<MeshInterface> createRibbonMesh(const RibbonGeometry& geometry, const RESOURCES::ParticleAsset::DrawResources& resources) {
		// Use the portable particle shader. The CPU has already expanded the strip, so disable its billboard offsets.
		struct Quad {
			Vector3f right = {};
			Vector3f up = {};
			Vector4f region = {};
			Vector2f pivot = {};
		};
		const auto uv = resources.texture->getPieceUV(resources.piece);
		const std::vector<Quad> quads = { { {}, {}, { uv.mX, 1 - uv.mY, uv.mW, -uv.mH }, {} } };
		MeshData data;
		data.vertexCount = geometry.vertices.size();
		data.indices = geometry.indices;
		data.layout.streams = { { 0, sizeof(RibbonVertex), VertexInputRate::PerVertex }, { 1, sizeof(Quad), VertexInputRate::PerInstance } };
		data.layout.attributes = { { 0, 0, VertexFormat::Float2, offsetof(RibbonVertex, uv) },
			{ 1, 0, VertexFormat::Float3, offsetof(RibbonVertex, position) }, { 2, 1, VertexFormat::Float3, offsetof(Quad, right) },
			{ 3, 1, VertexFormat::Float3, offsetof(Quad, up) }, { 4, 0, VertexFormat::Float4, offsetof(RibbonVertex, color) },
			{ 5, 1, VertexFormat::Float4, offsetof(Quad, region) }, { 6, 1, VertexFormat::Float2, offsetof(Quad, pivot) } };
		data.streams = { VertexStreamData::From(0, geometry.vertices), VertexStreamData::From(1, quads) };
		return CreateMesh(data);
	}
	void gatherRibbons(
		std::vector<Batch>& batches, const PARTICLES::Runtime<3>& runtime, const RESOURCES::ParticleAsset& asset, const Matrix4f& transform) {
		for (size_t i = 0; i < runtime.emitters().size(); ++i) {
			const auto& emitter = runtime.definition().emitters[i];
			const auto& state = runtime.emitters()[i];
			if (!emitter.renderer.ribbon.enabled || state.particles.size() < 2) {
				continue;
			}
			auto& batch = batches.emplace_back();
			batch.style = &emitter.renderer;
			batch.resources = &asset.renderers[i];
			gatherParticles(batch, emitter, state, transform);
		}
	}
	void drawBatches(std::vector<Batch>& batches, Renderer& renderer, const Matrix4f& view, const Matrix4f& projection) {
		if (batches.empty()) {
			return;
		}
		const auto worldView = Matrix4f::Transpose(view);
		auto inverseView = Matrix4f::Inverse(worldView);
		const Vector3f forward { inverseView(0, 2), inverseView(1, 2), inverseView(2, 2) };
		for (auto& batch : batches) {
			const auto& point = batch.points[batch.points.size() / 2].position;
			batch.depth = -(worldView * Vector4f(point.x, point.y, point.z, 1)).z;
		}
		std::stable_sort(batches.begin(), batches.end(), [](const Batch& a, const Batch& b) {
			if (a.style->layer != b.style->layer) {
				return a.style->layer < b.style->layer;
			}
			if (a.style->order != b.style->order) {
				return a.style->order < b.style->order;
			}
			return a.depth > b.depth;
		});
		const auto ubo = renderer.createUniformBuffer<Matrix4f>(projection);
		renderer.resetScissor();
		for (const auto& batch : batches) {
			const auto& style = *batch.style;
			const auto& resources = *batch.resources;
			if (!resources.material || !resources.texture) {
				continue;
			}
			const auto mesh = buildRibbonMesh(batch.points, style.ribbon, forward);
			if (mesh.indices.empty()) {
				continue;
			}
			renderer.setShader(resources.material->getShader());
			resources.material->bind(resources.texture, true);
			renderer.setUniformBuffer("engine_Particles", ubo);
			renderer.setTexture("Image", resources.texture);
			renderer.setCull(CullFace::NONE);
			renderer.setDepth({ style.depthTest ? DepthFunction::LESS_EQUAL : DepthFunction::ALWAYS, false });
			switch (style.blend) {
			case PARTICLES::Blend::Additive:
				renderer.setBlending({ BlendMode::SRC_ALPHA, BlendMode::ONE });
				break;
			case PARTICLES::Blend::Premultiplied:
				renderer.setBlending({ BlendMode::ONE, BlendMode::ONE_MINUS_SRC_ALPHA });
				break;
			case PARTICLES::Blend::Alpha:
				renderer.setBlending({ BlendMode::SRC_ALPHA, BlendMode::ONE_MINUS_SRC_ALPHA, BlendMode::ONE, BlendMode::ONE_MINUS_SRC_ALPHA });
				break;
			}
			renderer.draw(createRibbonMesh(mesh, resources), PrimitiveMode::TRIANGLES, 1);
		}
		renderer.resetBlending();
		renderer.resetDepth();
	}
}
void RibbonRenderer::drawWorld(SCENE_SYSTEM::Scene& scene, Renderer& renderer, const Matrix4f& view, const Matrix4f& projection) {
	std::vector<Batch> batches;
	auto& components = *scene.getWorld().getComponentManager();
	const auto visible
		= [&](auto& component) { return component.obj->getIsActive() && component.obj->getIsVisible() && scene.getObjectIndex(component.obj.get()); };
	components.forEach<ECS::TrailComponent>([&](ECS::Entity, ECS::TrailComponent& trail) {
		if (!trail.isEnabled() || trail.history().size() < 2 || !visible(trail)) {
			return;
		}
		const auto& asset = trail.renderAsset();
		auto& batch = batches.emplace_back();
		batch.style = &asset.definition->emitters.front().renderer;
		batch.resources = &asset.renderers.front();
		batch.points.reserve(trail.history().size());
		for (const auto& sample : trail.history()) {
			const auto key = trail.evaluate(sample);
			batch.points.push_back({ sample.position, key.Color, key.Width * trail.width() });
		}
	});
	const auto gather = [&](ECS::Entity, auto& component) {
		const auto* runtime = component.runtime();
		if (!runtime || !component.asset() || !visible(component)) {
			return;
		}
		gatherRibbons(batches, *runtime, *component.asset(), component.obj->getTransform()->getWorldMatrix());
	};
	components.forEach<ECS::ParticleSystem3DComponent>(gather);
	components.forEach<ECS::GpuParticleSystem3DComponent>(gather);
	drawBatches(batches, renderer, view, projection);
}
void RibbonRenderer::drawPreview(const PARTICLES::Runtime<3>& runtime, const RESOURCES::ParticleAsset& asset, Renderer& renderer,
	const Matrix4f& transform, const Matrix4f& view, const Matrix4f& projection) {
	std::vector<Batch> batches;
	gatherRibbons(batches, runtime, asset, transform);
	drawBatches(batches, renderer, view, projection);
}
}
