#include "particleRenderer.h"
#include "coreModule/ecs/components/environmentComponent.h"
#include "coreModule/ecs/components/gpuParticleSystem3DComponent.h"
#include "coreModule/ecs/components/particleSystemComponent.h"
#include "coreModule/gui/components/spriteComponent.h"
#include "renderModule/backends/interface/materialInterface.h"
#include "renderModule/backends/interface/meshInterface.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "renderModule/backends/meshFactory.h"
#include "renderModule/frustum.h"
#include "renderModule/light.h"
#include "renderModule/render.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/particleManager.h"
#include "ribbonRenderer.h"
#include "sceneModule/scene.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace IKIGAI::RENDER {
using namespace MATH;
struct ParticleRenderer::WorldView {
	const WorldInputs& inputs;
	const Matrix4f& projection;
	std::optional<Frustum> frustum = {};
	bool needsColor = false;
	bool needsDepth = false;
};
namespace {
	// Approximate each particle as an isotropic scatterer. This leaves custom fragment
	// coverage, flipbooks and sorted batching intact, even on backends without SSBOs.
	Vector3f particleLight(const ParticleRenderer::WorldInputs& world, PARTICLES::Lighting mode, const Vector3f& position) {
		const auto& environment = world.environment;
		const bool hasSky = environment.Atmosphere.x > .5f;
		Vector3f result { hasSky ? .06f + .32f * environment.CloudShape.w : .15f };
		constexpr float scatter = 1.f / (4.f * PI);
		if (hasSky && mode != PARTICLES::Lighting::Ambient) {
			result += Vector3f { environment.SunColor.x, environment.SunColor.y, environment.SunColor.z } * (environment.SunDirection.w * scatter);
		}
		for (size_t index = 0; index < world.lights.size(); ++index) {
			const auto& light = world.lights[index];
			if (light.type < 0 || light.intensity <= 0) {
				continue;
			}
			const Vector3f color = Vector3f { light.color[0], light.color[1], light.color[2] } * light.intensity;
			const auto type = static_cast<Light::Type>(light.type + 1);
			if (type == Light::Type::DIRECTIONAL) {
				if (mode != PARTICLES::Lighting::Ambient && (!hasSky || environment.Wind.w != float(index + 1))) {
					result += color * scatter;
				}
				continue;
			}
			const auto delta = position - Vector3f { light.pos[0], light.pos[1], light.pos[2] };
			if (type == Light::Type::AMBIENT_BOX) {
				if (std::abs(delta.x) <= std::abs(light.constant) && std::abs(delta.y) <= std::abs(light.linear)
					&& std::abs(delta.z) <= std::abs(light.quadratic)) {
					result += color;
				}
				continue;
			}
			if (type == Light::Type::AMBIENT_SPHERE) {
				if (Vector3f::Length(delta) <= light.constant) {
					result += color;
				}
				continue;
			}
			if (mode != PARTICLES::Lighting::Local || (type != Light::Type::POINT && type != Light::Type::SPOT)) {
				continue;
			}
			const float distance = Vector3f::Length(delta);
			if (light.radius > 0 && distance >= light.radius) {
				continue;
			}
			float attenuation = 1.f / std::max(.0001f, light.constant + distance * (light.linear + distance * light.quadratic));
			if (type == Light::Type::SPOT) {
				const float outer = std::cos(light.outerCutoff * PI / 180.f);
				const float inner = std::cos(light.cutoff * PI / 180.f);
				const Vector3f axis { light.forward[0], light.forward[1], light.forward[2] };
				const float cone = Vector3f::Dot(Vector3f::Normalize(axis), delta) / std::max(.0001f, distance);
				attenuation *= std::clamp((cone - outer) / std::max(.0001f, inner - outer), 0.f, 1.f);
			}
			result += color * (scatter * attenuation);
		}
		return result;
	}
}
template <int D, class C>
void ParticleRenderer::gather(
	const C& component, std::vector<Item>& items, bool screen, Matrix4f ownerTransform, Matrix4f view, const Matrix4f& correction, WorldView* world) {
	if (!component.runtime() || !component.asset()) {
		return;
	}
	const auto& runtime = *component.runtime();
	const auto& asset = *component.asset();
	auto camera = Matrix4f::Inverse(Matrix4f::Transpose(view));
	const Vector3f cameraRight { camera(0, 0), camera(1, 0), camera(2, 0) }, cameraUp { camera(0, 1), camera(1, 1), camera(2, 1) },
		cameraForward { camera(0, 2), camera(1, 2), camera(2, 2) };
	for (size_t i = 0; i < runtime.emitters().size(); ++i) {
		const auto& e = runtime.definition().emitters[i];
		const auto& r = e.renderer;
		if constexpr (D == 3) {
			const auto& drawResources = asset.renderers[i];
			if (world && r.impactDecal && drawResources.impactTexture && drawResources.impactMaterial) {
				const auto region = drawResources.impactTexture->getPieceUV(drawResources.impactPiece);
				for (const auto& stamp : runtime.emitters()[i].impacts) {
					Item mark {};
					mark.texture = drawResources.impactTexture;
					mark.material = drawResources.impactMaterial;
					mark.layer = r.layer;
					mark.order = r.order;
					mark.depthTest = true;
					const auto axis = std::abs(stamp.normal.y) > .95f ? Vector3f { 0, 0, 1 } : Vector3f { 0, 1, 0 };
					auto& quad = mark.instance;
					quad.origin = stamp.position + stamp.normal * .002f;
					quad.right = Vector3f::Normalize(Vector3f::Cross(axis, stamp.normal)) * r.decalSize;
					quad.up = Vector3f::Cross(stamp.normal, quad.right);
					quad.pivot = { .5f, .5f };
					quad.uv = { region.mX, 1.f - region.mY, region.mW, -region.mH };
					quad.color = { stamp.color[0], stamp.color[1], stamp.color[2], stamp.color[3] * std::max(0.f, 1 - stamp.age / r.decalLifetime) };
					if (r.sortByDepth) {
						mark.depth = -(Matrix4f::Transpose(view) * Vector4f(quad.origin.x, quad.origin.y, quad.origin.z, 1)).z;
					}
					items.push_back(std::move(mark));
				}
			}
		}
		if (r.screen != screen || r.ribbon.enabled) {
			continue;
		}
		auto transform = ownerTransform;
		const auto& resources = asset.renderers[i];
		if (!resources.texture || !resources.material) {
			continue;
		}
		if (world && r.frustumCulling && !world->frustum) {
			world->frustum.emplace().make(Matrix4f::Transpose(world->projection));
		}
		auto baseUV = resources.texture->getPieceUV(resources.piece);
		if (e.local && !e.inheritScale) {
			for (int c = 0; c < 3; ++c) {
				float length = 0;
				for (int row = 0; row < 3; ++row) {
					length += transform(row, c) * transform(row, c);
				}
				length = std::sqrt(length);
				if (length > 1e-8f) {
					for (int row = 0; row < 3; ++row) {
						transform(row, c) /= length;
					}
				}
			}
		}
		const auto start = items.size();
		for (const auto& p : runtime.emitters()[i].particles) {
			Item item;
			item.texture = resources.texture;
			item.material = resources.material;
			item.mesh = resources.mesh;
			item.layer = r.layer;
			item.order = r.order;
			item.blend = int(r.blend);
			item.depthTest = r.depthTest;
			item.softDistance = r.softDistance;
			item.distortion = r.distortion;
			auto& instance = item.instance;
			Vector3f position { p.position[0] + p.offset[0], p.position[1] + p.offset[1], p.planeZ };
			Vector3f velocity { p.velocity[0], p.velocity[1], 0 };
			if constexpr (D == 3) {
				position.z = p.position[2] + p.offset[2];
				velocity.z = p.velocity[2];
			}
			if (e.local) {
				const auto v = transform * Vector4f(position.x, position.y, position.z, 1);
				position = { v.x, v.y, v.z };
				const auto speed = transform * Vector4f(velocity.x, velocity.y, velocity.z, 0);
				velocity = { speed.x, speed.y, speed.z };
			}
			else if (screen) {
				const auto v = correction * Vector4f(position.x, position.y, position.z, 1);
				position = { v.x, v.y, v.z };
			}
			instance.origin = position;
			Vector3f right { 1, 0, 0 }, up { 0, 1, 0 };
			if constexpr (D == 3) {
				right = cameraRight;
				up = cameraUp;
				if (r.alignment == PARTICLES::Alignment::AxisLocked) {
					up = { 0, 1, 0 };
					right = Vector3f::Normalize(Vector3f::Cross(up, cameraForward));
					if (Vector3f::Length(right) < 1e-6f) {
						right = cameraRight;
					}
				}
				if (r.alignment == PARTICLES::Alignment::Velocity && Vector3f::Length(velocity) > 1e-6f) {
					const auto projected = cameraRight * Vector3f::Dot(velocity, cameraRight) + cameraUp * Vector3f::Dot(velocity, cameraUp);
					if (Vector3f::Length(projected) > 1e-6f) {
						up = Vector3f::Normalize(projected);
						right = Vector3f::Normalize(Vector3f::Cross(up, cameraForward));
					}
				}
			}
			else if (e.local) {
				right = { transform(0, 0), transform(1, 0), transform(2, 0) };
				up = { transform(0, 1), transform(1, 1), transform(2, 1) };
			}
			else if (screen) {
				auto matrix = correction;
				right = { matrix(0, 0), matrix(1, 0), matrix(2, 0) };
				up = { matrix(0, 1), matrix(1, 1), matrix(2, 1) };
			}
			const float angle = p.rotation * PI / 180, c = std::cos(angle), s = std::sin(angle);
			const auto originalRight = right;
			right = right * c + up * s;
			up = up * c - originalRight * s;
			float sx = p.size[0], sy = p.size[1];
			if constexpr (D == 3) {
				if (e.local && e.inheritScale) {
					float x = 0, y = 0;
					for (int row = 0; row < 3; ++row) {
						x += transform(row, 0) * transform(row, 0);
						y += transform(row, 1) * transform(row, 1);
					}
					sx *= std::sqrt(x);
					sy *= std::sqrt(y);
				}
			}
			instance.right = right * sx;
			instance.up = up * sy;
			if constexpr (D == 3) {
				if (item.mesh) {
					auto matrix = PARTICLES::meshTransform(p, e, ownerTransform);
					position = instance.origin = { matrix(0, 3), matrix(1, 3), matrix(2, 3) };
					instance.right = { matrix(0, 0), matrix(1, 0), matrix(2, 0) };
					instance.up = { matrix(0, 1), matrix(1, 1), matrix(2, 1) };
					instance.forward = { matrix(0, 2), matrix(1, 2), matrix(2, 2) };
				}
			}
			instance.pivot = r.pivot;
			float alpha = p.color[3];
			if (world && r.maxDistance > 0) {
				const float distance = Vector3f::Length(position - Vector3f { camera(0, 3), camera(1, 3), camera(2, 3) });
				if (distance >= r.maxDistance) {
					continue;
				}
				if (r.fadeStart > 0 && distance > r.fadeStart) {
					alpha *= (r.maxDistance - distance) / (r.maxDistance - r.fadeStart);
				}
			}
			if (world && r.frustumCulling) {
				// Enclose off-centre pivots and non-uniformly scaled mesh axes conservatively.
				float radius = Vector3f::Length(instance.right) * (.5f + std::abs(r.pivot.x - .5f))
					+ Vector3f::Length(instance.up) * (.5f + std::abs(r.pivot.y - .5f));
				if (item.mesh) {
					const auto& bounds = item.mesh->getBoundingSphere();
					radius = (Vector3f::Length(bounds.position) + bounds.radius)
						* (Vector3f::Length(instance.right) + Vector3f::Length(instance.up) + Vector3f::Length(instance.forward));
				}
				if (!world->frustum->sphereInFrustum(position.x, position.y, position.z, radius)) {
					continue;
				}
			}
			const auto light
				= world && r.lighting != PARTICLES::Lighting::Unlit ? particleLight(world->inputs, r.lighting, position) : Vector3f { 1.f };
			const float premultiply = r.blend == PARTICLES::Blend::Premultiplied ? alpha : 1;
			instance.color = { p.color[0] * premultiply * light.x, p.color[1] * premultiply * light.y, p.color[2] * premultiply * light.z, alpha };
			const int frames = r.columns * r.rows, frame = int(std::clamp(p.frame, 0.f, float(frames - 1)));
			const float width = baseUV.mW / r.columns, height = baseUV.mH / r.rows;
			instance.uv = { baseUV.mX + (frame % r.columns) * width, 1 - baseUV.mY - (frame / r.columns) * height, width, -height };
			if (r.sortByDepth) {
				item.depth = -(Matrix4f::Transpose(view) * Vector4f(position.x, position.y, position.z, 1)).z;
			}
			items.push_back(std::move(item));
		}
		if (world && items.size() != start) {
			world->needsDepth |= r.softDistance > 0;
			world->needsColor |= r.distortion != 0;
		}
	}
}
void ParticleRenderer::drawScreen(
	ECS::Object& object, Renderer& renderer, const Matrix4f& projection, const Scissor& clip, bool clipped, const Matrix4f& correction) {
	std::vector<Item> items;
	const auto transform = correction * object.getTransform()->getTransform().getWorldMatrix();
	if (auto c = object.getComponent<ECS::ParticleSystem2DComponent>()) {
		gather<2>(*c, items, true, transform, Matrix4f::Identity, correction);
	}
	if (auto c = object.getComponent<ECS::SpriteParticleComponent>()) {
		gather<2>(*c, items, true, transform, Matrix4f::Identity, correction);
	}
	draw(items, renderer, projection, clip, clipped);
}
template <int D>
void ParticleRenderer::drawPreview(const PARTICLES::Runtime<D>& simulation, const RESOURCES::ParticleAsset& resources, Renderer& renderer,
	const Matrix4f& transform, const Matrix4f& view, const Matrix4f& projection) {
	if (resources.definition.get() != &simulation.definition() || resources.renderers.size() != simulation.emitters().size()) {
		throw std::invalid_argument("Particle preview asset does not match simulation");
	}
	struct Source {
		const PARTICLES::Runtime<D>* simulation;
		const RESOURCES::ParticleAsset* resources;
		auto runtime() const {
			return simulation;
		}
		auto asset() const {
			return resources;
		}
	} source { &simulation, &resources };
	std::vector<Item> items;
	gather<D>(source, items, false, transform, view);
	draw(items, renderer, projection, {}, false, {}, view);
	if constexpr (D == 3) {
		RibbonRenderer::drawPreview(simulation, resources, renderer, transform, view, projection);
	}
	else {
		items.clear();
		gather<D>(source, items, true, transform, view);
		if (!items.empty()) {
			// Screen emitters use positive Y down. Keep the preview pan unchanged.
			auto screenProjection = projection;
			screenProjection(1, 1) *= -1.f;
			const auto world = mStatistics;
			draw(items, renderer, screenProjection, {}, false);
			mStatistics.draws += world.draws;
			mStatistics.particles += world.particles;
			mStatistics.uploadBytes += world.uploadBytes;
		}
	}
}
template void ParticleRenderer::drawPreview<2>(const PARTICLES::Runtime<2>& simulation, const RESOURCES::ParticleAsset& resources, Renderer& renderer,
	const Matrix4f& transform, const Matrix4f& view, const Matrix4f& projection);
template void ParticleRenderer::drawPreview<3>(const PARTICLES::Runtime<3>& simulation, const RESOURCES::ParticleAsset& resources, Renderer& renderer,
	const Matrix4f& transform, const Matrix4f& view, const Matrix4f& projection);
void ParticleRenderer::prepareGpuBursts(SCENE_SYSTEM::Scene& scene, Renderer& renderer) {
	scene.getWorld().getComponentManager()->forEach<ECS::GpuParticleSystem3DComponent>([&](ECS::Entity, auto& component) {
		if (component.gpu() && component.obj->getIsActive() && component.obj->getIsVisible() && scene.getObjectIndex(component.obj.get())) {
			component.gpu()->prepare(renderer);
		}
	});
}
void ParticleRenderer::drawWorld(
	SCENE_SYSTEM::Scene& scene, Renderer& renderer, const Matrix4f& view, const Matrix4f& projection, const WorldInputs& world) {
	WorldView frame { world, projection };
	std::vector<Item> items;
	for (const auto& object : scene.getObjects()) {
		if (object->getIsActive() && object->getIsVisible()) {
			const auto transform = object->getTransform()->getTransform().getWorldMatrix();
			if (auto c = object->getComponent<ECS::ParticleSystem2DComponent>()) {
				gather<2>(*c, items, false, transform, view, Matrix4f::Identity, &frame);
			}
			if (auto c = object->getComponent<ECS::GpuParticleSystem3DComponent>()) {
				if (auto* gpu = c->gpu(); gpu && gpu->isAlive()) {
					const auto& emitter = c->asset()->definition->emitters.front();
					Item item;
					item.gpuComponent = c.get();
					item.layer = emitter.renderer.layer;
					item.order = emitter.renderer.order;
					const auto origin = gpu->origin();
					item.depth = -(Matrix4f::Transpose(view) * Vector4f(origin.x, origin.y, origin.z, 1)).z;
					items.push_back(std::move(item));
				}
				else if (c->runtime()) {
					gather<3>(*c, items, false, transform, view, Matrix4f::Identity, &frame);
				}
			}
			if (auto c = object->getComponent<ECS::ParticleSystem3DComponent>()) {
				gather<3>(*c, items, false, transform, view, Matrix4f::Identity, &frame);
			}
			if (auto c = object->getComponent<ECS::SpriteParticleComponent>()) {
				gather<2>(*c, items, false, transform, view, Matrix4f::Identity, &frame);
			}
		}
	}
	draw(items, renderer, projection, {}, false, {}, view, &frame);
	RibbonRenderer::drawWorld(scene, renderer, view, projection);
}

// End the attachment pass before sampling it. Keep a single immutable snapshot
// per pass, so overlapping particles never read the target they are writing.
void ParticleRenderer::capture(Renderer& renderer, const WorldInputs& world, const std::shared_ptr<TextureInterface>& source, bool depth) {
	auto& copy = depth ? mDepthCopy : mColorCopy;
	const auto format
		= depth ? PixelFormat::R_FLOAT : (source->getFormat() == PixelFormat::RGBA_INT ? PixelFormat::RGBA_INT : PixelFormat::RGBA_FLOAT);
	if (!copy || copy->getWidth() != source->getWidth() || copy->getHeight() != source->getHeight()
		|| copy->getTextures().front()->getFormat() != format) {
		TextureResource resource {};
		resource.width = int(source->getWidth());
		resource.height = int(source->getHeight());
		resource.channels = depth ? 1 : 4;
		resource.pixelType = format;
		resource.isFloat = format != PixelFormat::RGBA_INT;
		resource.minFilter = resource.magFilter = depth ? MinMagFilter::NEAREST : MinMagFilter::LINEAR;
		resource.useMipmap = false;
		copy = renderer.createFrameBuffer({ renderer.createTexture(resource) }, nullptr);
	}
	if (!mCopyMaterial) {
		mCopyMaterial = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource("/materials/render/portable/copy.mat");
	}
	renderer.setFrameBuffer(copy);
	renderer.resetScissor();
	renderer.resetBlending();
	renderer.setCull(CullFace::NONE);
	renderer.setDepth({ DepthFunction::ALWAYS, false });
	renderer.setShader(mCopyMaterial->getShader());
	mCopyMaterial->bind(source, true);
	renderer.setUniformBuffer(0, world.engine);
	renderer.setUniformBuffer(3, world.frame);
	renderer.setTexture("Scene", source);
	renderer.draw(world.fullscreen, PrimitiveMode::TRIANGLES, 1);
	++mStatistics.draws;
}
void ParticleRenderer::drawWeather(ECS::EnvironmentComponent& environment, Renderer& renderer, const Matrix4f& view, const Matrix4f& projection,
	std::shared_ptr<TextureInterface> fallback, std::shared_ptr<TextureInterface> sceneDepth) {
	if (environment.weather().particles().empty()) {
		return;
	}
	if (!mWeatherMaterial) {
		mWeatherMaterial = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource("/materials/weather/precipitation.mat");
	}
	const auto worldView = Matrix4f::Transpose(view);
	auto inverseView = Matrix4f::Inverse(worldView);
	const Vector3f cameraRight { inverseView(0, 0), inverseView(1, 0), inverseView(2, 0) };
	const Vector3f cameraUp { inverseView(0, 1), inverseView(1, 1), inverseView(2, 1) };
	const Vector3f cameraForward { inverseView(0, 2), inverseView(1, 2), inverseView(2, 2) };
	std::vector<Item> items;
	items.reserve(environment.weather().particles().size());
	const float daylight = environment.runtime().gpu().CloudShape.w;
	for (const auto& particle : environment.weather().particles()) {
		if (particle.Lifetime <= 0) {
			continue;
		}
		Item item {};
		item.material = mWeatherMaterial;
		item.texture = fallback;
		item.depthTest = true;
		item.instance.origin = particle.Position;
		item.instance.pivot = { .5f, .5f };
		item.instance.uv = { float(particle.Kind) * 2, 0, 1, 1 };
		item.instance.right = cameraRight * particle.Size;
		item.instance.up = cameraUp * particle.Size;
		if (particle.Kind == 0) {
			const auto up = Vector3f::Normalize(particle.Velocity);
			auto right = Vector3f::Cross(up, cameraForward);
			if (right.dot(right) < 1e-6f) {
				right = cameraRight;
			}
			item.instance.right = Vector3f::Normalize(right) * particle.Size;
			item.instance.up = up * .65f;
		}
		float alpha = particle.Kind == 0 ? .4f : .85f;
		if (particle.Kind == 2) {
			alpha *= std::clamp(particle.Lifetime * 4, 0.0f, 1.0f);
		}
		const float light = .08f + daylight * .92f;
		item.instance.color = { light * .85f, light * .92f, light, alpha };
		item.depth = -(worldView * Vector4f(particle.Position.x, particle.Position.y, particle.Position.z, 1)).z;
		items.push_back(item);
	}
	draw(items, renderer, projection, {}, false, sceneDepth);
}
void ParticleRenderer::draw(std::vector<Item>& items, Renderer& renderer, const Matrix4f& projection, const Scissor& clip, bool clipped,
	std::shared_ptr<TextureInterface> sceneDepth, const Matrix4f& view, const WorldView* frame) {
	mStatistics = {};
	if (items.empty()) {
		return;
	}
	std::shared_ptr<TextureInterface> sceneColor;
	const auto* world = frame ? &frame->inputs : nullptr;
	if (world && (frame->needsDepth || frame->needsColor) && world->target && world->target->getMip() == 0) {
		const auto& target = *world->target;
		const auto& colors = target.getTextures();
		if (frame->needsDepth && target.getDepth() && target.getDepth()->getType() == TextureType::DEPTH) {
			capture(renderer, *world, target.getDepth(), true);
			sceneDepth = mDepthCopy->getTextures().front();
		}
		if (frame->needsColor && !colors.empty() && colors.front()->getType() == TextureType::TEXTURE_2D) {
			capture(renderer, *world, colors.front(), false);
			sceneColor = mColorCopy->getTextures().front();
		}
		if (sceneDepth || sceneColor) {
			renderer.setFrameBuffer(world->target);
			if (!mSurfaceMaterial) {
				mSurfaceMaterial = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource("/materials/particles/surface.mat");
			}
		}
	}
	std::stable_sort(items.begin(), items.end(), [](const auto& a, const auto& b) {
		if (a.layer != b.layer) {
			return a.layer < b.layer;
		}
		if (a.order != b.order) {
			return a.order < b.order;
		}
		return a.depth > b.depth;
	});
	const std::vector<Vector2f> corners { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
	const std::vector<uint32_t> indices { 0, 1, 2, 2, 3, 0 };
	const auto ubo = renderer.createUniformBuffer<Matrix4f>(projection);
	for (size_t i = 0; i < items.size();) {
		const auto& first = items[i];
		if (first.gpuComponent) {
			const auto& resources = first.gpuComponent->asset()->renderers.front();
			first.gpuComponent->gpu()->draw(renderer, view, projection, resources.texture, resources.piece);
			++mStatistics.draws;
			++i;
			continue;
		}
		size_t end = i + 1;
		while (end < items.size() && items[end].texture == first.texture && items[end].material == first.material && items[end].blend == first.blend
			&& items[end].depthTest == first.depthTest && items[end].mesh == first.mesh && items[end].distortion == first.distortion
			&& items[end].softDistance == first.softDistance) {
			++end;
		}
		std::vector<Instance> instances;
		instances.reserve(end - i);
		for (size_t k = i; k < end; ++k) {
			instances.push_back(items[k].instance);
		}
		MeshData data;
		data.vertexCount = 4;
		data.indices = indices;
		data.layout.streams = { { 0, sizeof(Vector2f), VertexInputRate::PerVertex }, { 1, sizeof(Instance), VertexInputRate::PerInstance } };
		data.layout.attributes = { { 0, 0, VertexFormat::Float2, 0 }, { 1, 1, VertexFormat::Float3, offsetof(Instance, origin) },
			{ 2, 1, VertexFormat::Float3, offsetof(Instance, right) }, { 3, 1, VertexFormat::Float3, offsetof(Instance, up) },
			{ 4, 1, VertexFormat::Float4, offsetof(Instance, color) }, { 5, 1, VertexFormat::Float4, offsetof(Instance, uv) },
			{ 6, 1, VertexFormat::Float2, offsetof(Instance, pivot) } };
		data.streams = { VertexStreamData::From(0, corners), VertexStreamData::From(1, instances) };
		if (first.mesh) {
			const auto& vertices = first.mesh->rayTracingVertices();
			data.vertexCount = vertices.size();
			data.indices = first.mesh->rayTracingIndices();
			data.layout.streams[0].stride = sizeof(Vertex);
			data.layout.attributes[0] = { 0, 0, VertexFormat::Float3, offsetof(Vertex, position) };
			data.layout.attributes.back() = { 7, 1, VertexFormat::Float3, offsetof(Instance, forward) };
			data.layout.attributes.push_back({ 8, 0, VertexFormat::Float2, offsetof(Vertex, texCoord) });
			data.streams[0] = VertexStreamData::From(0, vertices);
		}
		auto mesh = CreateMesh(data);
		const float softDistance = sceneDepth ? first.softDistance : 0.f;
		const float distortion = sceneColor ? first.distortion : 0.f;
		const bool surface = world && (softDistance > 0 || distortion != 0);
		const auto& material = surface ? mSurfaceMaterial : first.material;
		renderer.setShader(material->getShader());
		material->bind(first.texture, true);
		renderer.setUniformBuffer("engine_Particles", ubo);
		renderer.setTexture("Image", first.texture);
		if (surface) {
			renderer.setUniformBuffer("engine_UBO", world->engine);
			renderer.setUniformBuffer("engine_Frame", world->frame);
			const Vector4f settings { softDistance, distortion, first.blend == int(PARTICLES::Blend::Premultiplied) ? 1.f : 0.f, 0.f };
			renderer.setUniformBuffer("engine_ParticleSurface", renderer.createUniformBuffer(settings));
			renderer.setTexture("SceneDepth", sceneDepth ? sceneDepth : first.texture);
			renderer.setTexture("SceneColor", sceneColor ? sceneColor : first.texture);
		}
		else if (!world && sceneDepth) {
			renderer.setTexture("SceneDepth", sceneDepth);
		}
		renderer.setCull(CullFace::NONE);
		renderer.setDepth({ first.depthTest ? DepthFunction::LESS_EQUAL : DepthFunction::ALWAYS, false });
		if (first.blend == int(PARTICLES::Blend::Additive) && distortion == 0) {
			renderer.setBlending({ BlendMode::SRC_ALPHA, BlendMode::ONE });
		}
		else if (first.blend == int(PARTICLES::Blend::Premultiplied)) {
			renderer.setBlending({ BlendMode::ONE, BlendMode::ONE_MINUS_SRC_ALPHA });
		}
		else {
			renderer.setBlending({ BlendMode::SRC_ALPHA, BlendMode::ONE_MINUS_SRC_ALPHA, BlendMode::ONE, BlendMode::ONE_MINUS_SRC_ALPHA });
		}
		if (clipped) {
			renderer.setScissor(clip);
		}
		else {
			renderer.resetScissor();
		}
		renderer.draw(mesh, PrimitiveMode::TRIANGLES, uint32_t(instances.size()));
		mStatistics.particles += instances.size();
		mStatistics.uploadBytes += instances.size() * sizeof(Instance);
		++mStatistics.draws;
		i = end;
	}
	renderer.resetScissor();
	renderer.resetBlending();
	renderer.resetDepth();
}
}
