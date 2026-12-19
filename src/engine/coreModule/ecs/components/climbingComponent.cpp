#include "climbingComponent.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/componentCatalog.h"
#include "utilsModule/serialization/jsonAdapters.h"
#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
ClimbingComponent::ClimbingComponent(UTILS::Ref<Object> owner)
	: ComponentBase(owner) {
	__NAME__ = "ClimbingComponent";
}
ClimbingComponent::ClimbingComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ClimbingComponent(owner) {
	settings = static_cast<const Descriptor&>(descriptor);
	for (const float value : { settings.ShoulderHeight, settings.ArmReach, settings.ReachSeconds, settings.Speed }) {
		if (!std::isfinite(value) || value <= 0.f) {
			throw std::runtime_error("Climbing requires positive finite dimensions, reach time and speed");
		}
	}
	if (!std::isfinite(settings.ShoulderOffset) || settings.ShoulderOffset < 0.f || !std::isfinite(settings.PalmOffset) || settings.PalmOffset < 0.f
		|| settings.PalmOffset >= settings.ArmReach) {
		throw std::runtime_error("Invalid climbing shoulder or palm offset");
	}
	for (auto point : settings.Holds) {
		if (!std::isfinite(point.squareMagnitude())) {
			throw std::runtime_error("Invalid climbing hold position");
		}
	}
}
bool ClimbingComponent::supported() const {
	return hands[0].phase == Phase::Planted || hands[1].phase == Phase::Planted;
}
void ClimbingComponent::onDisable() {
	hands = {};
	leftRequested = false;
	rightRequested = false;
}
}
namespace {
[[maybe_unused]] const bool registered = IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::ClimbingComponent>();
}
#endif
