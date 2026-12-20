#pragma once
#if USE_PHYSICS_3D
#include "characterMotorComponent.h"
#include "coreModule/ecs/systems/meleeCoop.h"
#include "coreModule/ecs/systems/meleeDurability.h"
#include "coreModule/ecs/systems/meleeFeedback.h"
#include "coreModule/ecs/systems/meleeReaction.h"
#include "mathModule/math.h"
#include "particleSystemComponent.h"
#include "physics3dComponent.h"
#include "ragdollComponent.h"
#include <random>
#include <vector>

namespace IKIGAI::RENDER {
class ModelInterface;
}
namespace IKIGAI::ECS {

class MeleeComponent : public ComponentBase {
public:
	enum class WeaponKind { Sword, Bat, Hammer, Saw };
	enum class Stroke { Side, Backhand, Overhead, Rising, Thrust };
	struct Weapon {
		WeaponKind Kind = WeaponKind::Sword;
		float Durability = 12.f;
		ComponentReference Body {};
		MATH::Vector3f Grip {};
		float GripHalfLength = .15f;
		float Damage = 0;
		float SwingSeconds = 0;
		float ContactInterval = 0;
		float WorkingStart = 0.f;
		template <class C> static void serde(C& c, Weapon& v) {
			serde::serde_struct(c, v)
				.field(&Weapon::Kind, "Kind", serde::attribute::default_ { WeaponKind::Sword })
				.field(&Weapon::Durability, "Durability", serde::attribute::default_ { 12.f })
				.field(&Weapon::Body, "Body")
				.field(&Weapon::Grip, "Grip")
				.field(&Weapon::GripHalfLength, "GripHalfLength", serde::attribute::default_ { .15f })
				.field(&Weapon::Damage, "Damage")
				.field(&Weapon::SwingSeconds, "SwingSeconds")
				.field(&Weapon::WorkingStart, "WorkingStart", serde::attribute::default_ { 0.f })
				.field(&Weapon::ContactInterval, "ContactInterval", serde::attribute::default_ { 0.f });
		}
	};
	struct Target {
		ComponentReference Motor {};
		ComponentReference Burst {};
		ComponentReference HitEffect {};
		ComponentReference HeldWeapon {};
		template <class C> static void serde(C& c, Target& v) {
			serde::serde_struct(c, v)
				.field(&Target::Motor, "Motor")
				.field(&Target::Burst, "Burst")
				.field(&Target::HeldWeapon, "HeldWeapon", serde::attribute::default_ { ComponentReference {} })
				.field(&Target::HitEffect, "HitEffect", serde::attribute::default_ { ComponentReference {} });
		}
	};
	struct Tuning {
		float Speed = 1.f;
		float Strength = 1.f;
		float MaxHealth = 100.f;
		float Sensitivity = 1.f;
		float Reach = .42f;
		float Softness = 1.f;
		float SwingSpeed = 1.f;
		float Damage = 1.f;
		float Recoil = 1.f;
		bool DisarmOnImpact = true;
		float DisarmChance = 65.f;
		float WearRate = 1.f;
		float Feedback = 1.f;
		template <class C> static void serde(C& c, Tuning& v) {
			serde::serde_struct(c, v)
				.field(&Tuning::Speed, "Speed", serde::attribute::default_ { 1.f })
				.field(&Tuning::Strength, "Strength", serde::attribute::default_ { 1.f })
				.field(&Tuning::MaxHealth, "MaxHealth", serde::attribute::default_ { 100.f })
				.field(&Tuning::Sensitivity, "Sensitivity", serde::attribute::default_ { 1.f })
				.field(&Tuning::Reach, "Reach", serde::attribute::default_ { .42f })
				.field(&Tuning::Softness, "Softness", serde::attribute::default_ { 1.f })
				.field(&Tuning::SwingSpeed, "SwingSpeed", serde::attribute::default_ { 1.f })
				.field(&Tuning::Damage, "Damage", serde::attribute::default_ { 1.f })
				.field(&Tuning::Recoil, "Recoil", serde::attribute::default_ { 1.f })
				.field(&Tuning::DisarmOnImpact, "DisarmOnImpact", serde::attribute::default_ { true })
				.field(&Tuning::WearRate, "WearRate", serde::attribute::default_ { 1.f })
				.field(&Tuning::Feedback, "Feedback", serde::attribute::default_ { 1.f })
				.field(&Tuning::DisarmChance, "DisarmChance", serde::attribute::default_ { 65.f });
		}
	};
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		std::vector<Weapon> Weapons {};
		std::vector<Target> Targets {};
		float Health = 100;
		float RespawnSeconds = 3;
		float MaxArmStretch = 1.f;
		int HeldWeaponMask = -1;
		bool LeftHand = false;
		ComponentReference BreakEffect {};
		ComponentReference ClashEffect {};
		Tuning Player {};
		template <class C> static void serde(C& c, Descriptor& v) {
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "MeleeComponentType")
				.field(&Descriptor::Weapons, "Weapons")
				.field(&Descriptor::Targets, "Targets")
				.field(&Descriptor::Player, "Player", serde::attribute::default_ { Tuning {} })
				.field(&Descriptor::Health, "Health", serde::attribute::default_ { 100.f })
				.field(&Descriptor::MaxArmStretch, "MaxArmStretch", serde::attribute::default_ { 1.f })
				.field(&Descriptor::LeftHand, "LeftHand", serde::attribute::default_ { false })
				.field(&Descriptor::BreakEffect, "BreakEffect", serde::attribute::default_ { ComponentReference {} })
				.field(&Descriptor::ClashEffect, "ClashEffect", serde::attribute::default_ { ComponentReference {} })
				.field(&Descriptor::HeldWeaponMask, "HeldWeaponMask", serde::attribute::default_ { -1 })
				.field(&Descriptor::RespawnSeconds, "RespawnSeconds", serde::attribute::default_ { 3.f });
		}
	};
	struct Input {
		bool pick = false;
		bool toss = false;
		bool shove = false;
		bool strike = false;
		bool running = false;
		bool leftPick = false;
		bool leftStrike = false;
		bool leftRunning = false;
		bool leftToss = false;
		bool grab = false;
		bool block = false;
		bool thrust = false;
		float wheel = 0.f;
		float pitch = 15;
	};
	struct GripState {
		std::vector<int> armChain {};
		float disarmCooldown = 0.f;
		float snagTime = 0.f;
		float stability = 100.f;
		float fatigue = 0.f;
	};
	struct Hand {
		GripState grip {};
		int held = -1;
		size_t handSlot = 0;
		size_t weightSlot = 0;
		float gripTime = 0.f;
		float swing = 0.f;
		float charge = 0.f;
		float queued = 0.f;
		float power = 0.f;
		float hitStop = 0.f;
		float sweepReach = 0.f;
		float shock = 0.f;
		float aimYaw = 0.f;
		float aimPitch = 0.f;
		float reachOffset = 0.f;
		bool charging = false;
		Stroke stroke = Stroke::Side;
		MATH::Vector3f previousLook {};
		void clear();
	};
	struct Dummy : Hand {
		UTILS::WeakPtr<CharacterMotorComponent> motor {};
		UTILS::WeakPtr<RagdollComponent> ragdoll {};
		UTILS::WeakPtr<ParticleSystemComponent<3>> burst {};
		float health = 0;
		float cooldown = 0;
		float downTime = 0;
		float respawn = 0;
		UTILS::WeakPtr<ParticleSystemComponent<3>> hitEffect {};
		MeleeReaction reaction {};
		float shoveCooldown = 0.f;
		float parryWindow = 0.f;
		bool blocking = false;
	};
	explicit MeleeComponent(UTILS::Ref<Object>);
	MeleeComponent(UTILS::Ref<Object>, const ComponentBase::Descriptor&);
	Descriptor getDescriptor() const {
		return settings;
	}
	static auto GetMembers() {
		return std::tuple {};
	}
	void onFixedUpdate(std::chrono::duration<double>) override;
	void onLateUpdate(std::chrono::duration<double>) override;
	void onDisable() override;
	void setTuning(const Tuning& values);
	Descriptor settings {};
	Tuning tuning {};
	bool settingsOpen = false;
	float health = 100.f;
	float respawn = 0.f;
	float injuryCooldown = 0.f;
	Input input {};
	std::vector<UTILS::WeakPtr<Physics3DComponent>> bodies {};
	std::vector<Dummy> targets {};
	UTILS::WeakPtr<RagdollComponent> player {};
	std::shared_ptr<RENDER::ModelInterface> firstPersonModel {};
	UTILS::WeakPtr<ParticleSystemComponent<3>> breakEffect {};
	UTILS::WeakPtr<ParticleSystemComponent<3>> clashEffect {};
	std::vector<MeleeDurability> wear {};
	MeleeFeedback feedback {};
	MeleeCoop coop {};
	Hand right {};
	Hand left {};
	float parryWindow = 0.f;
	float parryFlash = 0.f;
	float guardBreak = 0.f;
	float hitFlash = 0.f;
	float clashCooldown = 0.f;
	float impactPower = 0.f;
	bool blocking = false;
	bool braced = false;
	int grabbed = -1;
	std::minstd_rand disarmRandom {};
	MATH::Vector3f recoilVelocity {};
	float strain = 0.f;
	float shoveCooldown = 0.f;
	float playerDownTime = 0.f;
	uint64_t lastTick = 0;
};
template <> inline std::string GetType<MeleeComponent>() {
	return "class IKIGAI::ECS::MeleeComponent";
}
template <> inline std::string GetComponentName<MeleeComponent>() {
	return "MeleeComponent";
}
}
#endif
