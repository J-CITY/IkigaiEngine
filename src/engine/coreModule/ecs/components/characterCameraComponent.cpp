#include "characterCameraComponent.h"
#if USE_PHYSICS_3D
#include "resourceModule/serviceManager.h"
#include "windowModule/window/window.h"
namespace IKIGAI::ECS {
CharacterCameraComponent::CharacterCameraComponent(UTILS::Ref<Object> o)
	: ComponentBase(o) {
	__NAME__ = GetComponentName<CharacterCameraComponent>();
	settings.Type = GetType<CharacterCameraComponent>();
}
CharacterCameraComponent::CharacterCameraComponent(UTILS::Ref<Object> o, const ComponentBase::Descriptor& d)
	: CharacterCameraComponent(o) {
	settings = static_cast<const Descriptor&>(d);
	const bool validView
		= settings.FirstPerson ? settings.PivotHeight > 0 : settings.Distance >= .5f && std::abs(settings.ShoulderOffset) <= settings.Distance;
	if (!(validView && std::isfinite(settings.Distance) && std::isfinite(settings.PivotHeight) && std::isfinite(settings.Sensitivity)
			&& settings.Sensitivity >= 0 && settings.FollowHalfLife >= 0 && settings.FollowHalfLife <= 2 && settings.HeightHalfLife >= 0
			&& settings.HeightHalfLife <= 2 && std::isfinite(settings.ShoulderOffset) && std::isfinite(settings.MaxLag) && settings.MaxLag >= 0)) {
		throw std::invalid_argument("Invalid character camera configuration");
	}
}
void CharacterCameraComponent::onDisable() {
	if (captured && RESOURCES::ServiceManager::Check<WINDOW::Window>()) {
		RESOURCES::ServiceManager::Get<WINDOW::Window>().setCursorVisible(true, false);
	}
	captured = false;
}

}

#include "coreModule/ecs/componentCatalog.h"
namespace {
[[maybe_unused]] const bool kRegisterComponents = [] {
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::CharacterCameraComponent>();
	IKIGAI::ECS::ComponentCatalog::instance().addAlias(
		typeid(IKIGAI::ECS::CharacterCameraComponent), "ThirdPersonCameraComponent", "class IKIGAI::ECS::ThirdPersonCameraComponent");
	return true;
}();
}

#endif
