#include "flexItemComponent.h"
#include "coreModule/ecs/componentCatalog.h"
namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<FlexItemComponent>(StorageType::Sparse, true);
}
FlexItemComponent::FlexItemComponent(UTILS::Ref<Object> object)
	: FlexItemComponent(object, Descriptor {}) { }
FlexItemComponent::FlexItemComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(object) {
	__NAME__ = GetComponentName<FlexItemComponent>();
	setSizing(static_cast<const Descriptor&>(descriptor).Sizing);
}
FlexItemComponent::Descriptor FlexItemComponent::getDescriptor() const {
	return { {}, GetType<FlexItemComponent>(), mSizing };
}
const GUI::FlexSizing& FlexItemComponent::sizing() const {
	return mSizing;
}
void FlexItemComponent::setSizing(const GUI::FlexSizing& sizing) {
	sizing.validate();
	mSizing = sizing;
}
}
