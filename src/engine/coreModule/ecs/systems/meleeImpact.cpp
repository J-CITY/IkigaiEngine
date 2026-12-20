#include "meleeImpact.h"
#if USE_PHYSICS_3D
#include <algorithm>
#include <cmath>

namespace IKIGAI::ECS {
MeleeImpact evaluateMeleeImpact(
	const MeleeComponent::Weapon& weapon, const PHYSICS::Body& body, const PHYSICS::ImpactEvent& hit, bool swinging, bool sawing) {
	if (body.id != hit.bodyA && body.id != hit.bodyB) {
		return {};
	}
	// Knockdown weapons run along local +Z from the grip to the striking end.
	const float z = body.getPointInLocalSpace(hit.point).z;
	const bool cutting = sawing && weapon.ContactInterval > 0.f && z >= weapon.WorkingStart;
	if (!cutting && hit.closingSpeed < (swinging ? .65f : 2.4f)) {
		return {};
	}
	const float reach = std::max(.001f, body.shape.halfSize.z - weapon.Grip.z);
	const float lever = std::clamp((z - weapon.Grip.z) / reach, 0.f, 1.f);
	// Blend across the head/shaft boundary to avoid large damage jumps from
	// small changes in the manifold's representative point.
	const float working = std::clamp(.5f + (z - weapon.WorkingStart) / (.1f * reach), 0.f, 1.f);
	const float effectiveness = .18f + .28f * lever + .54f * working;

	// closingSpeed is the pre-solve relative velocity at the contact projected
	// onto its normal, including both angular velocities. Glancing swipes are
	// weaker even when the tip moves fast. Scale by the square root of the
	// normal kinetic energy relative to a 1.5 kg weapon striking at 8 m/s.
	const float mass = body.getMass();
	const float speed = hit.closingSpeed;
	const float transfer = std::clamp(hit.normalImpulse / std::max(.001f, mass * speed), 0.f, 1.f);
	const float load = (speed / 8.f) * std::sqrt(mass / 1.5f) * (.8f + .2f * transfer);
	// Soften the high end before applying the grip penalty. Even a very fast
	// pommel strike should do less damage than a solid hit with the head.
	const float strength = effectiveness * (load <= 1.f ? load : 2.f - 1.f / load);
	MeleeImpact result;
	result.direction = hit.bodyA == body.id ? hit.normal : -hit.normal;
	result.cutting = cutting;
	// The powered chain still cuts at rest, with little knockback per tick.
	result.strength = cutting ? .14f + .16f * strength : strength;
	result.damage = weapon.Damage * (cutting ? .8f + .2f * lever + .16f * strength : strength);
	result.impulse = std::min(245.f, 140.f * result.strength);
	return result;
}
}
#endif
