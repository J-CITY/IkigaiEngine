#pragma once
#include "coreModule/ecs/components/postProcessVolumeComponent.h"
#include <array>

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::ECS {
struct PostProcessView {
	ExposureMode Mode = ExposureMode::Histogram;
	MATH::Vector3f VignetteColor {};
	float Exposure = 1;
	float Compensation = 0;
	float MinEV100 = -6;
	float MaxEV100 = 16;
	float SpeedUp = 3;
	float SpeedDown = 1;
	float LowPercent = 0.02f;
	float HighPercent = 0.98f;
	float BloomStrength = 0.08f;
	float Saturation = 1;
	float Vignette = 0;
	float Radius = 0.48f;
	float Softness = 0.5f;
	float Roundness = 1;
	float LutIntensity = 1;
	struct WeightedLut {
		std::shared_ptr<const ColorLut> data {};
		float weight = 0;
	};
	std::array<WeightedLut, 2> luts {};
};
class PostProcessVolumeSystem {
public:
	static PostProcessView evaluate(SCENE_SYSTEM::Scene& scene, const MATH::Vector3f& camera);
};
}
