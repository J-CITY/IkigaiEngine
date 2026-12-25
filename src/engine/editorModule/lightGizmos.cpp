#include "componentGizmos.h"

#ifdef USE_EDITOR
#include "coreModule/ecs/components/directionalLight.h"
#include "coreModule/ecs/components/pointLight.h"
#include "coreModule/ecs/components/spotLight.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace IKIGAI::EDITOR {
namespace {
	using Vec = MATH::Vector3f;
	constexpr auto lightColor = IM_COL32(255, 222, 112, 215);
	constexpr auto innerColor = IM_COL32(255, 249, 192, 235);
	constexpr float maxRange = 1000.f;
	// The engine reports infinity beyond 1000 world units. Use a distinct,
	// finite scalar for the gesture and a small visible editing guide.
	constexpr float infiniteRange = maxRange + 2.f;
	constexpr float guideRange = 10.f;
	constexpr float maxAngle = 89.f;
	constexpr float angleGap = .1f;

	struct Attenuation {
		float constant = 0;
		float linear = 0;
		float quadratic = 0;
		explicit Attenuation(const RENDER::Light& data)
			: constant(data.constant)
			, linear(data.linear)
			, quadratic(data.quadratic) { }
		bool valid() const {
			return std::isfinite(constant) && constant >= 0 && std::isfinite(linear) && linear >= 0 && std::isfinite(quadratic) && quadratic >= 0;
		}
		template <class Light> void apply(Light& light) const {
			light.setConstant(constant);
			light.setLinear(linear);
			light.setQuadratic(quadratic);
		}
	};

	std::optional<float> effectRange(const RENDER::Light& data) {
		if (!Attenuation(data).valid() || !std::isfinite(data.intensity)) {
			return std::nullopt;
		}
		if (data.intensity == 0) {
			return 0.f;
		}
		// Constant-only attenuation has no increasing denominator. At the
		// exact threshold the renderer's distance-search loop cannot converge.
		if (data.linear == 0 && data.quadratic == 0) {
			const auto luminosity = (1.f / data.constant) * std::abs(data.intensity);
			return luminosity < 1.f / 255.f ? 0.f : infiniteRange;
		}
		// Rounding can also leave a very shallow attenuation curve at exactly
		// the threshold. Avoid starting an unbounded search beyond the edit range.
		const float lastDistance = maxRange + 1.f;
		const float attenuation = data.constant + data.linear * lastDistance + data.quadratic * (lastDistance * lastDistance);
		if ((1.f / attenuation) * std::abs(data.intensity) >= 1.f / 255.f) {
			return infiniteRange;
		}
		const auto range = data.getEffectRange();
		return std::isfinite(range) ? range : infiniteRange;
	}

	template <class Light> void rangeHandle(const Light& light, const GizmoCanvas& canvas, const std::string& id, Vec origin, Vec axis, float range) {
		const float budget = std::abs(light.getIntensity()) * 255.f;
		if (!std::isfinite(budget) || budget < std::numeric_limits<float>::min() * maxRange * maxRange) {
			return;
		}
		const Attenuation initial(light.getData());
		const float displayRange = range == infiniteRange ? guideRange : std::max(range, 1.f);
		const float units = range == infiniteRange ? infiniteRange / displayRange : 1.f;
		const auto label = range == infiniteRange ? "Range (attenuation, unlimited)" : "Range (attenuation)";
		canvas.handle({ id, label, origin + axis * displayRange, axis, range, units,
			[initial, range, budget](const ECS::Object& object, float value) {
				auto component = object.getComponent<Light>();
				if (!component || !std::isfinite(value)) {
					return false;
				}
				const float rounded = std::round(value);
				const float target = std::clamp(rounded, 1.f, maxRange);
				if (rounded == range || target == range || (range == 0 && rounded < 0) || (range == infiniteRange && rounded > range)) {
					initial.apply(*component);
					return true;
				}
				// The renderer samples integer distances and returns the first one
				// below the luminosity threshold (1/255). Place the crossing midway
				// between samples to avoid floating-point ambiguity at that boundary.
				const double distance = target - .5;
				// Keep enough dynamic range to distinguish adjacent samples even
				// when the original constant was almost at the threshold.
				const double constant = initial.constant < budget * .99 ? initial.constant : budget * .5;
				const double remaining = budget - constant;
				const double linear = std::min<double>(initial.linear, remaining / distance);
				const double quadratic = std::max(0.0, (remaining - linear * distance) / (distance * distance));
				if (quadratic > std::numeric_limits<float>::max() || linear > std::numeric_limits<float>::max()) {
					return false;
				}
				component->setConstant(static_cast<float>(constant));
				component->setLinear(static_cast<float>(linear));
				component->setQuadratic(static_cast<float>(quadratic));
				return true;
			},
			[initial](const ECS::Object& object) {
				if (auto component = object.getComponent<Light>()) {
					initial.apply(*component);
				}
			},
			lightColor });
	}

	void pointLight(const ECS::PointLight& light, const GizmoCanvas& canvas) {
		const auto transform = light.obj.get().tryGetTransform();
		const auto range = effectRange(light.getData());
		if (!transform || !range) {
			return;
		}
		const Vec center = transform->getWorldPosition();
		const std::array<Vec, 3> axes { Vec { 1, 0, 0 }, Vec { 0, 1, 0 }, Vec { 0, 0, 1 } };
		if (*range > 0 && *range != infiniteRange) {
			for (size_t i = 0; i < axes.size(); ++i) {
				canvas.circle(center, axes[i] * *range, axes[(i + 1) % axes.size()] * *range, lightColor);
			}
		}
		for (size_t i = 0; i < axes.size(); ++i) {
			for (float sign : { -1.f, 1.f }) {
				rangeHandle(light, canvas, "point.range." + std::to_string(i) + (sign > 0 ? "+" : "-"), center, axes[i] * sign, *range);
			}
		}
	}

	void angleHandle(
		const ECS::SpotLight& light, const GizmoCanvas& canvas, bool inner, float distance, Vec origin, Vec forward, Vec radial, std::string id) {
		const float initialInner = light.getCutoff();
		const float initialOuter = light.getOuterCutoff();
		if (!std::isfinite(initialInner) || !std::isfinite(initialOuter)) {
			return;
		}
		const auto degrees = inner ? initialInner : initialOuter;
		const float radians = std::clamp(degrees, 0.f, maxAngle) * MATH::PI / 180.f;
		const Vec edge = forward * std::cos(radians) + radial * std::sin(radians);
		const Vec tangent = radial * std::cos(radians) - forward * std::sin(radians);
		canvas.handle({ std::move(id), inner ? "Inner cone (degrees)" : "Outer cone (degrees)", origin + edge * distance, tangent, degrees,
			180.f / (MATH::PI * distance),
			[initialInner, initialOuter, inner, degrees](const ECS::Object& object, float value) {
				auto component = object.getComponent<ECS::SpotLight>();
				if (!component || !std::isfinite(value)) {
					return false;
				}
				if (value == degrees) {
					component->setCutoff(initialInner);
					component->setOuterCutoff(initialOuter);
					return true;
				}
				if (inner) {
					const float outer = std::clamp(initialOuter, angleGap, maxAngle);
					component->setCutoff(std::clamp(value, 0.f, outer - angleGap));
					component->setOuterCutoff(outer);
				}
				else {
					const float cutoff = std::clamp(initialInner, 0.f, maxAngle - angleGap);
					component->setCutoff(cutoff);
					component->setOuterCutoff(std::clamp(value, cutoff + angleGap, maxAngle));
				}
				return true;
			},
			[initialInner, initialOuter](const ECS::Object& object) {
				if (auto component = object.getComponent<ECS::SpotLight>()) {
					component->setCutoff(initialInner);
					component->setOuterCutoff(initialOuter);
				}
			},
			inner ? innerColor : lightColor });
	}

	void spotLight(const ECS::SpotLight& light, const GizmoCanvas& canvas) {
		const auto transform = light.obj.get().tryGetTransform();
		if (!transform) {
			return;
		}
		const auto origin = transform->getWorldPosition();
		const auto forward = transform->getWorldForward();
		const auto right = transform->getWorldRight();
		const auto up = transform->getWorldUp();
		const auto range = effectRange(light.getData());
		const bool finite = range && *range > 0 && *range != infiniteRange;
		const float distance = finite ? *range : guideRange;
		if (finite) {
			for (const float degrees : { light.getCutoff(), light.getOuterCutoff() }) {
				if (!std::isfinite(degrees) || degrees <= 0 || degrees >= 90) {
					continue;
				}
				const auto radians = degrees * MATH::PI / 180.f;
				const auto center = origin + forward * (distance * std::cos(radians));
				const auto radius = distance * std::sin(radians);
				canvas.circle(center, right * radius, up * radius, lightColor);
				for (const auto radial : { right, up, right * -1.f, up * -1.f }) {
					canvas.line(origin, center + radial * radius, lightColor);
				}
			}
		}
		if (range) {
			rangeHandle(light, canvas, "spot.range", origin, forward, *range);
			const float outer = light.getOuterCutoff();
			if (std::isfinite(outer) && outer > 0 && outer < 90) {
				const float radians = outer * MATH::PI / 180.f;
				for (float sign : { -1.f, 1.f }) {
					const auto edge = forward * std::cos(radians) + right * (sign * std::sin(radians));
					rangeHandle(light, canvas, sign > 0 ? "spot.range.right" : "spot.range.left", origin, edge, *range);
				}
			}
		}
		// Inner handles lie slightly closer to the apex, so the two cones remain
		// independently editable even when their angular separation is tiny.
		angleHandle(light, canvas, true, distance * .8f, origin, forward, right, "spot.inner.right");
		angleHandle(light, canvas, true, distance * .8f, origin, forward, right * -1.f, "spot.inner.left");
		angleHandle(light, canvas, false, distance, origin, forward, up, "spot.outer.top");
		angleHandle(light, canvas, false, distance, origin, forward, up * -1.f, "spot.outer.bottom");
	}

	void directionalLight(const ECS::DirectionalLight& light, const GizmoCanvas& canvas) {
		const auto transform = light.obj.get().tryGetTransform();
		if (!transform) {
			return;
		}
		const auto tip = transform->getWorldPosition() + transform->getWorldForward() * 2.f;
		canvas.line(transform->getWorldPosition(), tip, lightColor, 2);
		for (float side : { -.15f, .15f }) {
			canvas.line(tip, tip - transform->getWorldForward() * .3f + transform->getWorldRight() * side, lightColor);
		}
	}
}

void registerLightGizmos(ComponentGizmos& gizmos) {
	using Visibility = ComponentGizmos::Visibility;
	gizmos.add<ECS::PointLight>("Point light", pointLight, Visibility::All);
	gizmos.add<ECS::SpotLight>("Spot light", spotLight, Visibility::All);
	gizmos.add<ECS::DirectionalLight>("Directional light", directionalLight, Visibility::All);
}
}
#endif
