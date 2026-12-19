#include "characterMotorComponent.h"
#if USE_PHYSICS_3D
#include "skeletalStateGraphComponent.h"
namespace IKIGAI::ECS {
CharacterMotorComponent::CharacterMotorComponent(UTILS::Ref<Object> o)
	: ComponentBase(o) {
	__NAME__ = "CharacterMotorComponent";
	settings.Type = "class IKIGAI::ECS::CharacterMotorComponent";
}
CharacterMotorComponent::CharacterMotorComponent(UTILS::Ref<Object> o, const ComponentBase::Descriptor& d)
	: CharacterMotorComponent(o) {
	settings = static_cast<const Descriptor&>(d);
}
void CharacterMotorComponent::onDisable() {
	discardRootMotion();
	resetRequested = false;
}
SkeletalStateGraphComponent* CharacterMotorComponent::RootMotionCommand::source() {
	return graph ? static_cast<SkeletalStateGraphComponent*>(graph.get()) : nullptr;
}
void CharacterMotorComponent::queueRootMotion(
	SkeletalStateGraphComponent& source, MATH::Vector3f localDelta, float sampleSeconds, float clockSeconds) {
	if (auto* pending = mPendingRoot.source(); pending && pending != &source && pending->motionWarp.generation() == mPendingRoot.generation) {
		throw std::runtime_error("Multiple state graphs drive the same character motor");
	}
	mPendingRoot = { UTILS::WeakPtr<ComponentBase>(&source), source.motionWarp.generation(), localDelta, sampleSeconds, clockSeconds };
}
void CharacterMotorComponent::discardRootMotion() {
	if (auto* source = mPendingRoot.source(); source && source->motionWarp.generation() == mPendingRoot.generation) {
		source->motionWarp.cancel();
	}
	mPendingRoot = {};
}
}

#include "coreModule/ecs/componentCatalog.h"
namespace {
[[maybe_unused]] const bool kRegisterComponents = [] {
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::CharacterMotorComponent>();
	return true;
}();
}

#endif
