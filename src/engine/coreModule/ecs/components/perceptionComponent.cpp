#if USE_AI
#include "perceptionComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include <cmath>
#include <stdexcept>
namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<PerceptionComponent>();
}
PerceptionComponent::PerceptionComponent(UTILS::Ref<Object> owner)
	: PerceptionComponent(owner, Descriptor {}) { }
PerceptionComponent::PerceptionComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<PerceptionComponent>();
	const auto& s = mSettings;
	if (!AI::finitePoint({ s.EyeHeight, s.Range, s.Fov }) || !std::isfinite(s.Memory) || !std::isfinite(s.Hearing) || s.Range < 0 || s.Hearing < 0
		|| s.Memory < 0 || s.Fov <= 0 || s.Fov > 360) {
		throw std::invalid_argument("Invalid perception settings");
	}
}

}
#endif
