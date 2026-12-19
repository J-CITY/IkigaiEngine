#include "climbingSystem.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/characterMotorComponent.h"
#include "coreModule/ecs/components/climbingComponent.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace IKIGAI::ECS {
namespace {
	using PHYSICS::Vec3;
	using Phase = ClimbingComponent::Phase;
	using Hand = ClimbingComponent::Hand;
	using Settings = ClimbingComponent::Descriptor;

	// Markers are on the wall surface, whereas the IK target is at the wrist.
	PHYSICS::QUERY::Hit visibleHold(
		const PHYSICS::PhysicWorld& world, Vec3 shoulder, Vec3 forward, Vec3 marker, const Settings& settings, PHYSICS::QUERY::Filter filter) {
		const auto delta = marker - shoulder;
		if (delta.dot(forward) <= 0.f || delta.magnitude() > settings.ArmReach + settings.PalmOffset) {
			return {};
		}
		filter.staticsOnly = true;
		const auto hit = PHYSICS::QUERY::raycast(world, shoulder, delta + PHYSICS::CHARACTER::unit(delta) * .04f, filter);
		if (!hit || hit.normal.dot(forward) > -.7f || std::abs(hit.normal.y) > .3f || (hit.point - marker).magnitude() > .025f
			|| (hit.point + hit.normal * settings.PalmOffset - shoulder).magnitude() > settings.ArmReach) {
			return {};
		}
		return hit;
	}

	void updateHand(const PHYSICS::PhysicWorld& world, ClimbingComponent& c, size_t index, bool requested, Vec3 shoulder, Vec3 forward,
		PHYSICS::QUERY::Filter filter, float dt) {
		auto& hand = c.hands[index];
		const auto& other = c.hands[1 - index];
		const auto& settings = c.settings;
		const float fade = dt / settings.ReachSeconds;
		if (hand.phase == Phase::Reaching || hand.phase == Phase::Planted) {
			const auto marker = settings.Holds.empty() ? hand.target - hand.normal * settings.PalmOffset : settings.Holds.at(hand.hold);
			const auto hit = requested ? visibleHold(world, shoulder, forward, marker, settings, filter) : PHYSICS::QUERY::Hit {};
			if (!hit || hit.body != hand.body) {
				hand.phase = Phase::Releasing;
			}
		}
		if (hand.phase == Phase::Releasing) {
			hand.weight = std::max(0.f, hand.weight - fade);
			if (hand.weight == 0.f) {
				hand = {};
			}
			return;
		}
		if (hand.phase == Phase::Free && requested) {
			float best = std::numeric_limits<float>::max();
			const auto aim = shoulder + Vec3 { 0, settings.ArmReach * .55f, 0 };
			// An empty marker list allows surface climbing. Probe above the shoulder
			// first, then lower the grip near a ledge. Revalidate the fixed contact
			// point on the original collider each tick, just like an authored hold.
			if (settings.Holds.empty()) {
				filter.staticsOnly = true;
				for (const float height : { .65f, .4f, .15f, 0.f, -.2f }) {
					const auto delta = PHYSICS::CHARACTER::unit(forward + Vec3 { 0, height, 0 }) * (settings.ArmReach + settings.PalmOffset);
					const auto hit = PHYSICS::QUERY::raycast(world, shoulder, delta, filter);
					if (!hit || !visibleHold(world, shoulder, forward, hit.point, settings, filter)) {
						continue;
					}
					auto target = hit.point + hit.normal * settings.PalmOffset;
					if (other.phase != Phase::Free && (other.target - target).magnitude() < settings.PalmOffset) {
						continue;
					}
					hand.phase = Phase::Reaching;
					hand.body = hit.body;
					hand.normal = hit.normal;
					hand.target = target;
					break;
				}
			}
			for (size_t i = 0; i < settings.Holds.size(); ++i) {
				if (other.phase != Phase::Free && other.hold == i) {
					continue;
				}
				const auto marker = settings.Holds[i];
				const float cost = (marker - aim).squareMagnitude();
				if (cost >= best) {
					continue;
				}
				const auto hit = visibleHold(world, shoulder, forward, marker, settings, filter);
				if (hit) {
					best = cost;
					hand.phase = Phase::Reaching;
					hand.body = hit.body;
					hand.hold = i;
					hand.normal = hit.normal;
					hand.target = hit.point + hit.normal * settings.PalmOffset;
				}
			}
		}
		if (hand.phase == Phase::Reaching) {
			hand.weight = std::min(1.f, hand.weight + fade);
			if (hand.weight >= 1.f) {
				hand.phase = Phase::Planted;
			}
		}
	}
}

bool ClimbingSystem::update(const PHYSICS::PhysicWorld& world, CharacterMotorComponent& m, ClimbingComponent& c, float dt) {
	auto& motor = m.motor;
	const auto& settings = c.settings;
	const auto rotation = MATH::QuaternionF(Vec3 { 0, m.heading, 0 });
	const auto forward = rotation * Vec3 { 0, 0, 1 };
	const auto right = rotation * Vec3 { -1, 0, 0 };
	const Vec3 up { 0, 1, 0 };
	const auto shoulder = [&](size_t index) {
		return motor.capsule.feet + up * settings.ShoulderHeight + right * (index ? settings.ShoulderOffset : -settings.ShoulderOffset);
	};
	const bool held = c.supported();
	for (size_t i = 0; i < c.hands.size(); ++i) {
		updateHand(world, c, i, i ? c.rightRequested : c.leftRequested, shoulder(i), forward, motor.filter, dt);
	}
	const bool supported = c.supported();
	if (held && !supported) {
		motor.grounded = false;
		motor.coyote = 0.f;
	}
	if (supported) {
		m.discardRootMotion();
		m.motionStep.owner = CharacterMotionOwner::Climbing;
		// While hanging, forward input climbs vertically and sideways input follows the wall.
		const auto horizontal = PHYSICS::CHARACTER::unit(m.wish, { 0, 0, 0 });
		const auto delta = (up * horizontal.dot(forward) + right * horizontal.dot(right)) * (settings.Speed * dt);
		m.motionStep.requestedDelta = delta;
		// Intersect the allowable travel intervals of the supporting arms along this step.
		float fraction = 1.f;
		for (size_t i = 0; i < c.hands.size(); ++i) {
			const auto& hand = c.hands[i];
			const float distanceSquared = delta.squareMagnitude();
			if (hand.phase != Phase::Planted || distanceSquared < 1.e-12f) {
				continue;
			}
			const auto offset = shoulder(i) - hand.target;
			const float projection = offset.dot(delta);
			// Leave a small margin so a rounding error at full extension cannot drop the grip next tick.
			const float reach = settings.ArmReach * .9999f;
			const float slack = std::max(0.f, reach * reach - offset.squareMagnitude());
			const float end = (std::sqrt(projection * projection + distanceSquared * slack) - projection) / distanceSquared;
			fraction = std::min(fraction, end);
		}
		auto applied = delta * fraction;
		if (const auto hit = PHYSICS::CHARACTER::sweep(world, motor.capsule, applied, motor.filter)) {
			applied = applied * hit.fraction;
			m.motionStep.result = CharacterMotionResult::Blocked;
		}
		else if (fraction < 1.f) {
			m.motionStep.result = CharacterMotionResult::Blocked;
		}
		motor.capsule.feet += applied;
		motor.velocity = applied / dt;
		motor.grounded = motor.steppedUp = false;
		motor.jumpBuffer = motor.coyote = motor.stepGrace = 0.f;
		m.jump = false;
		m.turnRate = m.airTime = 0.f;
	}
	for (size_t i = 0; i < c.hands.size(); ++i) {
		auto& hand = c.hands[i];
		if (hand.phase != Phase::Free) {
			hand.pole = shoulder(i) + right * (i ? .5f : -.5f) - up * .5f;
			hand.reachRemaining = settings.ArmReach - (hand.target - shoulder(i)).magnitude();
		}
	}
	return supported;
}

void ClimbingSystem::registerProperties() {
	using Type = DATA::ValueType;
	auto bind = [](const char* name, Type type, auto get) {
		PropertyRegistry::add(
			"ClimbingComponent", name, { type, [get](ComponentBase& c) -> DATA::Value { return get(static_cast<ClimbingComponent&>(c)); } });
	};
	bind("Supported", Type::Bool, [](auto& c) { return c.supported(); });
	bind("LeftTarget", Type::Vector3, [](auto& c) { return c.hands[0].target; });
	bind("RightTarget", Type::Vector3, [](auto& c) { return c.hands[1].target; });
	bind("LeftPole", Type::Vector3, [](auto& c) { return c.hands[0].pole; });
	bind("RightPole", Type::Vector3, [](auto& c) { return c.hands[1].pole; });
	bind("LeftWeight", Type::Float, [](auto& c) { return c.hands[0].weight; });
	bind("RightWeight", Type::Float, [](auto& c) { return c.hands[1].weight; });
}
}
#endif
