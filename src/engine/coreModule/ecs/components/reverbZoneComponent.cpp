#include "reverbZoneComponent.h"
#include "coreModule/ecs/componentCatalog.h"
namespace IKIGAI::ECS {
namespace {
	const bool registered = ComponentCatalog::enroll<ReverbZoneComponent>();
}
ReverbZoneComponent::ReverbZoneComponent(UTILS::Ref<Object> owner)
	: ReverbZoneComponent(owner, Descriptor {}) { }
ReverbZoneComponent::ReverbZoneComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<ReverbZoneComponent>();
	if (!(mSettings.Radius > 0.f && std::isfinite(mSettings.Radius) && mSettings.BlendDistance > 0.f && mSettings.BlendDistance <= mSettings.Radius
			&& mSettings.Wet >= 0.f && mSettings.Wet <= 1.f)) {
		throw std::invalid_argument("Invalid reverb zone");
	}
}
float ReverbZoneComponent::wetAt(float distance) const {
	return mSettings.Wet * std::clamp((mSettings.Radius - distance) / mSettings.BlendDistance, 0.f, 1.f);
}
}
