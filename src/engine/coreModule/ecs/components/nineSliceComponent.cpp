#include "nineSliceComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<NineSliceComponent>();
}
NineSliceComponent::NineSliceComponent(UTILS::Ref<Object> owner)
	: NineSliceComponent(owner, Descriptor {}) { }
NineSliceComponent::NineSliceComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<NineSliceComponent>();
	auto& s = mSettings;
	if (!(s.Margins.x >= 0 && s.Margins.y >= 0 && s.Margins.z >= 0 && s.Margins.w >= 0 && s.Size.x >= 0 && s.Size.y >= 0)) {
		throw std::invalid_argument("Invalid nine-slice size or margins");
	}
}

}
