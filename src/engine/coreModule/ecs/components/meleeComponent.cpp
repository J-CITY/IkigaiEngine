#include "meleeComponent.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/componentCatalog.h"
#include "coreModule/ecs/systems/meleeSystem.h"
#include "sceneModule/scene.h"
#include <cmath>
namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<MeleeComponent>();
}
MeleeComponent::MeleeComponent(UTILS::Ref<Object> owner)
	: ComponentBase(owner) {
	__NAME__ = GetComponentName<MeleeComponent>();
	settings.Type = GetType<MeleeComponent>();
}
MeleeComponent::MeleeComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& d)
	: MeleeComponent(owner) {
	settings = static_cast<const Descriptor&>(d);
	auto positive = [](float v) { return std::isfinite(v) && v > 0; };
	if (!positive(settings.Health) || !positive(settings.RespawnSeconds)) {
		throw std::invalid_argument("Invalid melee health or respawn delay");
	}
	if (!std::isfinite(settings.MaxArmStretch) || settings.MaxArmStretch < 1.f) {
		throw std::invalid_argument("Maximum arm stretch must be at least one");
	}
	for (const auto& w : settings.Weapons) {
		if (!positive(w.Damage) || !positive(w.SwingSeconds) || !std::isfinite(w.ContactInterval) || w.ContactInterval < 0
			|| !PHYSICS_COMMON::finite(w.Grip)) {
			throw std::invalid_argument("Invalid melee weapon settings");
		}
	}
}
void MeleeComponent::onFixedUpdate(std::chrono::duration<double> dt) {
	if (!settings.Weapons.empty() && obj->getScene() && !obj->getScene()->physics3dPaused() && dt.count() > 0) {
		MeleeSystem::step(*this, static_cast<float>(dt.count()));
	}
}
void MeleeComponent::onLateUpdate(std::chrono::duration<double>) {
	if (held >= 0 && !armChain.empty()) {
		MeleeSystem::poseGrip(*this);
	}
}
void MeleeComponent::onDisable() {
	input = {};
	held = -1;
	swing = 0;
	gripTime = 0;
	sweepReach = 0;
	shoveCooldown = 0;
	playerDownTime = 0;
}
}
#endif
