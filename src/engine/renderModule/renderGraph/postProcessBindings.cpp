#include "postProcessBindings.h"
#include "coreModule/ecs/systems/postProcessVolumeSystem.h"
#include "renderModule/gameRenderer.h"
#include "renderModule/render.h"
#include <algorithm>
namespace IKIGAI::RENDER {
void PostProcessBindings::resolve(PipelineStage& stage) {
	const auto& path = stage.mDescriptor.Material;
	if (path == "/materials/render/portable/autoExposure.mat") {
		mExposure = &stage;
	}
	if (path == "/materials/render/portable/tonemapExposure.mat") {
		mToneMap = &stage;
	}
	if (path == "/materials/render/portable/profileGrade.mat") {
		mGrade = &stage;
	}
}

std::shared_ptr<TextureInterface> PostProcessBindings::texture(Renderer& renderer, const std::shared_ptr<const ECS::ColorLut>& source) {
	for (const auto& entry : mTextures) {
		if (entry.source.lock() == source) {
			return entry.texture;
		}
	}
	TextureResource descriptor {};
	descriptor.width = source->size * source->size;
	descriptor.height = source->size;
	descriptor.channels = 4;
	descriptor.useMipmap = false;
	descriptor.colorData = source->pixels;
	auto result = renderer.createTexture(descriptor);
	if (!result) {
		throw std::runtime_error("Could not upload color LUT");
	}
	mTextures.push_back({ source, result });
	return result;
}

void PostProcessBindings::update(
	SCENE_SYSTEM::Scene& scene, const MATH::Vector3f& eye, Renderer& renderer, const std::shared_ptr<TextureInterface>& fallback) {
	if (!mExposure && !mGrade && !mToneMap) {
		return;
	}
	const auto view = ECS::PostProcessVolumeSystem::evaluate(scene, eye);
	if (mExposure) {
		auto& parameters = mExposure->mDefaults;
		parameters["data_UBOMode"] = static_cast<int>(view.Mode);
		parameters["data_UBOExposure"] = view.Exposure;
		parameters["data_UBOCompensation"] = view.Compensation;
		parameters["data_UBOMinEV100"] = view.MinEV100;
		parameters["data_UBOMaxEV100"] = view.MaxEV100;
		parameters["data_UBOSpeedUp"] = view.SpeedUp;
		parameters["data_UBOSpeedDown"] = view.SpeedDown;
		parameters["data_UBOLowPercent"] = view.LowPercent;
		parameters["data_UBOHighPercent"] = view.HighPercent;
	}
	if (mToneMap) {
		mToneMap->mDefaults["data_UBOBloomStrength"] = view.BloomStrength;
	}
	if (mGrade) {
		std::erase_if(mTextures, [](const auto& entry) { return entry.source.expired(); });
		auto& parameters = mGrade->mDefaults;
		parameters["data_UBOGrade"]
			= MATH::Vector4f { view.Saturation, view.luts[0].weight * view.LutIntensity, view.luts[1].weight * view.LutIntensity, 0 };
		parameters["data_UBOShape"] = MATH::Vector4f { view.Vignette, view.Radius, view.Softness, view.Roundness };
		parameters["data_UBOTint"] = MATH::Vector4f { view.VignetteColor.x, view.VignetteColor.y, view.VignetteColor.z, 1 };
		parameters["LutA"] = view.luts[0].data ? texture(renderer, view.luts[0].data) : fallback;
		parameters["LutB"] = view.luts[1].data ? texture(renderer, view.luts[1].data) : fallback;
	}
}
}
