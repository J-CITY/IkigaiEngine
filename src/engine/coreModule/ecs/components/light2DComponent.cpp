#include "light2DComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<Light2DComponent>();
}
Light2DComponent::Light2DComponent(UTILS::Ref<Object> owner)
	: Light2DComponent(owner, Descriptor {}) { }
Light2DComponent::Light2DComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<Light2DComponent>();
	auto& s = mSettings;
	if (!(s.Radius > 0 && s.Height > 0 && s.Intensity >= 0 && s.ConeDegrees > 0 && s.ConeDegrees <= 360 && s.LightLayer >= 0 && s.LightLayer <= 31)) {
		throw std::invalid_argument("Invalid 2D light");
	}
}

}
