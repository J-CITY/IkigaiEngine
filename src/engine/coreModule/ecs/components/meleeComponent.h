#pragma once
#if USE_PHYSICS_3D
#include "characterMotorComponent.h"
#include "mathModule/math.h"
#include "particleSystemComponent.h"
#include "physics3dComponent.h"
#include "ragdollComponent.h"
#include <vector>

namespace IKIGAI::ECS {

class MeleeComponent : public ComponentBase {
public:
	struct Weapon {
		ComponentReference Body {};
		MATH::Vector3f Grip {};
		float Damage = 0;
		float SwingSeconds = 0;
		float ContactInterval = 0;
		template <class C> static void serde(C& c, Weapon& v) {
			serde::serde_struct(c, v)
				.field(&Weapon::Body, "Body")
				.field(&Weapon::Grip, "Grip")
				.field(&Weapon::Damage, "Damage")
				.field(&Weapon::SwingSeconds, "SwingSeconds")
				.field(&Weapon::ContactInterval, "ContactInterval", serde::attribute::default_ { 0.f });
		}
	};
	struct Target {
		ComponentReference Motor {};
		ComponentReference Burst {};
		ComponentReference HitEffect {};
		template <class C> static void serde(C& c, Target& v) {
			serde::serde_struct(c, v)
				.field(&Target::Motor, "Motor")
				.field(&Target::Burst, "Burst")
				.field(&Target::HitEffect, "HitEffect", serde::attribute::default_ { ComponentReference {} });
		}
	};
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		std::vector<Weapon> Weapons {};
		std::vector<Target> Targets {};
		float Health = 100;
		float RespawnSeconds = 3;
		float MaxArmStretch = 1.f;
		template <class C> static void serde(C& c, Descriptor& v) {
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "MeleeComponentType")
				.field(&Descriptor::Weapons, "Weapons")
				.field(&Descriptor::Targets, "Targets")
				.field(&Descriptor::Health, "Health", serde::attribute::default_ { 100.f })
				.field(&Descriptor::MaxArmStretch, "MaxArmStretch", serde::attribute::default_ { 1.f })
				.field(&Descriptor::RespawnSeconds, "RespawnSeconds", serde::attribute::default_ { 3.f });
		}
	};
	struct Input {
		bool pick = false;
		bool toss = false;
		bool shove = false;
		bool strike = false;
		bool running = false;
		float pitch = 15;
	};
	struct Dummy {
		UTILS::WeakPtr<CharacterMotorComponent> motor {};
		UTILS::WeakPtr<RagdollComponent> ragdoll {};
		UTILS::WeakPtr<ParticleSystemComponent<3>> burst {};
		float health = 0;
		float cooldown = 0;
		float downTime = 0;
		float respawn = 0;
		UTILS::WeakPtr<ParticleSystemComponent<3>> hitEffect {};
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
	Descriptor settings {};
	Input input {};
	std::vector<UTILS::WeakPtr<Physics3DComponent>> bodies {};
	std::vector<Dummy> targets {};
	UTILS::WeakPtr<RagdollComponent> player {};
	std::vector<int> armChain {};
	MATH::Vector3f previousLook {};
	float sweepReach = 0.f;
	size_t handSlot = 0;
	size_t weightSlot = 0;
	int held = -1;
	float swing = 0;
	float shoveCooldown = 0;
	float playerDownTime = 0;
	float gripTime = 0;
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
