#include "capsuleShadowComponent.h"
#include "coreModule/ecs/componentCatalog.h"

#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
CapsuleShadowComponent::CapsuleShadowComponent(UTILS::Ref<Object> object)
	: CapsuleShadowComponent(object, Descriptor {}) { }
CapsuleShadowComponent::CapsuleShadowComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: CapsuleShadowComponent(object, static_cast<const Descriptor&>(descriptor)) { }
CapsuleShadowComponent::CapsuleShadowComponent(UTILS::Ref<Object> object, const Descriptor& descriptor)
	: ComponentBase(object)
	, mSettings(descriptor) {
	__NAME__ = "CapsuleShadowComponent";
	mSettings.Type = GetType<CapsuleShadowComponent>();
	if (descriptor.Capsules.size() > 16) {
		throw std::invalid_argument("At most 16 shadow capsules per actor");
	}
	for (const auto& capsule : descriptor.Capsules) {
		const auto finite = [](const MATH::Vector3f& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
		if (!finite(capsule.Start) || !finite(capsule.End) || !std::isfinite(capsule.Radius) || capsule.Radius <= 0
			|| !std::isfinite(capsule.Strength) || capsule.Strength < 0 || capsule.Strength > 1 || capsule.Joint < -1 || capsule.Joint >= 128) {
			throw std::invalid_argument("Invalid shadow capsule");
		}
	}
}

namespace {
	[[maybe_unused]] const bool registered = [] {
		ComponentCatalog::enroll<CapsuleShadowComponent>();
		return true;
	}();
}
}
