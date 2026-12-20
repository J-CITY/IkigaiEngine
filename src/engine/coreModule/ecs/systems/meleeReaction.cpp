#include "meleeReaction.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/ragdollComponent.h"
#include "coreModule/ecs/object.h"
#include "meleeImpact.h"
#include "sceneModule/scene.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace IKIGAI::ECS {
namespace {
	using Zone = SKELETON::HitZone;
	using Vec = MATH::Vector3f;
	struct Response {
		float damage = 1.f;
		float stagger = 1.f;
		float carry = 1.f;
		float localSpeed = 2.f;
	};
	Response response(Zone zone) {
		// Loose extremities move more locally and transmit less to the trunk.
		switch (zone) {
		case Zone::Head:
			return { 1.35f, 1.22f, 1.f, 4.8f };
		case Zone::Arm:
			return { .7f, .64f, .76f, 6.5f };
		case Zone::Leg:
			return { .8f, 1.08f, .82f, 4.6f };
		case Zone::Foot:
			return { .65f, 1.15f, .65f, 6.5f };
		case Zone::Pelvis:
			return { .95f, 1.f, 1.f, 2.8f };
		case Zone::Torso:
			return {};
		}
		return {};
	}
	struct Contact {
		std::size_t index = 0;
		Vec center {};
		float mass = 0.f;
	};
	// Find the upper chest for a shove or the leading shin for a buckle.
	// Both are sampled in the simulation, before render interpolation.
	std::optional<Contact> contact(RagdollComponent& ragdoll, Zone zone, Vec direction) {
		const auto* simulation = ragdoll.simulation();
		if (!simulation) {
			return {};
		}
		auto& world = ragdoll.obj->getScene()->physics3d();
		const auto& ids = simulation->bodies();
		std::optional<Contact> result;
		float best = 0.f;
		for (std::size_t i = 0; i < ids.size(); ++i) {
			if (ragdoll.segment(i).zone != zone) {
				continue;
			}
			const auto* body = world.body(ids[i]);
			if (!body) {
				continue;
			}
			const Vec center = body->getPosition();
			const float score = zone == Zone::Leg ? .35f * center.dot(direction) - center.y : center.y;
			if (!result || score > best) {
				result = Contact { i, center, body->getMass() };
				best = score;
			}
		}
		return result;
	}
}
float MeleeReaction::damageScale(SKELETON::HitZone zone) {
	return response(zone).damage;
}
void MeleeReaction::advance(RagdollComponent& ragdoll, float dt) {
	if (ragdoll.state() != RagdollState::Active) {
		// A natural fall, reset or recovery cancels any pending follow-through.
		*this = {};
		return;
	}
	mShoveCooldown = std::max(0.f, mShoveCooldown - dt);
	if (mFallDelay > 0.f) {
		mFallDelay = std::max(0.f, mFallDelay - dt);
		if (mFallDelay == 0.f) {
			ragdoll.push(mFallImpulse);
			ragdoll.activate();
			*this = {};
		}
		return;
	}
	// Only the part of this fixed step after the daze contributes to recovery.
	mStagger = std::max(0.f, mStagger - .56f * std::max(0.f, dt - mRecoveryDelay));
	mRecoveryDelay = std::max(0.f, mRecoveryDelay - dt);
}
void MeleeReaction::stagger(RagdollComponent& ragdoll, Vec impulse, float load) {
	if (mFallDelay > 0.f) {
		ragdoll.push(impulse);
		return;
	}
	mStagger += load;
	mRecoveryDelay = std::max(mRecoveryDelay, .1f);
	if (mStagger < 1.f) {
		// The active balance solver sees this momentum and plans its own
		// collision-tested catch step when the support area is exceeded.
		ragdoll.push(impulse);
		return;
	}
	// Keep the drives on briefly while a loaded knee gives way. Reserve
	// part of this impact for the transfer to passive simulation.
	const float speed = impulse.magnitude();
	const Vec direction = impulse * (1.f / std::max(.001f, speed));
	mFallDelay = std::clamp(.15f - .13f * (mStagger - 1.f), .06f, .15f);
	mFallImpulse = impulse * .65f + Vec { 0, .16f * speed, 0 };
	ragdoll.push(impulse * .35f);
	if (const auto knee = contact(ragdoll, Zone::Leg, direction)) {
		const Vec forward = ragdoll.obj->tryGetTransform()->getWorldRotation() * Vec { 0, 0, 1 };
		ragdoll.applyImpulse(knee->index, (forward * 2.5f + Vec { 0, -.8f, 0 }) * knee->mass, knee->center + Vec { 0, .1f, 0 });
	}
	if (const auto pelvis = contact(ragdoll, Zone::Pelvis, direction)) {
		ragdoll.applyImpulse(pelvis->index, Vec { 0, -1.8f * pelvis->mass, 0 }, pelvis->center);
	}
}
void MeleeReaction::shove(RagdollComponent& ragdoll, Vec direction, float strength, bool sprinting) {
	// A shoulder charge can overlap a target for several fixed ticks.
	if (ragdoll.state() != RagdollState::Active || mShoveCooldown > 0.f || mFallDelay > 0.f || strength <= 0.f) {
		return;
	}
	direction.y = 0.f;
	const float length = direction.magnitude();
	if (length < .001f) {
		return;
	}
	direction *= 1.f / length;
	mShoveCooldown = .36f;
	const Vec forward = ragdoll.obj->tryGetTransform()->getWorldRotation() * Vec { 0, 0, 1 };
	// Bracing is easiest facing the push and hardest with the back turned.
	const float facing = std::clamp(direction.dot(forward), -1.f, 1.f);
	const float load = strength * (sprinting ? .86f : .67f) * (1.24f + .24f * facing);
	const float budget = std::min(320.f, strength * (sprinting ? 174.f : 128.f));
	float local = 0.f;
	if (const auto chest = contact(ragdoll, Zone::Torso, direction)) {
		local = std::min(.3f * budget, 3.f * chest->mass);
		const Vec point = chest->center - direction * .12f + Vec { 0, .08f, 0 };
		ragdoll.applyImpulse(chest->index, direction * local, point);
	}
	stagger(ragdoll, direction * (budget - local), load);
}
void MeleeReaction::apply(RagdollComponent& ragdoll, std::size_t index, Vec point, const MeleeImpact& impact) {
	const auto& segment = ragdoll.segment(index);
	const auto zone = segment.zone;
	const auto profile = response(zone);
	const Vec forward = ragdoll.obj->tryGetTransform()->getWorldRotation() * Vec { 0, 0, 1 };
	const float fromBehind = impact.direction.dot(forward);
	const bool low = zone == Zone::Leg || zone == Zone::Foot;
	// A sweep removes support. A downward blow on the same foot does not.
	const float sweep = low ? std::clamp(1.f - std::abs(impact.direction.y), 0.f, 1.f) : 0.f;
	const float vulnerability = 1.f + .42f * sweep + .2f * std::max(0.f, fromBehind);
	const float load = profile.stagger * vulnerability * impact.strength;

	// Split the gameplay impulse. Applying the entire launch at the contact
	// would spin a light wrist or ankle violently around its joint.
	const float budget = profile.carry * impact.impulse;
	const float local = std::min(.6f * budget, segment.body.mass * profile.localSpeed * std::min(impact.strength, 1.25f));
	Vec kick = impact.direction;
	if (low) {
		kick.y += .55f * sweep;
	}
	else if (zone == Zone::Torso) {
		// Fold over a frontal body blow. Off-centre hits twist the spine
		// through the actual contact lever arm.
		kick.y += .6f * std::min(0.f, fromBehind);
	}
	ragdoll.applyImpulse(index, kick * local, point);
	if (ragdoll.state() == RagdollState::Active) {
		if (zone == Zone::Head) {
			mRecoveryDelay = std::max(mRecoveryDelay, .55f * impact.strength);
		}
		// Sweeps leave the torso behind the departing feet.
		const Vec impulse = impact.direction * ((budget - local) * (1.f - .62f * sweep));
		stagger(ragdoll, impulse, impact.cutting ? 1.75f * load : load);
	}
	else if (ragdoll.recovering() && load >= 1.f) {
		ragdoll.activate();
	}
}
}
#endif
