#include "camera2DComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<Camera2DComponent>();
}
Camera2DComponent::Camera2DComponent(UTILS::Ref<Object> owner)
	: Camera2DComponent(owner, Descriptor {}) { }
Camera2DComponent::Camera2DComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<Camera2DComponent>();
	auto& s = mSettings;
	if (!(s.Zoom > 0 && s.ReferenceHeight >= 0 && s.Bounds.z >= 0 && s.Bounds.w >= 0)) {
		throw std::invalid_argument("Invalid 2D camera bounds or zoom");
	}
}

}
