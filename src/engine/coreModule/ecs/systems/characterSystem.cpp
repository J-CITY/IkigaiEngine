#include "characterSystem.h"
#include "arenaInteractionSystem.h"
#include "climbingSystem.h"
#include "coreModule/ecs/components/arenaCombatComponent.h"
#include "coreModule/ecs/components/capsuleColliderComponent.h"
#include "coreModule/ecs/components/characterCameraComponent.h"
#include "coreModule/ecs/components/characterMotorComponent.h"
#include "coreModule/ecs/components/climbingComponent.h"
#include "coreModule/ecs/components/traversalComponent.h"
#include "ragdollSystem.h"
#include "traversalSystem.h"

#if USE_PHYSICS_3D
#include "coreModule/ecs/componentReference.inl"
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/meleeComponent.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/skeletalStateGraphComponent.h"
#include "coreModule/ecs/components/thirdPersonController.h"
#include "coreModule/testHooks.h"
#include "resourceModule/serviceManager.h"
#include "windowModule/window/window.h"
#include <limits>
#include <utility>
namespace IKIGAI::ECS {
namespace {
	using namespace PHYSICS::CHARACTER;
	using PHYSICS::Vec3;
	namespace Motion = SKELETON::CHARACTER;
	constexpr float radians = .01745329252f;
	Vec3 rotate(Vec3 v, float heading) {
		return MATH::QuaternionF(Vec3 { 0, heading, 0 }) * v;
	}
	// Exact critically damped response to a stationary target over a render step.
	// The coefficient makes halfLife the time to halve an offset from rest.
	void smoothFollow(float target, float halfLife, float dt, float& value, float& velocity) {
		if (halfLife <= 1.e-5f) {
			value = target;
			velocity = 0;
			return;
		}
		const float omega = 1.678347f / halfLife;
		const float offset = value - target;
		const float impulse = velocity + omega * offset;
		const float decay = std::exp(-omega * dt);
		value = target + (offset + impulse * dt) * decay;
		velocity = (velocity - omega * impulse * dt) * decay;
	}
	Vec3 cameraPivot(CharacterCameraComponent& camera, const PHYSICS::World& world, Vec3 target, float dt, bool reset) {
		const auto& cfg = camera.settings;
		// In first person keep the eye centered on the capsule. Smooth only
		// height changes so that steps and ragdoll recovery don't jerk the view.
		const float horizontalHalfLife = cfg.FirstPerson ? 0.f : cfg.FollowHalfLife;
		const float shoulder = cfg.FirstPerson ? 0.f : cfg.ShoulderOffset;
		if (horizontalHalfLife == 0 && cfg.HeightHalfLife == 0 && shoulder == 0) {
			return target;
		}
		auto& position = camera.followPosition;
		auto& velocity = camera.followVelocity;
		const float resetDistance = cfg.FirstPerson ? cfg.PivotHeight : cfg.Distance;
		if (!camera.following || reset || (target - position).squareMagnitude() > resetDistance * resetDistance) {
			camera.following = true;
			position = target;
			velocity = {};
			camera.arm = cfg.Distance;
		}
		else {
			smoothFollow(target.x, horizontalHalfLife, dt, position.x, velocity.x);
			smoothFollow(target.y, cfg.HeightHalfLife, dt, position.y, velocity.y);
			smoothFollow(target.z, horizontalHalfLife, dt, position.z, velocity.z);
			const Vec3 lag = position - target;
			const float distance = length(lag);
			if (distance > cfg.MaxLag) {
				const Vec3 normal = lag / distance;
				position = target + normal * cfg.MaxLag;
				// Keep the velocity that is catching up to the player. Zeroing it
				// on every saturated frame causes a second hitch on landing.
				velocity -= normal * std::max(0.f, velocity.dot(normal));
			}
		}
		// Move the pivot into the shoulder view only through free space, then
		// the main boom can retract independently without crossing a corner.
		const Vec3 right { -std::cos(camera.yaw * radians), 0, std::sin(camera.yaw * radians) };
		const Vec3 delta = position - target + right * shoulder;
		const float distance = length(delta);
		if (distance < 1.e-5f) {
			return target;
		}
		const auto hit = sweep(world, Capsule { target - Vec3 { 0, .18f, 0 }, .18f, .36f }, delta);
		return target + delta * (hit ? std::max(0.f, hit.fraction - .025f / distance) : 1.f);
	}
	void setWorldPosition(TransformComponent& transform, Vec3 position) {
		if (auto parent = transform.obj->getParent()) {
			position = MATH::Matrix4f::Inverse(parent->tryGetTransform()->getWorldMatrix()) * position;
		}
		transform.setLocalPosition(position);
	}
	void setWorldRotation(TransformComponent& transform, MATH::QuaternionF rotation) {
		if (auto parent = transform.obj->getParent()) {
			rotation = MATH::QuaternionF::Conjugate(parent->tryGetTransform()->getWorldRotation()) * rotation;
		}
		transform.setLocalRotation(rotation);
	}
	void applyRootStep(
		const PHYSICS::World& world, CharacterMotorComponent& m, SKELETON::MotionWarping& warp, Vec3 localDelta, float sampleSeconds, float dt) {
		auto& motor = m.motor;
		auto& capsule = motor.capsule;
		auto& step = m.motionStep;
		step.owner = CharacterMotionOwner::RootMotion;
		const auto proposed = warp.advance(capsule.feet, m.heading, localDelta, sampleSeconds);
		step.requestedDelta = proposed.translation;
		const float previousHeading = m.heading;
		if (clearPath(world, capsule, capsule.feet + proposed.translation, motor.filter)) {
			capsule.feet += proposed.translation;
			m.heading = proposed.headingDegrees;
		}
		else {
			warp.cancel();
			step.result = CharacterMotionResult::Blocked;
		}
		motor.velocity = (capsule.feet - m.previous) / dt;
		m.turnRate = Motion::angleDelta(previousHeading, m.heading) / dt;
		motor.steppedUp = false;
		motor.stepGrace = 0.f;
		motor.jumpBuffer = 0.f;
		motor.grounded = motor.velocity.y <= 0.f && sweep(world, capsule, { 0.f, -.09f, 0.f }, motor.filter, .002f, motor.slopeCos);
		motor.coyote = motor.grounded ? .12f : 0.f;
	}

}

void CharacterSystem::fixedUpdate(SCENE_SYSTEM::Scene& scene, float dt) {
	if (!(dt > 0.f) || !std::isfinite(dt)) {
		return;
	}
	for (auto& object : scene.getObjects()) {
		if (object->getIsActive()) {
			if (auto motor = object->getComponent<CharacterMotorComponent>()) {
				auto& m = *motor;
				auto climbing = object->getComponent<ClimbingComponent>();
				m.motionStep = {};
				m.jumpAccepted = m.landed = false;
				if (RagdollSystem::controlsMotor(scene, *motor)) {
					m.motionStep.owner = CharacterMotionOwner::Ragdoll;
					m.discardRootMotion();
					m.wish = {};
					m.jump = false;
					m.resetRequested = false;
					if (climbing) {
						climbing->onDisable();
					}
					if (auto traversal = object->getComponent<TraversalComponent>()) {
						traversal->cancelled = traversal->traversing;
						traversal->accepted = traversal->completed = traversal->traversing = false;
						traversal->poseOffset = {};
					}
					continue;
				}
				if (m.settings.Capsule.empty()) {
					m.discardRootMotion();
					continue;
				}
				if (!std::isfinite(m.settings.StepHeight) || m.settings.StepHeight < 0 || !std::isfinite(m.settings.SlopeCos)
					|| m.settings.SlopeCos <= 0 || m.settings.SlopeCos > 1 || !std::isfinite(m.settings.JumpSpeed) || m.settings.JumpSpeed < 0
					|| !std::isfinite(m.settings.Gravity) || m.settings.Gravity < 0) {
					throw std::runtime_error("Invalid character motor settings");
				}
				auto collider = Resolve<CapsuleColliderComponent>(scene, m.settings.Capsule);
				if (!collider) {
					throw std::runtime_error("Character motor capsule is missing");
				}
				if (object->getComponent<Physics3DComponent>()) {
					throw std::runtime_error("Character motor and rigid body cannot both drive a transform");
				}
				if (!m.initialized) {
					m.spawn = object->tryGetTransform()->getWorldPosition();
					m.motor.reset(m.spawn);
					m.previous = m.rendered = m.spawn;
					m.initialized = true;
				}
				m.motor.capsule = collider->shape(m.motor.capsule.feet);
				m.motor.stepHeight = m.settings.StepHeight;
				m.motor.slopeCos = m.settings.SlopeCos;
				m.motor.jumpSpeed = m.settings.JumpSpeed;
				m.motor.gravity = m.settings.Gravity;
				m.fixedDt = dt;
				m.remainder = std::max(0.f, m.remainder - dt);
				m.previous = m.motor.capsule.feet;
				auto traversal = object->getComponent<TraversalComponent>();
				if (traversal && traversal->settings.Actions.empty()) {
					traversal = nullptr;
				}
				TraversalComponent empty(*object);
				auto& t = traversal ? *traversal : empty;
				t.accepted = t.completed = t.cancelled = false;
				if (traversal) {
					auto target = Resolve<CharacterMotorComponent>(scene, t.settings.Motor);
					if (!target || target.get() != motor.get()) {
						throw std::runtime_error("Traversal must target its owning motor");
					}
					TraversalSystem::prepare(t);
				}
				if (TESTHOOK::characterBeforeMove && TESTHOOK::characterBeforeMove(scene, m, t, dt)) {
					m.discardRootMotion();
					continue;
				}
				auto& world = scene.physics3d();
				if (m.resetRequested || m.motor.capsule.feet.y < -10) {
					if (climbing) {
						climbing->onDisable();
					}
#if USE_AI
					ArenaInteractionSystem::reset(scene, m);
#endif
					m.resetRequested = false;
					m.discardRootMotion();
					m.motionStep.result = CharacterMotionResult::Reset;
					m.motor.reset(m.spawn);
					m.jump = false;
					m.turnRate = m.airTime = 0.f;
					t.cancelled = t.traversing;
					t.traversing = false;
					t.poseOffset = {};
					m.previous = m.rendered = m.spawn;
					setWorldPosition(*m.obj->tryGetTransform(), m.spawn);
					continue;
				}
				if (traversal && m.jump && !t.traversing && TraversalSystem::tryStart(world, m, t, unit(m.wish, { 0, 0, 0 }))) {
					m.jump = false;
				}
				if (TESTHOOK::characterAfterAttempt) {
					TESTHOOK::characterAfterAttempt(scene, m, t);
				}
#if USE_AI
				if (ArenaInteractionSystem::drive(scene, m, dt)) {
					m.discardRootMotion();
					m.jump = false;
					m.turnRate = 0.f;
					m.airTime = 0.f;
					m.motionStep.owner = CharacterMotionOwner::Traversal;
				}
				else
#endif
					if (t.traversing) {
					if (climbing) {
						climbing->onDisable();
					}
					m.discardRootMotion();
					m.motionStep.owner = CharacterMotionOwner::Traversal;
					TraversalSystem::update(scene, m, t, dt);
					m.motionStep.clockSeconds = t.progress * t.actionDuration;
					if (t.cancelled) {
						m.motionStep.result = CharacterMotionResult::Blocked;
					}
				}
				else if (climbing && ClimbingSystem::update(world, m, *climbing, dt)) {
					t.poseOffset = {};
				}
				else {
					const bool wasGrounded = m.motor.grounded;
					const float impact = m.motor.velocity.y;
					auto command = std::exchange(m.mPendingRoot, {});
					auto* source = command.source();
					if (source && source->motionWarp.generation() == command.generation && source->obj->getIsActive() && !source->paused
						&& source->settings.ApplyRootMotion
						&& source->settings.RootMotionMotor.ObjectId == static_cast<int>(object->getID().getUniqueId())) {
						m.motionStep.clockSeconds = command.clockSeconds;
						applyRootStep(world, m, source->motionWarp, command.localDelta, command.sampleSeconds, dt);
					}
					else {
						if (source) {
							m.motionStep.result = CharacterMotionResult::Interrupted;
						}
						// Keep recoil separate from input and pass it through the usual capsule sweep.
						const auto melee = object->getComponent<MeleeComponent>();
						const auto wish = melee ? m.wish + melee->recoilVelocity : m.wish;
						m.motor.move(world, wish, m.jump, dt);
						m.jumpAccepted = wasGrounded && !m.motor.grounded && m.motor.velocity.y > 0;
					}
					m.jump = false;
					m.airTime = m.motor.grounded ? m.airTime : m.airTime + dt;
					m.landed = !wasGrounded && m.motor.grounded;
					m.landingAirTime = m.airTime;
					m.impactSpeed = -impact;
					if (!wasGrounded && m.motor.grounded) {
						m.airTime = 0;
					}
					if (m.motor.steppedUp) {
						m.stepAge = 0;
					}
					else {
						m.stepAge = std::min(100.f, m.stepAge + dt);
					}
					t.poseOffset = {};
				}
				if (m.motionStep.owner == CharacterMotionOwner::Motor) {
					RagdollSystem::balanceMotor(scene, m, dt);
					float change = headingChange(m.heading, m.desiredHeading, m.motor.velocity, dt);
					if (object->getComponent<MeleeComponent>()) {
						change = std::remainder(m.desiredHeading - m.heading, 360.f) * (1.f - std::exp(-18.f * dt));
					}
#if USE_AI
					// Guards and the player in the arena can face a target at rest.
					auto arena = object->getComponent<ArenaCombatComponent>();
					if (arena && (arena->guard() || arena->inside) && arena->stun <= 0) {
						change = std::remainder(m.desiredHeading - m.heading, 360.f) * (1.f - std::exp(-14.f * dt));
					}
					if (arena && arena->worldEnabled) {
						change = arena->orient(m.heading, change, dt);
					}
#endif
					m.heading += change;
					m.turnRate += (change / std::max(.001f, dt) - m.turnRate) * (1 - std::exp(-10 * dt));
				}
				else if (m.motionStep.owner != CharacterMotionOwner::RootMotion) {
					m.turnRate *= std::exp(-10 * dt);
				}
				m.motionStep.appliedDelta = m.motor.capsule.feet - m.previous;
				setWorldPosition(*m.obj->tryGetTransform(), m.motor.capsule.feet);
			}
		}
	}
}
void CharacterSystem::update(SCENE_SYSTEM::Scene& scene, float dt) {
	for (auto& o : scene.getObjects()) {
		if (o->getIsActive()) {
			if (auto c = o->getComponent<ThirdPersonController>()) {
				c->readInput(scene);
			}
		}
	}
	for (auto& o : scene.getObjects()) {
		if (o->getIsActive()) {
			if (auto m = o->getComponent<CharacterMotorComponent>()) {
				if (RagdollSystem::controlsMotor(scene, *m)) {
					continue;
				}
				if (!m->initialized) {
					continue;
				}
				m->remainder += dt;
				const float alpha = std::clamp(m->remainder / m->fixedDt, 0.f, 1.f);
				m->rendered = m->previous * (1 - alpha) + m->motor.capsule.feet * alpha;
				if (!m->settings.Visual.empty()) {
					auto visual = Resolve<TransformComponent>(scene, m->settings.Visual);
					if (!visual) {
						throw std::runtime_error("Missing character visual transform");
					}
					setWorldPosition(*visual, m->rendered);
					setWorldRotation(*visual, MATH::QuaternionF(Vec3 { 0, m->heading, 0 }));
				}
			}
		}
	}
	for (auto& o : scene.getObjects()) {
		if (o->getIsActive()) {
			if (auto c = o->getComponent<CharacterCameraComponent>()) {
				if (c->settings.Target.empty() && c->settings.Camera.empty()) {
					continue;
				}
				auto motor = Resolve<CharacterMotorComponent>(scene, c->settings.Target);
				auto camera = Resolve<CameraComponent>(scene, c->settings.Camera);
				if (!motor || !camera) {
					throw std::runtime_error("Camera target reference is missing");
				}
				auto t = motor->obj->getComponent<TraversalComponent>();
				float pivotHeight = c->settings.PivotHeight;
#if USE_AI
				if (auto actor = motor->obj->getComponent<ArenaCombatComponent>(); actor && actor->activity.phase == ArenaPhase::Slide) {
					pivotHeight = std::min(pivotHeight, .63f);
				}
#endif
				const Vec3 target = (t && t->traversing			 ? t->visualFeet
											: motor->initialized ? motor->rendered
																 : motor->obj->tryGetTransform()->getWorldPosition())
					+ Vec3 { 0, pivotHeight, 0 };
				Vec3 position
					= cameraPivot(*c, scene.physics3d(), target, std::max(0.f, dt), motor->motionStep.result == CharacterMotionResult::Reset);
				if (!c->settings.FirstPerson) {
					const float desired = c->settings.Distance;
					if (!std::isfinite(desired) || desired < .5f) {
						throw std::runtime_error("Invalid camera distance");
					}
					const Vec3 forward { std::sin(c->yaw * radians) * std::cos(c->pitch * radians), -std::sin(c->pitch * radians),
						std::cos(c->yaw * radians) * std::cos(c->pitch * radians) };
					const auto hit = sweep(scene.physics3d(), Capsule { position - Vec3 { 0, .18f, 0 }, .18f, .36f }, forward * (-desired));
					const float safe = hit ? std::max(0.f, desired * hit.fraction - .06f) : desired;
					c->arm = safe < c->arm ? safe : c->arm + (safe - c->arm) * (1 - std::exp(-8 * dt));
					position -= forward * c->arm;
				}
				// Keep aiming and the horizon stable. Only the presented camera receives the pulse.
				float kick = 0.f;
				if (const auto melee = motor->obj->getComponent<MeleeComponent>(); melee && c->settings.FirstPerson && melee->hitFlash > 0.f) {
					const float phase = 1.f - std::clamp(melee->hitFlash / .16f, 0.f, 1.f);
					kick = 1.1f * melee->tuning.Feedback * melee->impactPower * std::sin(phase * 3.14159265f) * (1.f - phase);
				}
				setWorldPosition(*camera->obj->tryGetTransform(), position);
				setWorldRotation(*camera->obj->tryGetTransform(), MATH::QuaternionF(Vec3 { c->pitch - kick, c->yaw, 0 }));
			}
		}
	}
}
void CharacterSystem::registerProperties() {
	ClimbingSystem::registerProperties();
	using T = DATA::ValueType;
	auto motor = [](const char* name, T type, auto get) {
		PropertyRegistry::add("CharacterMotorComponent", name,
			{ type, [get](ComponentBase& c) -> DATA::Value { return get(static_cast<CharacterMotorComponent&>(c)); } });
	};
	motor("Velocity", T::Vector3, [](auto& c) { return c.motor.velocity; });
	motor("MotionOwner", T::Int, [](auto& c) { return static_cast<int>(c.motionStep.owner); });
	motor("MotionResult", T::Int, [](auto& c) { return static_cast<int>(c.motionStep.result); });
	motor("MotionDelta", T::Vector3, [](auto& c) { return c.motionStep.appliedDelta; });
	motor("MotionClock", T::Float, [](auto& c) { return c.motionStep.clockSeconds; });
	motor("Grounded", T::Bool, [](auto& c) { return c.motor.grounded; });
	motor("DesiredVelocity", T::Vector3, [](auto& c) { return c.wish; });
	motor("VerticalSpeed", T::Float, [](auto& c) { return c.motor.velocity.y; });
	motor("TurnRate", T::Float, [](auto& c) { return c.turnRate; });
	motor("AirTime", T::Float, [](auto& c) { return c.airTime; });
	motor("TimeSinceStep", T::Float, [](auto& c) { return c.stepAge; });
	motor("LandingAirTime", T::Float, [](auto& c) { return c.landingAirTime; });
	motor("ImpactSpeed", T::Float, [](auto& c) { return c.impactSpeed; });
	motor("SprintRequested", T::Bool, [](auto& c) { return c.sprint; });
	motor("JumpAccepted", T::Bool, [](auto& c) { return c.jumpAccepted; });
	motor("Landed", T::Bool, [](auto& c) { return c.landed; });
	motor("LocalVelocityX", T::Float,
		[](auto& c) { return c.motor.velocity.dot(Vec3 { -std::cos(c.heading * radians), 0, std::sin(c.heading * radians) }); });
	motor("LocalVelocityZ", T::Float,
		[](auto& c) { return c.motor.velocity.dot(Vec3 { std::sin(c.heading * radians), 0, std::cos(c.heading * radians) }); });
	auto traversal = [](const char* name, T type, auto get) {
		PropertyRegistry::add(
			"TraversalComponent", name, { type, [get](ComponentBase& c) -> DATA::Value { return get(static_cast<TraversalComponent&>(c)); } });
	};
	traversal("Traversing", T::Bool, [](auto& c) { return c.traversing; });
	traversal("TraversalVault", T::Bool, [](auto& c) { return c.vault; });
	traversal("TraversalProgress", T::Float, [](auto& c) { return c.progress; });
	traversal("ObstacleHeight", T::Float, [](auto& c) { return c.obstacleHeight; });
	traversal("TraversalAccepted", T::Bool, [](auto& c) { return c.accepted; });
	traversal("TraversalCompleted", T::Bool, [](auto& c) { return c.completed; });
	traversal("TraversalCancelled", T::Bool, [](auto& c) { return c.cancelled; });
	traversal("ActionId", T::Int, [](auto& c) { return c.actionId; });
	traversal("PoseOffset", T::Vector3, [](auto& c) { return c.poseOffset; });
}
}
#endif
