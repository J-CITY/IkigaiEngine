#include "ropeComponent.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/object.h"
namespace IKIGAI::ECS {
RopeComponent::RopeComponent(UTILS::Ref<Object> object)
	: ComponentBase(object) {
	__NAME__ = "RopeComponent";
	settings.Type = GetType<RopeComponent>();
}
RopeComponent::RopeComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: RopeComponent(object) {
	settings = static_cast<const Descriptor&>(descriptor);
	settings.Type = GetType<RopeComponent>();
}
}
#include "coreModule/ecs/componentCatalog.h"
namespace {
[[maybe_unused]] const bool kRegisterComponents = [] {
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::RopeComponent>();
	return true;
}();
}
#endif
