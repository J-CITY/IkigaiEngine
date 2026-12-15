#include "postProcessVolumeSystem.h"
#include "coreModule/ecs/components/transform.h"
#include "sceneModule/scene.h"
#include <algorithm>
#include <cmath>
namespace IKIGAI::ECS {
namespace {
	float outsideDistance(const PostProcessVolumeComponent::Descriptor& settings, PostProcessShape shape, const TransformComponent& transform,
		const MATH::Vector3f& camera) {
		using MATH::Vector3f;
		if (shape == PostProcessShape::Global) {
			return 0;
		}
		const auto delta = camera - transform.getWorldPosition();
		const auto scale = transform.getWorldScale();
		if (shape == PostProcessShape::Sphere) {
			return std::max(0.f, Vector3f::Length(delta) - settings.Radius * std::max({ std::abs(scale.x), std::abs(scale.y), std::abs(scale.z) }));
		}
		const auto extent = settings.HalfExtents;
		return Vector3f::Length({ std::max(0.f, std::abs(Vector3f::Dot(delta, transform.getWorldRight())) - extent.x * std::abs(scale.x)),
			std::max(0.f, std::abs(Vector3f::Dot(delta, transform.getWorldUp())) - extent.y * std::abs(scale.y)),
			std::max(0.f, std::abs(Vector3f::Dot(delta, transform.getWorldForward())) - extent.z * std::abs(scale.z)) });
	}
}
PostProcessView PostProcessVolumeSystem::evaluate(SCENE_SYSTEM::Scene& scene, const MATH::Vector3f& camera) {
	struct Influence {
		const PostProcessVolumeComponent* volume = nullptr;
		float weight = 0;
		int objectId = 0;
	};
	std::vector<Influence> active;
	scene.getWorld().getComponentManager()->forEach<PostProcessVolumeComponent>([&](Entity, PostProcessVolumeComponent& volume) {
		const auto& settings = volume.mSettings;
		if (!settings.Enabled || !settings.Weight || !scene.getObjectIndex(volume.obj.get()) || !volume.obj->getIsActive()) {
			return;
		}
		const auto* transform = volume.obj->tryGetTransform();
		if (!transform) {
			return;
		}
		const float distance = outsideDistance(settings, volume.mShape, *transform, camera);
		const float fade = distance <= 0 ? 1.f : settings.BlendDistance > 0 ? std::max(0.f, 1.f - distance / settings.BlendDistance) : 0.f;
		if (fade > 0) {
			active.push_back({ &volume, fade * settings.Weight, volume.obj->getIDInt() });
		}
	});
	std::sort(active.begin(), active.end(), [](const Influence& a, const Influence& b) {
		const auto left = a.volume->mSettings.Priority;
		const auto right = b.volume->mSettings.Priority;
		return left == right ? a.objectId < b.objectId : left < right;
	});
	PostProcessView view {};
	std::vector<PostProcessView::WeightedLut> luts;
	for (const auto& influence : active) {
		const auto* volume = influence.volume;
		const float weight = influence.weight;
		const auto& profile = volume->mProfile;
		if (volume->mMode && weight >= .5f) {
			view.Mode = *volume->mMode;
		}
		if (profile.VignetteColor) {
			view.VignetteColor = view.VignetteColor + (*profile.VignetteColor - view.VignetteColor) * weight;
		}
		if (profile.Exposure) {
			view.Exposure = std::lerp(view.Exposure, *profile.Exposure, weight);
		}
		if (profile.Compensation) {
			view.Compensation = std::lerp(view.Compensation, *profile.Compensation, weight);
		}
		if (profile.MinEV100) {
			view.MinEV100 = std::lerp(view.MinEV100, *profile.MinEV100, weight);
		}
		if (profile.MaxEV100) {
			view.MaxEV100 = std::lerp(view.MaxEV100, *profile.MaxEV100, weight);
		}
		if (profile.SpeedUp) {
			view.SpeedUp = std::lerp(view.SpeedUp, *profile.SpeedUp, weight);
		}
		if (profile.SpeedDown) {
			view.SpeedDown = std::lerp(view.SpeedDown, *profile.SpeedDown, weight);
		}
		if (profile.LowPercent) {
			view.LowPercent = std::lerp(view.LowPercent, *profile.LowPercent, weight);
		}
		if (profile.HighPercent) {
			view.HighPercent = std::lerp(view.HighPercent, *profile.HighPercent, weight);
		}
		if (profile.BloomStrength) {
			view.BloomStrength = std::lerp(view.BloomStrength, *profile.BloomStrength, weight);
		}
		if (profile.Saturation) {
			view.Saturation = std::lerp(view.Saturation, *profile.Saturation, weight);
		}
		if (profile.Vignette) {
			view.Vignette = std::lerp(view.Vignette, *profile.Vignette, weight);
		}
		if (profile.Radius) {
			view.Radius = std::lerp(view.Radius, *profile.Radius, weight);
		}
		if (profile.Softness) {
			view.Softness = std::lerp(view.Softness, *profile.Softness, weight);
		}
		if (profile.Roundness) {
			view.Roundness = std::lerp(view.Roundness, *profile.Roundness, weight);
		}
		if (profile.LutIntensity) {
			view.LutIntensity = std::lerp(view.LutIntensity, *profile.LutIntensity, weight);
		}
		if (profile.Lut) {
			for (auto& entry : luts) {
				entry.weight *= 1 - weight;
			}
			if (volume->mLut) {
				luts.push_back({ volume->mLut, weight });
			}
		}
	}
	// Only two samplers per view. Keep residual weight on the ungraded image.
	std::stable_sort(luts.begin(), luts.end(), [](const auto& a, const auto& b) { return a.weight > b.weight; });
	std::copy_n(luts.begin(), std::min(luts.size(), view.luts.size()), view.luts.begin());
	view.MaxEV100 = std::max(view.MinEV100, view.MaxEV100);
	view.HighPercent = std::max(view.LowPercent + .001f, view.HighPercent);
	return view;
}
}
