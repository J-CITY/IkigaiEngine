#include "coreModule/ecs/components/decalComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "renderModule/backends/interface/uniformBufferInterface.h"
#include "renderModule/gameRenderer.h"
#include "renderModule/render.h"
#include "sceneModule/scene.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace IKIGAI::RENDER {
namespace {
	constexpr size_t MaxDecals = 32;
	struct DecalGpu {
		MATH::Vector4f CenterOpacity {};
		MATH::Vector4f Right {};
		MATH::Vector4f Up {};
		MATH::Vector4f Facing {};
		MATH::Vector4f TintCosine {};
		MATH::Vector4f AtlasRect {};
		MATH::Vector4f Surface {};
	};
	struct DecalBatch {
		MATH::Vector4f Counts {};
		std::array<DecalGpu, MaxDecals> Decals {};
	};
	static_assert(sizeof(DecalBatch) == (1 + 7 * MaxDecals) * 16);
	struct VisibleDecal {
		DecalGpu Data {};
		float Distance = 0.f;
		int Priority = 0;
	};
}

void RenderGraphPipeline::configureProjectedDecals(Descriptor& descriptor) {
	const auto& settings = descriptor.ProjectedDecals;
	if (!settings.Enabled) {
		return;
	}
	auto& stages = descriptor.Stages;
	const auto geometry = std::ranges::find(stages, "Geometry", &PipelineStage::Descriptor::Name);
	// Optical materials resolve their MRTs to Lighting in a later diffusion pass.
	// Add emission to the resolved HDR target, regardless of the producer's stage name.
	const auto lighting = std::ranges::find(stages, "Lighting", &PipelineStage::Descriptor::FrameBuffer);
	const auto litFrame = std::ranges::find(descriptor.FrameBuffers, "Lighting", &FrameDesc::Name);
	const auto frame = std::ranges::find(descriptor.FrameBuffers, "Geometry", &FrameDesc::Name);
	if (descriptor.Graph.Enabled || frame == descriptor.FrameBuffers.end() || frame->Depth != "Depth"
		|| frame->Textures != std::vector<std::string> { "Velocity", "Normals", "Albedo", "Roughness" } || geometry == stages.end()
		|| !geometry->Enabled || geometry->FrameBuffer != "Geometry" || geometry->Draw != DrawContent::DEFERRED || lighting == stages.end()
		|| lighting <= geometry || !lighting->Enabled || lighting->Draw != DrawContent::QUAD || litFrame == descriptor.FrameBuffers.end()
		|| litFrame->Textures != std::vector<std::string> { "Lighting" } || !litFrame->Depth.empty()
		|| std::ranges::count(stages, "Geometry", &PipelineStage::Descriptor::FrameBuffer) != 1) {
		throw std::invalid_argument("ProjectedDecals requires the stock single Geometry pass and a Lighting quad in an ordered pipeline");
	}

	// Geometry writes untouched inputs. All existing consumers keep their original, composited G-buffer names.
	PipelineStage::Descriptor composite {};
	composite.Name = "ProjectedDecals";
	composite.Draw = DrawContent::QUAD;
	composite.Material = "/materials/render/projected/composite.mat";
	composite.FrameBuffer = "DecalComposite";
	composite.ClearDepth = false;
	composite.Uniforms["Depth"] = std::string("Depth");
	FrameDesc output {};
	output.Name = composite.FrameBuffer;
	for (size_t index = 1; index < frame->Textures.size(); ++index) {
		auto& name = frame->Textures[index];
		const auto original = std::ranges::find(descriptor.Textures, name, &TextureDesc::Name);
		if (original == descriptor.Textures.end() || original->History || !original->Path.empty()) {
			throw std::invalid_argument("ProjectedDecals needs a render target: " + name);
		}
		auto source = *original;
		source.Name = "DecalBase" + name;
		output.Textures.push_back(name);
		composite.Uniforms[name] = source.Name;
		name = source.Name;
		descriptor.Textures.push_back(std::move(source));
	}
	auto emissive = descriptor.Textures.back();
	emissive.Name = "DecalEmission";
	output.Textures.push_back(emissive.Name);
	descriptor.Textures.push_back(std::move(emissive));
	descriptor.FrameBuffers.push_back(std::move(output));

	const auto atlas = [&](const std::string& name, const std::string& path, const std::string& fallback) {
		if (path.empty()) {
			// Bind an existing texture to keep inactive samplers valid on explicit backends.
			composite.Uniforms[name] = fallback;
			return;
		}
		TextureDesc texture {};
		texture.Name = "Decal" + name;
		texture.Path = path;
		composite.Uniforms[name] = texture.Name;
		descriptor.Textures.push_back(std::move(texture));
	};
	atlas("AlbedoAtlas", settings.AlbedoAtlas, "DecalBaseAlbedo");
	atlas("NormalAtlas", settings.NormalAtlas, "DecalBaseNormals");

	// Keep emission in linear HDR, independent of light intensity and shadowing.
	PipelineStage::Descriptor add {};
	add.Name = "DecalEmission";
	add.Draw = DrawContent::QUAD;
	add.Material = "/materials/render/projected/emission.mat";
	add.FrameBuffer = lighting->FrameBuffer;
	add.ClearColor = false;
	add.ClearDepth = false;
	add.Additive = true;
	add.Uniforms["Emission"] = std::string("DecalEmission");
	const auto afterGeometry = std::distance(stages.begin(), geometry) + 1;
	stages.insert(lighting + 1, std::move(add));
	stages.insert(stages.begin() + afterGeometry, std::move(composite));
}

void GameRenderer::bindProjectedDecals(SCENE_SYSTEM::Scene& scene, const Frustum& frustum, size_t binding) {
	const auto& settings = mRenderPipeline->mDescriptor.ProjectedDecals;
	std::vector<VisibleDecal> visible;
	for (const auto& object : scene.getObjects()) {
		if (!object->isAlive() || !object->getIsActive()) {
			continue;
		}
		auto decal = object->getComponent<ECS::DecalComponent>();
		if (!decal || !decal->settings().Enabled || decal->settings().Color.w <= 0.f) {
			continue;
		}
		const auto& value = decal->settings();
		const auto transform = object->getTransform();
		const auto center = transform->getWorldPosition();
		const auto scale = transform->getWorldScale();
		if (std::min({ std::abs(scale.x), std::abs(scale.y), std::abs(scale.z) }) <= 1e-6f
			|| !frustum.sphereInFrustum(center.x, center.y, center.z, scale.magnitude() * .5f)) {
			continue;
		}
		const float distance = (center - uboData.ViewPos).magnitude();
		if (value.FadeDistance > 0.f && distance >= value.FadeDistance) {
			continue;
		}
		const float fade = value.FadeDistance > 0.f ? std::min(1.f, 5.f * (1.f - distance / value.FadeDistance)) : 1.f;
		const auto rotation = transform->getWorldRotation();
		const auto axis = [&](const MATH::Vector3f& direction, float size, float w) {
			const auto v = rotation * direction;
			return MATH::Vector4f { v.x / size, v.y / size, v.z / size, w };
		};
		auto& item = visible.emplace_back();
		item.Priority = value.Priority;
		item.Distance = distance;
		item.Data.CenterOpacity = { center.x, center.y, center.z, value.Color.w * fade };
		item.Data.Right = axis({ 1, 0, 0 }, scale.x, float(value.Channels));
		item.Data.Up = axis({ 0, 1, 0 }, scale.y, 0.f);
		item.Data.Facing = axis({ 0, 0, 1 }, scale.z, 0.f);
		item.Data.TintCosine = { value.Color.x, value.Color.y, value.Color.z, std::cos(value.MaxAngle * std::numbers::pi_v<float> / 180.f) };
		item.Data.AtlasRect = value.AtlasRect;
		item.Data.Surface = { value.Roughness, value.Metallic, value.NormalStrength, value.Emission };
	}
	// Highest priority wins. Within a priority, retain the nearest boxes when the buffer fills.
	std::stable_sort(visible.begin(), visible.end(),
		[](const auto& a, const auto& b) { return a.Priority == b.Priority ? a.Distance > b.Distance : a.Priority < b.Priority; });
	DecalBatch batch {};
	const auto count = std::min(visible.size(), MaxDecals);
	batch.Counts = { float(count), settings.AlbedoAtlas.empty() ? 0.f : 1.f, settings.NormalAtlas.empty() ? 0.f : 1.f, 0.f };
	for (size_t i = 0; i < count; ++i) {
		batch.Decals[i] = visible[visible.size() - count + i].Data;
	}
	auto& renderer = *mContext.render;
	if (!mProjectedDecalsUbo) {
		mProjectedDecalsUbo = renderer.createUniformBuffer<DecalBatch>(batch);
	}
	else {
		renderer.updateUniformBuffer(mProjectedDecalsUbo, batch);
	}
	renderer.setUniformBuffer(binding, mProjectedDecalsUbo);
}
}
