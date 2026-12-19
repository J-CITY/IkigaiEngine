#include "meleeSystem.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/componentReference.inl"
#include "coreModule/ecs/components/characterMotorComponent.h"
#include "coreModule/ecs/components/meleeComponent.h"
#include "coreModule/ecs/components/particleSystemComponent.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/ragdollComponent.h"
#include "coreModule/ecs/components/variableContextComponent.h"
#include <cmath>

namespace IKIGAI::ECS {
namespace {
	using Vec = MATH::Vector3f;
	using Quat = MATH::QuaternionF;
	using Motor = CharacterMotorComponent;
	using Melee = MeleeComponent;
	using World = PHYSICS::World;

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
			target->heading = target->desiredHeading = 0;
		}
		game.player = resolveRagdoll(scene, motor);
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
				target.cooldown = sawing ? weapon.ContactInterval : std::max(.35f, weapon.SwingSeconds * .8f);
				if (target.health <= 0) {
					target.burst->obj->tryGetTransform()->setLocalPosition(target.ragdoll->pelvisPosition());
					target.burst->restart(world.tick() + id);
					target.respawn = game.settings.RespawnSeconds;
					target.motor->obj->setActive(false);
				}
				else if (!sawing || target.health <= game.settings.Health * .5f) {
					Vec normal = hit.bodyA == id ? hit.normal : -hit.normal;
					knockDown(target, held ? forward : normal, std::clamp(weapon.Damage * 3.2f, 85.f, 220.f));
				}
				return;
			}
		}
	}
	int nearest(const Melee& game, Vec feet, Vec forward) {
		float best = 1.8f * 1.8f;
		int index = -1;
		for (size_t i = 0; i < game.bodies.size(); ++i) {
			auto* body = game.bodies[i] ? game.bodies[i]->body() : nullptr;
			if (!body) {
				continue;
			}
			Vec delta = body->getPointInWorldSpace(game.settings.Weapons[i].Grip) - feet;
			float depth = delta.dot(forward);
			if (depth < -.22f) {
				continue;
			}
			float score = delta.squareMagnitude() - .3f * depth;
			if (score < best) {
				best = score;
				index = static_cast<int>(i);
			}
		}
		return index;
	}
	void driveGrip(Melee& game, Motor& motor, VariableContextComponent& context, World& world, Quat facing, float dt) {
		auto& input = game.input;
		auto& item = game.bodies[game.held];
		auto* body = item ? item->body() : nullptr;
		const auto& weapon = game.settings.Weapons[game.held];
		if (!body || input.toss) {
			if (body) {
				world.setVelocity(body->id, motor.motor.velocity + facing * Vec { 0, 2.2f, 10.f }, facing * Vec { 7, 0, 0 });
			}
			game.held = -1;
			return;
		}
		game.gripTime += dt;
		if (input.strike && game.swing <= 0 && weapon.ContactInterval == 0) {
			game.swing = weapon.SwingSeconds;
		}
		float angle = 0;
		if (game.swing > 0) {
			float t = 1 - game.swing / weapon.SwingSeconds;
			// Wind up on the right, cross the centre line, return to guard.
			angle = t < .27f ? -65.f * t / .27f : t < .65f ? -65.f + 120.f * (t - .27f) / .38f : 55.f * (1 - t) / .35f;
			game.swing = std::max(0.f, game.swing - dt);
		}
		const bool running = input.running && weapon.ContactInterval > 0;
		float pitch = std::clamp(input.pitch - 15.f, -40.f, 55.f);
		const Quat aim = facing * Quat(Vec { 0, angle, 0 }) * Quat(Vec { pitch - (running ? 0.f : 8.f), 0, 0 });
		const Vec shoulder = motor.motor.capsule.feet + facing * Vec { -.19f, 1.36f, 0 };
		const Vec hand = shoulder + Vec { 0, -.19f, 0 } + aim * Vec { 0, 0, running ? .57f : .46f };
		Vec grip = body->getPointInWorldSpace(weapon.Grip);
		if (game.gripTime > .5f && (grip - shoulder).magnitude() > 1.12f) {
			game.held = -1;
			return;
		}
		// Track the handle, not the centre of mass. Bound the change of velocity
		// so contact impulses survive a tick and heavy weapons take longer to turn.
		Quat error = Quat::Normalize(aim * Quat::Conjugate(body->getOrientation()));
		if (error.w < 0) {
			error = error * -1.f;
		}
		const Vec axis { error.x, error.y, error.z };
		const float sine = axis.magnitude();
		const Vec spin = axis * (42.f * std::atan2(sine, error.w) / std::max(.00001f, sine));
		const float mass = std::max(1.f, body->getMass());
		const Vec angular = body->getRotation() + limited(limited(spin, 16.f) - body->getRotation(), dt * 380.f / mass);
		const Vec desired = motor.motor.velocity + (hand - grip) * 24.f - angular.cross(grip - body->getPosition());
		const Vec velocity = body->getVelocity() + limited(limited(desired, 13.f) - body->getVelocity(), dt * 330.f / mass);
		world.setVelocity(body->id, velocity, angular);
		context.write(game.handSlot, grip);
		context.write(game.weightSlot, std::min(1.f, game.gripTime * 7.f));
	}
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
	const Quat facing(Vec { 0, motor->heading, 0 });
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
		game.held = game.held < 0 ? nearest(game, motor->motor.capsule.feet, forward) : -1;
		game.gripTime = 0;
		game.swing = 0;
	}
	if (game.held >= 0) {
		driveGrip(game, *motor, *context, world, facing, dt);
	}
	input.strike = input.shove = input.pick = input.toss = false;
}
}
#endif
