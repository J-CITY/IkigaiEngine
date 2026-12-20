#pragma once
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/meleeComponent.h"
#include "physicsModule/impactEvent.h"

namespace IKIGAI::ECS {
struct MeleeImpact {
	float damage = 0.f;
	MATH::Vector3f direction {};
	float strength = 0.f;
	float impulse = 0.f;
	bool cutting = false;
};

// Resolve one contact before applying any target-specific hit zone multipliers.
MeleeImpact evaluateMeleeImpact(
	const MeleeComponent::Weapon& weapon, const PHYSICS::Body& body, const PHYSICS::ImpactEvent& hit, bool swinging, bool sawing);
}
#endif
