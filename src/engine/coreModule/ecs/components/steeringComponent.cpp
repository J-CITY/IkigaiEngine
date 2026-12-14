#if USE_AI
#include "steeringComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include <cmath>
#include <stdexcept>
namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<SteeringComponent>();
}
SteeringComponent::SteeringComponent(UTILS::Ref<Object> owner)
	: SteeringComponent(owner, Descriptor {}) { }
SteeringComponent::SteeringComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<SteeringComponent>();
	const auto& s = mSettings;

	if (!AI::finitePoint(s.Target) || !AI::finitePoint({ s.Speed, s.Acceleration, s.SlowRadius }) || !std::isfinite(s.Tolerance)
		|| !std::isfinite(s.Separation) || s.Speed <= 0 || s.Acceleration <= 0 || s.SlowRadius <= 0 || s.Tolerance <= 0 || s.Separation < 0
		|| s.TargetId < 0) {
		throw std::invalid_argument("Invalid steering settings");
	}
	goal = s.Target;
}

void SteeringComponent::setGoal(AI::Point point) {
	if (!AI::finitePoint(point)) {
		throw std::invalid_argument("Invalid steering goal");
	}
	goal = point;
	overrideTarget = true;
	active = true;
	reached = false;
	follower.reset();
}
void SteeringComponent::stop() {
	active = false;
	onDisable();
}
void SteeringComponent::onDisable() {
	velocity = {};
	follower.reset();
	tracked = 0;
	reached = false;
}

}
#endif
