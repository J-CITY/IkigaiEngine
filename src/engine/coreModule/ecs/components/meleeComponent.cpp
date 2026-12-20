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
	setTuning(settings.Player);
	auto positive = [](float v) { return std::isfinite(v) && v > 0; };
	if (!positive(settings.Health) || !positive(settings.RespawnSeconds)) {
		throw std::invalid_argument("Invalid melee health or respawn delay");
	}
	if (!std::isfinite(settings.MaxArmStretch) || settings.MaxArmStretch < 1.f) {
		throw std::invalid_argument("Maximum arm stretch must be at least one");
	}
	for (const auto& w : settings.Weapons) {
		if (!positive(w.Durability) || !positive(w.GripHalfLength) || !positive(w.Damage) || !positive(w.SwingSeconds)
			|| !std::isfinite(w.ContactInterval) || w.ContactInterval < 0 || !std::isfinite(w.WorkingStart) || !PHYSICS_COMMON::finite(w.Grip)) {
			throw std::invalid_argument("Invalid melee weapon settings");
		}
	}
}
void MeleeComponent::setTuning(const Tuning& values) {
	auto valid = [](float value, float minimum, float maximum) { return value >= minimum && value <= maximum; };
	if (!valid(values.Speed, .25f, 2.f) || !valid(values.Strength, .25f, 3.f) || !valid(values.MaxHealth, 1.f, 500.f)
		|| !valid(values.Sensitivity, .25f, 3.f) || !valid(values.Reach, 0.f, .65f) || !valid(values.Softness, 0.f, 1.f)
		|| !valid(values.SwingSpeed, .5f, 2.f) || !valid(values.Damage, .1f, 3.f) || !valid(values.Recoil, 0.f, 2.f)
		|| !valid(values.WearRate, 0.f, 5.f) || !valid(values.Feedback, 0.f, 1.f) || !valid(values.DisarmChance, 0.f, 100.f)) {
		throw std::invalid_argument("Invalid melee player settings");
	}
	health = (health / tuning.MaxHealth) * values.MaxHealth;
	tuning = values;
}
void MeleeComponent::onFixedUpdate(std::chrono::duration<double> dt) {
	if (!settings.Weapons.empty() && obj->getScene() && !obj->getScene()->physics3dPaused() && dt.count() > 0) {
		MeleeSystem::step(*this, static_cast<float>(dt.count()));
	}
}
void MeleeComponent::onLateUpdate(std::chrono::duration<double>) {
	if (settings.MaxArmStretch > 1.f && (right.held >= 0 || left.held >= 0)) {
		MeleeSystem::poseGrip(*this);
	}
}
void MeleeComponent::Hand::clear() {
	auto chain = std::move(grip.armChain);
	const auto position = handSlot;
	const auto weight = weightSlot;
	*this = {};
	grip.armChain = std::move(chain);
	handSlot = position;
	weightSlot = weight;
}
void MeleeComponent::onDisable() {
	coop.stop();
	settingsOpen = false;
	respawn = 0.f;
	injuryCooldown = 0.f;
	health = tuning.MaxHealth;
	MeleeSystem::releaseWeapon(*this, right.held);
	MeleeSystem::releaseWeapon(*this, left.held);
	input = {};
	blocking = braced = false;
	grabbed = -1;
	parryWindow = parryFlash = guardBreak = hitFlash = clashCooldown = 0.f;
	strain = 0.f;
	recoilVelocity = {};
	shoveCooldown = 0;
	playerDownTime = 0;
}
}
#endif
