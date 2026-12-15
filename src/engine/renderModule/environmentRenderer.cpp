#include "backends/interface/uniformBufferInterface.h"
#include "coreModule/ecs/components/environmentComponent.h"
#include "coreModule/ecs/components/vegetationInteractorComponent.h"
#include "coreModule/ecs/components/waterComponent.h"
#include "coreModule/ecs/systems/environmentSystem.h"
#include "gameRenderer.h"
#include "render.h"
#include "sceneModule/scene.h"
#include "windowModule/window/window.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string_view>

namespace IKIGAI::RENDER {
namespace {
	// A single optical medium per view. Prefer a volume containing the eye,
	// then choose the closest visible water surface for projected caustics.
	void selectWaterOptics(SCENE_SYSTEM::Scene& scene, const MATH::Vector3f& eye, ENVIRONMENT::GpuState& state) {
		float bestDistance = std::numeric_limits<float>::max();
		bool immersed = false;
		for (auto& water : scene.getWorld().getComponentManager()->getComponentsArray<ECS::WaterComponent>()) {
			const float caustics = water.causticsIntensity();
			if ((!water.hasUnderwater() && caustics <= 0) || !water.obj->getIsActive() || !water.obj->getIsVisible()
				|| !scene.getObjectIndex(water.obj.get())) {
				continue;
			}
			const auto* transform = water.obj->tryGetTransform();
			if (!transform) {
				continue;
			}
			const auto center = transform->getWorldPosition();
			const auto scale = transform->getWorldScale();
			const float extentX = std::abs(scale.x);
			const float extentZ = std::abs(scale.z);
			if (extentX <= 0 || extentZ <= 0) {
				continue;
			}
			const float dx = std::max(0.f, std::abs(eye.x - center.x) - extentX);
			const float dz = std::max(0.f, std::abs(eye.z - center.z) - extentZ);
			const float level = center.y + water.displacement(eye.x, eye.z);
			const float depth = level - eye.y;
			const bool inside = water.hasUnderwater() && dx == 0 && dz == 0 && depth > 0;
			const float distance = dx * dx + dz * dz + depth * depth;
			if ((!inside && caustics <= 0) || (immersed && !inside) || (immersed == inside && distance >= bestDistance)) {
				continue;
			}
			bestDistance = distance;
			immersed = inside;
			const auto settings = water.getDescriptor();
			const float t = inside ? std::clamp(depth / .12f, 0.f, 1.f) : 0.f;
			const float blend = t * t * (3 - 2 * t);
			state.WaterBounds = { center.x, center.z, extentX, extentZ };
			state.WaterOptics = { center.y, blend * settings.UnderwaterDensity, caustics, blend * settings.UnderwaterDistortion };
			state.WaterScattering
				= { settings.UnderwaterColor.x, settings.UnderwaterColor.y, settings.UnderwaterColor.z, settings.GerstnerSteepness };
			state.WaterWaveA = water.waves()[0];
			state.WaterWaveB = water.waves()[1];
			state.WaterWaveC = water.waves()[2];
		}
	}
}
void GameRenderer::updateEnvironment(SCENE_SYSTEM::Scene& scene) {
	const auto old = mEnvironmentState;
	auto* component = ECS::EnvironmentSystem::active(scene);
	const auto quality = component ? component->quality().resolved() : ENVIRONMENT::QualitySettings {};
	const bool qualityChanged = quality != mEnvironmentQuality;
	mEnvironmentQuality = quality;
	mEnvironmentState = component ? component->runtime().gpu() : ENVIRONMENT::GpuState {};
	if (component) {
		mEnvironmentState.CloudOffset.z = float(quality.CloudSteps);
		mEnvironmentState.CloudOffset.w = float(quality.CloudLightSteps);
		mEnvironmentState.PreviousCloudOffset.z = float(quality.CloudShadowSteps);
	}
	if (component && component->sunObjectId() >= 0) {
		const auto sun = std::find(mLightObjectIds.begin(), mLightObjectIds.end(), component->sunObjectId());
		if (sun != mLightObjectIds.end()) {
			const auto index = size_t(sun - mLightObjectIds.begin());
			if (index < mLights.size() && mLights[index].type == 1) {
				mEnvironmentState.Wind.w = float(index + 1);
			}
		}
	}
	const auto shadowStage = std::find_if(mRenderPipeline->mStages.begin(), mRenderPipeline->mStages.end(),
		[](const auto& stage) { return stage->mName == "CloudShadowMap" && stage->mDescriptor.Enabled; });
	if (component && shadowStage != mRenderPipeline->mStages.end() && mRenderPipeline->mTextures.contains("CloudShadowMap")) {
		constexpr float shadowHalfExtent = 128.0f;
		const auto viewport = mContext.window->getPixelSize();
		const auto interval = std::max(unsigned((*shadowStage)->mDescriptor.UpdateInterval), quality.CloudShadowUpdateFrames);
		const auto sunDelta = mEnvironmentState.SunDirection - old.SunDirection;
		const bool shadowDiscontinuity = qualityChanged || old.Atmosphere.x != mEnvironmentState.Atmosphere.x
			|| std::abs(old.Timing.z - mEnvironmentState.Timing.z) > .5f
			|| sunDelta.x * sunDelta.x + sunDelta.y * sunDelta.y + sunDelta.z * sunDelta.z > .0025f
			|| old.CloudLayer.x != mEnvironmentState.CloudLayer.x || old.CloudLayer.y != mEnvironmentState.CloudLayer.y
			|| old.CloudLayer.z != mEnvironmentState.CloudLayer.z || old.CloudLayer.w != mEnvironmentState.CloudLayer.w
			|| old.CloudShape.x != mEnvironmentState.CloudShape.x || old.CloudShape.z != mEnvironmentState.CloudShape.z;
		if (!mCloudShadowAnchorValid || !(*shadowStage)->mExecuted || mFrameCount % interval == 0 || viewport.x != mCloudShadowViewport.x
			|| viewport.y != mCloudShadowViewport.y || shadowDiscontinuity
			|| std::abs(uboData.ViewPos.x - mCloudShadowAnchor.x) > shadowHalfExtent * .5f
			|| std::abs(uboData.ViewPos.z - mCloudShadowAnchor.y) > shadowHalfExtent * .5f) {
			mCloudShadowAnchor = { std::floor(uboData.ViewPos.x / 4.0f) * 4.0f, std::floor(uboData.ViewPos.z / 4.0f) * 4.0f };
			mCloudShadowViewport = { int(viewport.x), int(viewport.y) };
			mCloudShadowAnchorValid = true;
			mCloudShadowNeedsUpdate = true;
		}
		mEnvironmentState.CloudShadowMap = { mCloudShadowAnchor.x, mCloudShadowAnchor.y, shadowHalfExtent, 1.0f };
	}
	else {
		mCloudShadowAnchorValid = false;
	}
	mContext.render->updateUniformBuffer(mSurfaceWeatherUbo, component ? component->surfaceWeather().gpu() : ENVIRONMENT::SurfaceWeatherGpu {});
	if (component) {
		const bool transmittance = mAtmosphereTransmittanceStage && mAtmosphereTransmittanceStage->mDescriptor.Enabled
			&& mRenderPipeline->mTextures.contains("AtmosphereTransmittance");
		const bool sky = transmittance && mAtmosphereSkyViewStage && mAtmosphereSkyViewStage->mDescriptor.Enabled
			&& mRenderPipeline->mTextures.contains("AtmosphereSkyView");
		const bool aerial = sky && component->effectiveSettings().AerialPerspective && mAtmosphereAerialStage
			&& mAtmosphereAerialStage->mDescriptor.Enabled && mRenderPipeline->mTextures.contains("AtmosphereAerial");
		const bool forceLuts = transmittance && (!mAtmosphereTransmittanceStage->mExecuted || (sky && !mAtmosphereSkyViewStage->mExecuted));
		const bool presetSettled = component->preset() != ENVIRONMENT::Preset::Custom && component->presetProgress() >= 1
			&& (old.Atmosphere.y != mEnvironmentState.Atmosphere.y || old.Atmosphere.z != mEnvironmentState.Atmosphere.z
				|| old.Atmosphere.w != mEnvironmentState.Atmosphere.w || old.CloudLayer.x != mEnvironmentState.CloudLayer.x
				|| old.CloudLayer.y != mEnvironmentState.CloudLayer.y || old.CloudLayer.z != mEnvironmentState.CloudLayer.z
				|| old.CloudLayer.w != mEnvironmentState.CloudLayer.w || old.CloudShape.x != mEnvironmentState.CloudShape.x
				|| old.CloudShape.y != mEnvironmentState.CloudShape.y || old.CloudShape.z != mEnvironmentState.CloudShape.z
				|| old.Wind.x != mEnvironmentState.Wind.x || old.Wind.y != mEnvironmentState.Wind.y || old.Wind.z != mEnvironmentState.Wind.z);
		// Forced bakes also restart the IBL interval, preventing an ordinary
		// cache update from immediately repeating the same expensive work.
		const auto update = mAtmosphereCache.update(
			component->simulationSettings(), mEnvironmentState, uboData.ViewPos.y, forceLuts, qualityChanged || presetSettled);
		mEnvironmentState.AtmosphereLut
			= { transmittance ? 1.0f : 0.0f, sky ? 1.0f : 0.0f, mAtmosphereCache.referenceHeight(), aerial ? 1.0f : 0.0f };
		// LUTs are updated independently of the slower IBL bake. All six IBL faces
		// and their convolutions execute together before the frame's consumers.
		if (transmittance && update.Transmittance) {
			mAtmosphereTransmittanceStage->mExecuted = false;
			mRenderPipeline->mIsInitialized = false;
		}
		if (sky && update.SkyView) {
			mAtmosphereSkyViewStage->mExecuted = false;
			mRenderPipeline->mIsInitialized = false;
		}
		if (aerial && (update.AerialPerspective || !mAtmosphereAerialStage->mExecuted || old.AtmosphereLut.w < .5f)) {
			mAtmosphereAerialStage->mExecuted = false;
			mRenderPipeline->mIsInitialized = false;
		}
		// Finish a requested preset at its target without waiting for the slower
		// IBL interval. Sun animation/advection alone keep the ordinary cache policy.
		if (update.Environment) {
			mRenderPipeline->invalidateResources({ "Environment", "SkyEnvironment" }, update.ResetHistory || qualityChanged);
		}
		if (update.ResetHistory || qualityChanged) {
			mRenderPipeline->mHistory.invalidate(HistoryReason::EnvironmentChange, historyEffectBit(HistoryEffect::Presentation));
		}
	}
	else if (old.Atmosphere.x > .5f) {
		mRenderPipeline->invalidateResources({ "Environment", "SkyEnvironment" });
		mRenderPipeline->mHistory.invalidate(HistoryReason::EnvironmentChange, historyEffectBit(HistoryEffect::Presentation));
		mAtmosphereCache = {};
	}
	selectWaterOptics(scene, uboData.ViewPos, mEnvironmentState);
	mContext.render->updateUniformBuffer(mEnvironmentUbo, mEnvironmentState);
	mInteractionState = {};
	struct Source {
		const ENVIRONMENT::VegetationInteractionTrail* Trail = nullptr;
		int Owner = 0;
		float Distance = 0;
	};
	std::vector<Source> sources;
	for (const auto& object : scene.getObjects()) {
		if (!object->isAlive() || !object->getIsActive()) {
			continue;
		}
		if (auto source = object->getComponent<ECS::VegetationInteractorComponent>()) {
			const auto delta = object->getTransform()->getWorldPosition() - uboData.ViewPos;
			sources.push_back({ &source->trail(), static_cast<int>(object->getID().getUniqueId()), delta.dot(delta) });
		}
	}
	std::stable_sort(sources.begin(), sources.end(), [](const Source& a, const Source& b) { return a.Distance < b.Distance; });
	size_t count = 0;
	for (const auto& source : sources) {
		const auto& trail = *source.Trail;
		for (size_t sample = 0; sample < trail.current.size() && count < quality.InteractionSamples; ++sample) {
			const auto& current = trail.current[sample];
			const auto& previous = trail.previous[sample];
			mInteractionState.StartRadius[count] = current.StartRadius;
			mInteractionState.EndStrength[count] = current.EndStrength;
			mInteractionState.PreviousStartRadius[count] = previous.StartRadius;
			mInteractionState.PreviousEndStrength[count] = previous.EndStrength;
			mInteractionState.Owners[count].x = float(source.Owner);
			++count;
		}
		if (count == quality.InteractionSamples) {
			break;
		}
	}
	mInteractionState.Count.x = float(count);
	mContext.render->updateUniformBuffer(mInteractionUbo, mInteractionState);
}
void GameRenderer::bindEnvironment(Renderer& renderer, const ShaderReflection& reflection) {
	const auto& names = reflection.mNameToUniforms;
	if (names.contains("engine_Environment")) {
		renderer.setUniformBuffer("engine_Environment", mEnvironmentUbo);
	}
	if (names.contains("engine_Interactions")) {
		renderer.setUniformBuffer("engine_Interactions", mInteractionUbo);
	}
	if (names.contains("engine_SurfaceWeather")) {
		renderer.setUniformBuffer("engine_SurfaceWeather", mSurfaceWeatherUbo);
	}
	for (const auto& [binding, resource] : std::array<std::pair<const char*, const char*>, 7> {
		 { { "engine_CloudShape", "ShapeNoise" }, { "engine_CloudDetail", "DetailNoise" }, { "engine_CloudCurl", "CurlNoise" },
		 { "engine_CloudShadowMapTexture", "CloudShadowMap" }, { "engine_AtmosphereTransmittance", "AtmosphereTransmittance" },
		 { "engine_AtmosphereSkyView", "AtmosphereSkyView" }, { "engine_AtmosphereAerial", "AtmosphereAerial" } } }) {
		if (names.contains(binding)) {
			const auto texture = mRenderPipeline->mTextures.find(resource);
			const bool volume = std::string_view(resource) == "ShapeNoise" || std::string_view(resource) == "DetailNoise";
			renderer.setTexture(binding, texture == mRenderPipeline->mTextures.end() ? (volume ? mEmptyVolume : mEmptyTexture) : texture->second);
		}
	}
}
}
