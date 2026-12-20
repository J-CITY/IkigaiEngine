#include "meleeSystem.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/componentReference.inl"
#include "coreModule/ecs/components/characterMotorComponent.h"
#include "coreModule/ecs/components/meleeComponent.h"
#include "coreModule/ecs/components/particleSystemComponent.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/ragdollComponent.h"
#include "coreModule/ecs/components/skeletalComponent.h"
#include "coreModule/ecs/components/skeletalStateGraphComponent.h"
#include "coreModule/ecs/components/variableContextComponent.h"
#include <cmath>
#include <limits>

namespace IKIGAI::ECS {
namespace {
	using Vec = MATH::Vector3f;
	using Quat = MATH::QuaternionF;
	using Motor = CharacterMotorComponent;
	using Melee = MeleeComponent;
	using World = PHYSICS::World;
	constexpr float eyeHeight = 1.55f;

	UTILS::WeakPtr<RagdollComponent> resolveRagdoll(SCENE_SYSTEM::Scene& scene, Motor& motor) {
		auto visual = Resolve<TransformComponent>(scene, motor.settings.Visual);
		auto rag = visual ? visual->obj->getComponent<RagdollComponent>() : nullptr;
		if (!rag || rag->settings.Active.FrequencyHz <= 0 || rag->settings.ActiveSecondsAfterImpulse != 0) {
			throw std::invalid_argument("Melee requires continuous active ragdoll bodies");
		}
		return rag;
	}
	void bindScene(Melee& game, Motor& motor, VariableContextComponent& context) {
		auto& scene = *game.obj->getScene();
		game.handSlot = context.slot("GripPosition");
		game.weightSlot = context.slot("GripWeight");
		if (context.type(game.handSlot) != DATA::ValueType::Vector3 || context.type(game.weightSlot) != DATA::ValueType::Float) {
			throw std::invalid_argument("Invalid melee hand bindings");
		}
		game.bodies.clear();
		game.targets.clear();
		for (const auto& weapon : game.settings.Weapons) {
			auto body = Resolve<Physics3DComponent>(scene, weapon.Body);
			if (!body || body->settings.BodyMode != 1 || body->settings.IsTrigger) {
				throw std::invalid_argument("Melee weapon requires a dynamic solid body");
			}
			game.bodies.push_back(body);
		}
		for (const auto& entry : game.settings.Targets) {
			auto target = Resolve<Motor>(scene, entry.Motor);
			auto burst = Resolve<ParticleSystem3DComponent>(scene, entry.Burst);
			if (!target || target.get() == &motor || !burst || burst->obj->getParent()) {
				throw std::invalid_argument("Melee target requires another motor and a world-space burst object");
			}
			game.targets.push_back({ target, resolveRagdoll(scene, *target), burst, game.settings.Health });
			if (!entry.HitEffect.empty()) {
				auto effect = Resolve<ParticleSystem3DComponent>(scene, entry.HitEffect);
				if (!effect || effect->obj->getParent()) {
					throw std::invalid_argument("Melee hit effect requires a world-space particle system");
				}
				game.targets.back().hitEffect = effect;
			}
			target->heading = target->desiredHeading = 0;
		}
		game.player = resolveRagdoll(scene, motor);
		game.armChain.clear();
		if (game.settings.MaxArmStretch > 1.f) {
			const auto skeleton = game.player->obj->getComponent<SkeletalComponent>();
			const auto graph = game.player->obj->getComponent<SkeletalStateGraphComponent>();
			if (skeleton && skeleton->getSkeleton() && graph) {
				const auto& rig = *skeleton->getSkeleton();
				for (const auto& modifier : graph->settings.PoseModifiers) {
					if (modifier.Target == "GripPosition" && modifier.Mode == PoseModifierMode::TwoBone) {
						game.armChain = SKELETON::IK::resolveChain(rig, rig.findJointIndex(modifier.Start), rig.findJointIndex(modifier.Tip));
						break;
					}
				}
			}
			if (game.armChain.size() != 3) {
				throw std::invalid_argument("Arm stretch requires a two-bone GripPosition modifier");
			}
		}
	}
	Vec limited(Vec v, float maximum) {
		float speed = v.magnitude();
		return speed > maximum ? v * (maximum / speed) : v;
	}
	void knockDown(Melee::Dummy& target, Vec direction, float impulse) {
		auto& rag = *target.ragdoll;
		rag.push((direction + Vec { 0, .23f, 0 }) * impulse);
		rag.activate();
		target.downTime = 0;
	}
	void updateRecovery(RagdollComponent& rag, Motor& motor, float& downTime, float delay, float dt) {
		if (rag.state() != RagdollState::Simulated) {
			downTime = 0;
			return;
		}
		// A get-up clip still owns the motor. Only time out the search for a safe landing.
		if (rag.recovering()) {
			downTime = 0;
		}
		else {
			downTime += dt;
		}
		if (motor.resetRequested || downTime >= 5.f) {
			// Release in BeforePhysics so CharacterSystem can consume the reset this tick.
			rag.reset();
			motor.resetRequested = true;
			downTime = 0;
		}
		else if (downTime >= delay) {
			rag.tryGetUp();
		}
	}
	void updateTarget(Melee::Dummy& target, Melee& game, float dt) {
		auto& motor = *target.motor;
		if (target.respawn > 0) {
			target.respawn -= dt;
			if (target.respawn <= 0) {
				target.health = game.settings.Health;
				target.cooldown = 0;
				target.downTime = 0;
				motor.obj->tryGetTransform()->setLocalPosition(motor.spawn);
				motor.heading = motor.desiredHeading = 0;
				motor.resetRequested = true;
				motor.obj->setActive(true);
			}
			return;
		}
		target.cooldown = std::max(0.f, target.cooldown - dt);
		updateRecovery(*target.ragdoll, motor, target.downTime, 1.6f, dt);
	}
	void damage(Melee& game, Melee::Dummy& target, World& world, Vec forward) {
		// The solver can report several limbs in one step. Charge the target once.
		for (size_t i = 0; i < game.bodies.size(); ++i) {
			if (!game.bodies[i]) {
				continue;
			}
			const auto id = game.bodies[i]->simulationId();
			const auto& weapon = game.settings.Weapons[i];
			const bool held = game.held == static_cast<int>(i);
			const bool sawing = held && weapon.ContactInterval > 0 && game.input.running;
			if (held && game.gripTime < .2f) {
				continue;
			}
			for (const auto& hit : world.impacts()) {
				if (hit.bodyA != id && hit.bodyB != id) {
					continue;
				}
				if (!target.ragdoll->ownsBody(hit.bodyA == id ? hit.bodyB : hit.bodyA)) {
					continue;
				}
				if (!sawing && hit.closingSpeed < (held && game.swing > 0 ? .65f : 2.4f)) {
					continue;
				}
				target.health -= weapon.Damage;
				if (target.hitEffect && target.health > 0) {
					target.hitEffect->obj->tryGetTransform()->setLocalPosition(hit.point);
					target.hitEffect->restart(world.tick() + id);
				}
				target.cooldown = sawing ? weapon.ContactInterval : std::max(.35f, weapon.SwingSeconds * .8f);
				if (target.health <= 0) {
					target.burst->obj->tryGetTransform()->setLocalPosition(target.ragdoll->pelvisPosition());
					target.burst->restart(world.tick() + id);
					target.respawn = game.settings.RespawnSeconds;
					target.motor->obj->setActive(false);
				}
				else if (!sawing || target.health <= game.settings.Health * .5f) {
					const Vec normal = hit.bodyA == id ? hit.normal : -hit.normal;
					const Vec direction = held ? Vec::Normalize(forward + Vec { normal.x, 0, normal.z } * .7f) : normal;
					const float momentum = weapon.Damage * 2.4f + 6.f * hit.closingSpeed;
					knockDown(target, direction, std::clamp(momentum, 85.f, 245.f));
				}
				return;
			}
		}
	}
	int nearest(const Melee& game, Vec feet, Vec forward, Vec gaze) {
		float best = std::numeric_limits<float>::max();
		int index = -1;
		const Vec eye = feet + Vec { 0, eyeHeight, 0 };
		for (size_t i = 0; i < game.bodies.size(); ++i) {
			auto* body = game.bodies[i] ? game.bodies[i]->body() : nullptr;
			if (!body) {
				continue;
			}
			Vec delta = body->getPointInWorldSpace(game.settings.Weapons[i].Grip) - feet;
			if (delta.dot(forward) < -.22f || delta.squareMagnitude() > 1.95f * 1.95f) {
				continue;
			}
			// Reach is measured to the grip, but the player can aim at the entire item.
			const float alignment = gaze.dot(Vec::Normalize(body->getPosition() - eye));
			const float score = delta.squareMagnitude() + 10.f * (1.f - alignment);
			if (score < best) {
				best = score;
				index = static_cast<int>(i);
			}
		}
		return index;
	}
	// Backward Euler spring, in velocity units. Keeping damping below critical
	// allows the weapon to overshoot and swing back after a quick turn.
	Vec springDelta(Vec error, Vec relativeVelocity, float frequency, float damping, float dt) {
		const float stiffness = frequency * frequency;
		const float drag = 2.f * damping * frequency + dt * stiffness;
		return (error * stiffness - relativeVelocity * drag) * (dt / (1.f + dt * drag));
	}
	void pullWeapon(World& world, PHYSICS::Body& body, Vec handle, Vec hand, Vec velocity, Quat aim, float softness, float dt) {
		Quat error = Quat::Normalize(aim * Quat::Conjugate(body.getOrientation()));
		if (error.w < 0) {
			error = error * -1.f;
		}
		const Vec axis { error.x, error.y, error.z };
		const float sine = axis.magnitude();
		const Vec turn = axis * (2.f * std::atan2(sine, error.w) / std::max(.00001f, sine));
		const float response = 1.f / std::sqrt(std::max(1.f, body.getMass()));
		const Vec spin = body.getRotation();
		const Vec deltaSpin = limited(springDelta(turn, spin, 22.f * response, .3f, dt), dt * 320.f * response);

		// The wrist is firmer than the angular grip. Compensate for the movement
		// of the offset handle as the blade rotates around its centre of mass.
		const Vec offset = body.getOrientation() * handle;
		const Vec grip = body.getPosition() + offset;
		const Vec tangential = spin.cross(offset);
		const Vec drift = body.getVelocity() + tangential - velocity;
		// Ease into the softer spring after pickup. A loose spring during pickup
		// would catapult the handle past the player from floor level.
		const float frequency = 44.f + softness * (18.f + 7.f * response - 44.f);
		const Vec correction = springDelta(hand - grip, drift, frequency, .72f - .38f * softness, dt);
		Quat next = body.getOrientation();
		next.addScaledVector(spin + deltaSpin, dt);
		const Vec rotatedVelocity = (Quat::Normalize(next) * handle - offset) * (1.f / dt);
		const Vec delta = correction + tangential - rotatedVelocity;
		const Vec desired = limited(body.getVelocity() + delta - velocity, 13.f) + velocity;
		const Vec impulse = limited(desired - body.getVelocity(), dt * 235.f * response) * body.getMass();
		world.applyImpulse(body.id, impulse, body.getPosition());
		body.addRotation(deltaSpin);
	}
	float ease(float phase) {
		const float t = std::clamp(phase, 0.f, 1.f);
		return t * t * (3.f - 2.f * t);
	}
	void driveGrip(Melee& game, Motor& motor, VariableContextComponent& context, World& world, Quat facing, Quat view, float dt) {
		auto& input = game.input;
		auto& item = game.bodies[game.held];
		auto* body = item ? item->body() : nullptr;
		const auto& weapon = game.settings.Weapons[game.held];
		const Vec velocity = motor.motor.velocity;
		if (!body || input.toss) {
			if (body) {
				const Vec followThrough = limited(body->getVelocity() - velocity, 8.f) * .45f;
				const Vec launch = velocity + followThrough + view * Vec { 0, 1.35f, 10.f };
				const Vec spin = body->getRotation() * .6f + view * Vec { 7, 0, 0 };
				world.setVelocity(body->id, launch, spin);
			}
			game.held = -1;
			return;
		}
		game.gripTime += dt;
		const Vec shoulder = motor.motor.capsule.feet + facing * Vec { -.19f, 1.36f, 0 };
		const Vec grip = body->getPointInWorldSpace(weapon.Grip);
		if (game.gripTime > .55f && (grip - shoulder).magnitude() > 1.2f) {
			game.held = -1;
			return;
		}

		// Drive only the intended pose. Contacts and existing momentum determine
		// the actual path of the edge, including when swinging with the mouse.
		const float sway = std::sin(game.gripTime * 2.7f);
		Vec palm { -.235f, -.235f + .009f * sway, .46f };
		const Vec look = view * Vec { 0, 0, 1 };
		const float turnSpeed = (look - game.previousLook).magnitude() / dt;
		game.previousLook = look;
		const float softness = std::min(1.f, game.settings.MaxArmStretch - 1.f) * ease((game.gripTime - .14f) / .14f);
		// A fast mouse flick may arrive in a single tick. Let the extra
		// reach decay over the return instead of cutting it off next tick.
		const float flick = game.gripTime > dt ? .39f * ease((turnSpeed - .7f) / 4.2f) : 0.f;
		game.sweepReach = std::max(flick, game.sweepReach * std::exp(-7.f * dt));
		float extension = game.sweepReach;
		float pitch = -37.f + 2.f * sway;
		float yaw = -8.f;
		if (weapon.ContactInterval > 0) {
			if (input.running) {
				palm = { -.13f, -.19f + .027f * std::sin(55.f * game.gripTime), .57f };
				pitch = -8.f;
				yaw = 5.f;
			}
		}
		else {
			if (input.strike && game.swing <= 0) {
				game.swing = weapon.SwingSeconds;
			}
			if (game.swing > 0) {
				const float phase = 1.f - game.swing / weapon.SwingSeconds;
				const float cut = ease((phase - .22f) / .35f);
				const float windUp = ease(phase / .22f) - cut;
				const float follow = cut - ease((phase - .57f) / .43f);
				palm += Vec { -.15f, .08f, -.09f } * windUp + Vec { .36f, -.03f, .05f } * follow;
				// Cast the hand out as the blade crosses the view and let the
				// spring reel it back in. A mouse sweep can produce the same cast.
				const float cast = ease((phase - .18f) / .26f) - ease((phase - .48f) / .34f);
				extension = std::max(extension, .39f * cast);
				palm.x += softness * (.11f * follow - .075f * windUp);
				yaw += -46.f * windUp + 68.f * follow;
				pitch += 13.f * windUp + 47.f * follow;
				game.swing = std::max(0.f, game.swing - dt);
			}
		}
		palm.z += extension * softness;
		const Vec eye = motor.motor.capsule.feet + Vec { 0, eyeHeight, 0 };
		const Vec hand = shoulder + limited(eye + view * palm - shoulder, .63f + .31f * softness);
		const Quat aim = view * Quat(Vec { pitch, yaw, 0 });
		pullWeapon(world, *body, weapon.Grip, hand, velocity, aim, softness, dt);
		context.write(game.handSlot, grip);
		context.write(game.weightSlot, std::min(1.f, game.gripTime * 7.f));
	}
}
void MeleeSystem::poseGrip(Melee& game) {
	// Ragdoll interpolation reconstructs this presentation pose each frame.
	// Stretch only here, keeping the simulation's joint anchors at rest length.
	if (!game.player || game.player->state() != RagdollState::Active || game.gripTime <= 0) {
		return;
	}
	const auto item = game.bodies[game.held];
	const auto weaponTransform = item ? item->obj->tryGetTransform() : nullptr;
	const auto visual = game.player->obj->getComponent<SkeletalComponent>();
	const auto transform = game.player->obj->tryGetTransform();
	auto* playable = visual ? visual->sourcePlayable(nullptr) : nullptr;
	auto* pose = playable ? playable->getPose() : nullptr;
	if (!weaponTransform || !transform || !pose || !visual->getSkeleton()) {
		return;
	}
	const auto& rig = *visual->getSkeleton();
	const auto& chain = game.armChain;
	if (pose->numKeyframes != rig.joints().size() || static_cast<size_t>(chain.back()) >= rig.joints().size()) {
		return;
	}
	SKELETON::AnimLocalTransform locals(&rig);
	SKELETON::AnimGlobalTransform globals(&rig);
	auto* local = locals.generateTransforms(pose);
	auto* global = globals.generateTransforms(local);
	const auto point = [&](int i) { return global->transforms[chain[i]] * Vec {}; };
	const Vec shoulder = point(0);
	const float length = (point(1) - shoulder).magnitude() + (point(2) - point(1)).magnitude();
	if (length < .0001f) {
		return;
	}
	SKELETON::IK::Goal goal;
	// Physics3D.Present has interpolated the weapon for this render frame.
	// The last fixed position can be several centimetres ahead of the handle.
	const Vec grip = weaponTransform->getRenderMatrix() * game.settings.Weapons[game.held].Grip;
	goal.target = MATH::Matrix4f::Inverse(transform->getRenderMatrix()) * grip;
	goal.pole = shoulder + Vec { -.55f, -1.f, -.25f } * length;
	goal.weight = ease((game.gripTime - .04f) / .15f);
	goal.preserveTipRotation = true;
	// Begin yielding just before full extension, keeping a slight elbow bend.
	const float ratio = (goal.target - shoulder).magnitude() / length;
	const float stretch = std::clamp(ratio / .96f, 1.f, game.settings.MaxArmStretch);
	if (stretch > 1.f) {
		const float scale = 1.f + (stretch - 1.f) * goal.weight;
		pose->keyframes[chain[1]].translation *= scale;
		pose->keyframes[chain[2]].translation *= scale;
		local = locals.generateTransforms(pose);
		global = globals.generateTransforms(local);
	}
	SKELETON::IK::solve(rig, chain, goal, *local, *global, pose);
}
void MeleeSystem::step(Melee& game, float dt) {
	auto motor = game.obj->getComponent<Motor>();
	auto context = game.obj->getComponent<VariableContextComponent>();
	if (!motor || !context) {
		throw std::invalid_argument("Melee requires a motor and variable context");
	}
	if (!motor->initialized || !context->runtime()) {
		return;
	}
	if (!game.player) {
		bindScene(game, *motor, *context);
	}
	updateRecovery(*game.player, *motor, game.playerDownTime, 1.f, dt);
	auto& world = game.obj->getScene()->physics3d();
	const Quat facing(Vec { 0, motor->desiredHeading, 0 });
	const Quat view = facing * Quat(Vec { game.input.pitch, 0, 0 });
	const Vec forward = facing * Vec { 0, 0, 1 };
	auto& input = game.input;
	const bool standing = game.player->state() != RagdollState::Simulated && !motor->resetRequested;
	const bool shove = standing && (input.shove || (input.strike && game.held < 0)) && game.shoveCooldown <= 0;
	game.shoveCooldown = shove ? .6f : std::max(0.f, game.shoveCooldown - dt);
	for (auto& target : game.targets) {
		if (!target.motor || !target.ragdoll || !target.burst) {
			continue;
		}
		updateTarget(target, game, dt);
		if (target.respawn > 0 || !target.motor->obj->getIsActive()) {
			continue;
		}
		if (world.tick() != game.lastTick && target.cooldown <= 0) {
			damage(game, target, world, forward);
		}
		if (!standing || target.respawn > 0 || target.ragdoll->state() != RagdollState::Active) {
			continue;
		}
		const Vec delta = target.motor->motor.capsule.feet - motor->motor.capsule.feet;
		const float distance = delta.magnitude();
		if (delta.dot(forward) > .52f * distance && ((shove && distance < 1.55f) || (distance < .85f && motor->motor.velocity.dot(forward) > 4.5f))) {
			knockDown(target, forward, 210.f);
		}
	}
	game.lastTick = world.tick();
	context->write(game.weightSlot, 0.f);
	if (!standing) {
		game.held = -1;
	}
	else if (input.pick) {
		game.held = game.held < 0 ? nearest(game, motor->motor.capsule.feet, forward, view * Vec { 0, 0, 1 }) : -1;
		game.gripTime = 0;
		game.sweepReach = 0;
		game.swing = 0;
	}
	if (game.held >= 0) {
		driveGrip(game, *motor, *context, world, facing, view, dt);
	}
	input.strike = input.shove = input.pick = input.toss = false;
}
}
#endif
