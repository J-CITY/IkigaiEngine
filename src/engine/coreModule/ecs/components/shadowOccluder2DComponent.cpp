#include "shadowOccluder2DComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<ShadowOccluder2DComponent>();
}
ShadowOccluder2DComponent::ShadowOccluder2DComponent(UTILS::Ref<Object> owner)
	: ShadowOccluder2DComponent(owner, Descriptor {}) { }
ShadowOccluder2DComponent::ShadowOccluder2DComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<ShadowOccluder2DComponent>();
	auto& s = mSettings;
	if (s.LightLayer < 0 || s.LightLayer > 31 || s.Points.size() > 64 || (!s.Points.empty() && s.Points.size() < (s.Closed ? 3u : 2u))) {
		throw std::invalid_argument("Invalid 2D occluder");
	}
}

}
