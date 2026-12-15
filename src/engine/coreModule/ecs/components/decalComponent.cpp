#include "decalComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "coreModule/ecs/object.h"
#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
DecalComponent::DecalComponent(UTILS::Ref<Object> object)
	: ComponentBase(object) {
	__NAME__ = GetComponentName<DecalComponent>();
	mSettings.Type = GetType<DecalComponent>();
}
DecalComponent::DecalComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: DecalComponent(object) {
	setDescriptor(static_cast<const Descriptor&>(descriptor));
}
DecalComponent::Descriptor DecalComponent::getDescriptor() const {
	return mSettings;
}
void DecalComponent::setDescriptor(const Descriptor& value) {
	const auto unit = [](float v) { return v >= 0.f && v <= 1.f; };
	const auto& color = value.Color;
	const auto& rect = value.AtlasRect;
	if (!unit(color.x) || !unit(color.y) || !unit(color.z) || !unit(color.w) || !unit(rect.x) || !unit(rect.y)
		|| !(rect.z > 0.f && rect.x + rect.z <= 1.f && rect.w > 0.f && rect.y + rect.w <= 1.f)) {
		throw std::invalid_argument("Invalid DecalComponent Color or AtlasRect");
	}
	if (!(value.Roughness == -1.f || unit(value.Roughness)) || !(value.Metallic == -1.f || unit(value.Metallic)) || !unit(value.NormalStrength)
		|| value.Channels < 1 || value.Channels > 7 || !std::isfinite(value.Emission) || value.Emission < 0.f
		|| !(value.MaxAngle > 0.f && value.MaxAngle <= 90.f) || !std::isfinite(value.FadeDistance) || value.FadeDistance < 0.f) {
		throw std::invalid_argument("Invalid DecalComponent surface, projection, channels or fade settings");
	}
	mSettings = value;
	mSettings.Type = GetType<DecalComponent>();
}
}
namespace {
[[maybe_unused]] const bool kRegisterDecal = [] {
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::DecalComponent>();
	return true;
}();
}
