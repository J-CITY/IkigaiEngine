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
#include "meleeHand.h"
#include "meleeImpact.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace IKIGAI::ECS {
namespace {
	using Vec = MATH::Vector3f;
	using Quat = MATH::QuaternionF;
	using Motor = CharacterMotorComponent;
	using Melee = MeleeComponent;
	using World = PHYSICS::World;
	using Hand = Melee::Hand;
	using Kind = Melee::WeaponKind;
	constexpr float eyeHeight = 1.55f;

	UTILS::WeakPtr<RagdollComponent> resolveRagdoll(SCENE_SYSTEM::Scene& scene, Motor& motor) {
		auto visual = Resolve<TransformComponent>(scene, motor.settings.Visual);
		auto rag = visual ? visual->obj->getComponent<RagdollComponent>() : nullptr;
		if (!rag || rag->settings.Active.FrequencyHz <= 0 || rag->settings.ActiveSecondsAfterImpulse != 0) {
			throw std::invalid_argument("Melee requires continuous active ragdoll bodies");
		}
		return rag;
	}
	void bindHand(VariableContextComponent& context, size_t& hand, size_t& weight, bool left = false) {
		hand = context.slot(left ? "LeftGripPosition" : "GripPosition");
		weight = context.slot(left ? "LeftGripWeight" : "GripWeight");
		if (context.type(hand) != DATA::ValueType::Vector3 || context.type(weight) != DATA::ValueType::Float) {
			throw std::invalid_argument("Invalid melee hand bindings");
		}
	}
	bool reserved(const Melee& game, int index) {
		return index == game.right.held || index == game.left.held
			|| std::ranges::any_of(game.targets, [index](const auto& target) { return target.held == index; });
	}
	void bindArm(Melee::GripState& grip, RagdollComponent& ragdoll, bool left = false) {
		grip = {};
		const auto skeleton = ragdoll.obj->getComponent<SkeletalComponent>();
		const auto graph = ragdoll.obj->getComponent<SkeletalStateGraphComponent>();
		if (skeleton && skeleton->getSkeleton() && graph) {
			const auto& rig = *skeleton->getSkeleton();
			for (const auto& modifier : graph->settings.PoseModifiers) {
				if (modifier.Target == (left ? "LeftGripPosition" : "GripPosition") && modifier.Mode == PoseModifierMode::TwoBone) {
					grip.armChain = SKELETON::IK::resolveChain(rig, rig.findJointIndex(modifier.Start), rig.findJointIndex(modifier.Tip));
					break;
				}
			}
		}
	}
	void bindScene(Melee& game, Motor& motor, VariableContextComponent& context) {
		auto& scene = *game.obj->getScene();
		bindHand(context, game.right.handSlot, game.right.weightSlot);
		if (game.settings.LeftHand) {
			bindHand(context, game.left.handSlot, game.left.weightSlot, true);
		}
		auto effect = [&](const ComponentReference& ref) {
			UTILS::WeakPtr<ParticleSystem3DComponent> emitter {};
			if (!ref.empty()) {
				emitter = Resolve<ParticleSystem3DComponent>(scene, ref);
				if (!emitter || emitter->obj->getParent()) {
					throw std::invalid_argument("Melee effect must be world-space");
				}
			}
			return emitter;
		};
		game.breakEffect = effect(game.settings.BreakEffect);
		game.clashEffect = effect(game.settings.ClashEffect);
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
			auto& dummy = game.targets.emplace_back();
			dummy.motor = target;
			dummy.ragdoll = resolveRagdoll(scene, *target);
			dummy.burst = burst;
			dummy.health = game.settings.Health;
			const auto variables = target->obj->getComponent<VariableContextComponent>();
			bindArm(dummy.grip, *dummy.ragdoll);
			if (variables && !dummy.grip.armChain.empty()) {
				bindHand(*variables, dummy.handSlot, dummy.weightSlot);
			}
			if (!entry.HeldWeapon.empty()) {
				const auto weapon = Resolve<Physics3DComponent>(scene, entry.HeldWeapon);
				const auto found = std::ranges::find_if(game.bodies, [&](const auto& item) { return item.get() == weapon.get(); });
				const int index = static_cast<int>(found - game.bodies.begin());
				if (!weapon || found == game.bodies.end() || reserved(game, index) || !variables) {
					throw std::invalid_argument("A target needs an available melee weapon and grip variables");
				}
				dummy.held = index;
				if (dummy.grip.armChain.empty()) {
					bindHand(*variables, dummy.handSlot, dummy.weightSlot);
				}
			}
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
		bindArm(game.right.grip, *game.player);
		if (game.settings.LeftHand) {
			bindArm(game.left.grip, *game.player, true);
		}
		MeleeDurability::bind(game);
		game.disarmRandom.seed(std::random_device {}());
		if (game.settings.MaxArmStretch > 1.f
			&& (game.right.grip.armChain.size() != 3 || (game.settings.LeftHand && game.left.grip.armChain.size() != 3))) {
			throw std::invalid_argument("Arm stretch requires a two-bone GripPosition modifier");
		}
	}
	Vec limited(Vec v, float maximum) {
		float speed = v.magnitude();
		return speed > maximum ? v * (maximum / speed) : v;
	}
	bool metal(const Melee& game, int index) {
		return game.settings.Weapons[index].Kind != Kind::Bat;
	}
	bool hasGuest(const Melee& game) {
		return game.coop.isHost() && game.coop.connected() && !game.targets.empty();
	}
	Hand* holder(Melee& game, int index) {
		if (index < 0) {
			return nullptr;
		}
		if (game.right.held == index) {
			return &game.right;
		}
		if (game.left.held == index) {
			return &game.left;
		}
		if (hasGuest(game) && game.targets.front().held == index) {
			return &game.targets.front();
		}
		return nullptr;
	}
	void disarm(Melee& game, Melee::Dummy& target, World& world, Vec impulse) {
		if (target.held < 0) {
			return;
		}
		auto weapon = game.bodies[target.held];
		if (auto* body = weapon ? weapon->body() : nullptr) {
			const auto grip = body->getPointInWorldSpace(game.settings.Weapons[target.held].Grip);
			world.applyImpulse(body->id, impulse, grip);
		}
		target.clear();
		if (auto variables = target.motor->obj->getComponent<VariableContextComponent>(); variables && variables->runtime()) {
			variables->write(target.weightSlot, 0.f);
		}
	}
	// Evaluate the whole contact batch before rolling. A single stroke can
	// touch both the forearm and the handle, even across several physics ticks.
	bool tryDisarm(Melee& game, Hand& hand, const RagdollComponent& owner, const World& world, float dt, bool braced = false) {
		auto& grip = hand.grip;
		const int held = hand.held;
		const bool firm = hand.charging || braced;
		grip.fatigue = std::clamp(grip.fatigue + dt * (firm ? .19f : -.42f), 0.f, 1.f);
		if (grip.disarmCooldown <= 0.f) {
			grip.stability = std::min(100.f, grip.stability + dt * (firm ? 4.f : 20.f));
		}
		grip.disarmCooldown = std::max(0.f, grip.disarmCooldown - dt);
		if (held < 0 || !game.tuning.DisarmOnImpact || game.tuning.DisarmChance <= 0.f || game.lastTick == world.tick()) {
			return false;
		}
		const auto* weapon = game.bodies[held] ? game.bodies[held]->body() : nullptr;
		if (!weapon) {
			return false;
		}
		float loss = 0.f;
		bool touching = false;
		const bool local = &hand == &game.right || &hand == &game.left;
		for (const auto& hit : world.impacts()) {
			for (size_t i = 0; i < game.bodies.size(); ++i) {
				if (local && (game.right.held == static_cast<int>(i) || game.left.held == static_cast<int>(i))) {
					continue;
				}
				const auto& item = game.bodies[i];
				const auto* attacker = item ? item->body() : nullptr;
				if (!attacker || attacker == weapon || (hit.bodyA != attacker->id && hit.bodyB != attacker->id)) {
					continue;
				}
				const auto victim = hit.bodyA == attacker->id ? hit.bodyB : hit.bodyA;
				if (victim == weapon->id) {
					const auto& spec = game.settings.Weapons[held];
					const float z = weapon->getPointInLocalSpace(hit.point).z;
					if (std::abs(z - spec.Grip.z) > spec.GripHalfLength) {
						continue;
					}
				}
				else {
					const auto part = owner.segmentForBody(victim);
					if (!part || std::ranges::find(grip.armChain, static_cast<int>(owner.segment(*part).bone)) == grip.armChain.end()) {
						continue;
					}
				}
				touching = true;
				// A moving hilt hitting a stationary blade is not an incoming strike.
				const float incoming = hit.bodyA == attacker->id ? hit.normalSpeedA : hit.closingSpeed - hit.normalSpeedA;
				if (hit.closingSpeed >= 2.4f && incoming >= 2.4f && incoming >= hit.closingSpeed * .45f) {
					const float force = std::clamp(std::min(incoming, hit.closingSpeed) / 8.f, .25f, 1.f);
					loss = std::max(loss, force * (victim == weapon->id ? 70.f : 60.f));
				}
			}
		}
		if (grip.disarmCooldown > 0.f || loss <= 0.f) {
			if (touching && grip.disarmCooldown > 0.f) {
				grip.disarmCooldown = .3f;
			}
			return false;
		}
		grip.disarmCooldown = .3f;
		const float resistance = firm ? (.48f + .47f * grip.fatigue) : 1.f;
		grip.stability = std::max(0.f, grip.stability - loss * resistance);
		hand.shock = 1.f;
		const float chance = game.tuning.DisarmChance * resistance;
		if (grip.stability <= 0.f || std::uniform_real_distribution<float>(0.f, 100.f)(game.disarmRandom) < chance) {
			game.feedback.play(MeleeCue::Disarm, weapon->getPosition(), 1.f, metal(game, held));
			return true;
		}
		return false;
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
	void updatePlayer(Melee& game, Motor& motor, const World& world, float dt) {
		if (game.respawn > 0.f) {
			game.respawn = std::max(0.f, game.respawn - dt);
			if (game.respawn == 0.f) {
				motor.resetRequested = true;
			}
		}
		if (motor.resetRequested) {
			game.health = game.tuning.MaxHealth;
			game.injuryCooldown = 0.f;
			game.respawn = 0.f;
		}
		else if (game.respawn > 0.f) {
			return;
		}
		else {
			// The capsule owns landings. Once the ragdoll takes over, only count
			// the hardest external collision, not every limb touching the floor.
			game.injuryCooldown = std::max(0.f, game.injuryCooldown - dt);
			float speed = motor.landed ? motor.impactSpeed : 0.f;
			if (game.player->state() == RagdollState::Simulated && world.tick() != game.lastTick) {
				for (const auto& hit : world.impacts()) {
					if (hit.closingSpeed > speed && hit.normalImpulse > 10.f
						&& game.player->ownsBody(hit.bodyA) != game.player->ownsBody(hit.bodyB)) {
						speed = hit.closingSpeed;
					}
				}
			}
			if (game.injuryCooldown <= 0.f && speed > 8.f) {
				game.health = std::max(0.f, game.health - 12.f * (speed - 8.f));
				game.injuryCooldown = .6f;
				if (game.health <= 0.f) {
					game.player->activate();
					game.respawn = game.settings.RespawnSeconds;
					return;
				}
			}
		}
		updateRecovery(*game.player, motor, game.playerDownTime, 1.f, dt);
	}
	void updateTarget(Melee::Dummy& target, Melee& game, float dt) {
		auto& motor = *target.motor;
		if (target.respawn > 0) {
			target.respawn -= dt;
			if (target.respawn <= 0) {
				target.health = game.settings.Health;
				target.reaction = {};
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
		target.reaction.advance(*target.ragdoll, dt);
		updateRecovery(*target.ragdoll, motor, target.downTime, 1.6f, dt);
	}
	void damage(Melee& game, Melee::Dummy& target, World& world) {
		// A swing can hit several limbs in a single tick. Pick the strongest
		// contact before starting the cooldown, independent of solver order.
		MeleeImpact best {};
		Vec point {};
		size_t segment = 0;
		size_t weaponIndex = 0;
		for (size_t i = 0; i < game.bodies.size(); ++i) {
			const auto* body = game.bodies[i] ? game.bodies[i]->body() : nullptr;
			auto* hand = holder(game, static_cast<int>(i));
			if (!body || target.held == static_cast<int>(i) || (hand && hand->gripTime < .2f) || game.wear[i].respawn > 0.f) {
				continue;
			}
			const auto& weapon = game.settings.Weapons[i];
			for (const auto& hit : world.impacts()) {
				if (hit.bodyA != body->id && hit.bodyB != body->id) {
					continue;
				}
				const auto part = target.ragdoll->segmentForBody(hit.bodyA == body->id ? hit.bodyB : hit.bodyA);
				if (!part) {
					continue;
				}
				const bool active = hand && hand->swing > 0.f;
				const bool running = hand
					&& (hand == &game.right		 ? game.input.running
							: hand == &game.left ? game.input.leftRunning
												 : game.coop.remote().running);
				auto impact = evaluateMeleeImpact(weapon, *body, hit, active, running);
				if (hand) {
					const float power = active ? hand->power : 0.f;
					const float force = game.tuning.Strength * (1.f + .48f * power);
					impact.damage *= force * game.tuning.Damage;
					impact.strength *= force;
					impact.impulse *= force;
					if (weapon.Kind == Kind::Bat) {
						impact.impulse *= 1.32f;
					}
					if (weapon.Kind == Kind::Sword && active && hand->stroke == Melee::Stroke::Thrust) {
						impact.damage *= 1.24f;
					}
					if (weapon.Kind == Kind::Hammer && active && hand->stroke == Melee::Stroke::Overhead) {
						impact.strength *= 1.35f;
					}
				}
				impact.damage *= MeleeReaction::damageScale(target.ragdoll->segment(*part).zone);
				if (impact.damage > best.damage) {
					best = impact;
					point = hit.point;
					segment = *part;
					weaponIndex = i;
				}
			}
		}
		if (best.damage <= 0.f) {
			return;
		}
		const auto& weapon = game.settings.Weapons[weaponIndex];
		const auto seed = world.tick() + game.bodies[weaponIndex]->simulationId();
		target.health = std::max(0.f, target.health - best.damage);
		const float intensity = std::clamp(best.strength, .15f, 1.f);
		game.feedback.play(MeleeCue::Flesh, point, intensity, metal(game, int(weaponIndex)));
		if (auto* striking = holder(game, int(weaponIndex)); striking && (striking == &game.right || striking == &game.left)) {
			game.hitFlash = .16f;
			game.impactPower = intensity;
			striking->shock = std::max(striking->shock, intensity * game.tuning.Feedback);
			if (!best.cutting && intensity > .35f) {
				striking->hitStop = game.tuning.Feedback * (intensity > .8f ? .065f : .03f);
			}
		}
		if (target.health <= 0) {
			disarm(game, target, world, (best.direction + Vec { 0, .5f, 0 }) * (3.f * best.strength));
		}
		target.cooldown = best.cutting ? weapon.ContactInterval : std::max(.18f, weapon.SwingSeconds * .8f / game.tuning.SwingSpeed);
		if (target.health <= 0) {
			target.burst->obj->tryGetTransform()->setLocalPosition(target.ragdoll->pelvisPosition());
			target.burst->restart(seed);
			target.respawn = game.settings.RespawnSeconds;
			target.motor->obj->setActive(false);
			return;
		}
		if (target.hitEffect) {
			target.hitEffect->obj->tryGetTransform()->setLocalPosition(point);
			target.hitEffect->restart(seed);
		}
		target.reaction.apply(*target.ragdoll, segment, point, best);
		target.downTime = 0;
	}
	int nearest(const Melee& game, Vec feet, Vec forward, Vec gaze) {
		float best = std::numeric_limits<float>::max();
		int index = -1;
		const Vec eye = feet + Vec { 0, eyeHeight, 0 };
		for (size_t i = 0; i < game.bodies.size(); ++i) {
			auto* body = game.bodies[i] ? game.bodies[i]->body() : nullptr;
			if (!body || game.wear[i].respawn > 0.f || reserved(game, static_cast<int>(i))) {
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
	Vec pullWeapon(World& world, PHYSICS::Body& body, Vec handle, Vec hand, Vec velocity, Quat aim, float softness, float dt) {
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
		return impulse;
	}
	float ease(float phase) {
		const float t = std::clamp(phase, 0.f, 1.f);
		return t * t * (3.f - 2.f * t);
	}
	void holdGuard(Melee& game, Melee::Dummy& target, World& world, float dt) {
		if (target.held < 0) {
			return;
		}
		const auto weapon = game.bodies[target.held];
		auto* body = weapon ? weapon->body() : nullptr;
		const auto variables = target.motor->obj->getComponent<VariableContextComponent>();
		if (!body || !variables || !variables->runtime()) {
			return;
		}
		const auto& motor = *target.motor;
		const Quat facing(Vec { 0, motor.heading, 0 });
		const Vec hand = motor.motor.capsule.feet + facing * Vec { -.32f, 1.16f, .34f };
		const Vec handle = game.settings.Weapons[target.held].Grip;
		const Vec grip = body->getPointInWorldSpace(handle);
		target.grip.snagTime = (grip - hand).magnitude() > 1.1f ? target.grip.snagTime + dt : 0.f;
		if (target.ragdoll->state() == RagdollState::Simulated || target.grip.snagTime > .4f) {
			disarm(game, target, world, {});
			return;
		}
		pullWeapon(world, *body, handle, hand, motor.motor.velocity, facing * Quat(Vec { -34, 0, 0 }), .5f, dt);
		variables->write(target.handSlot, grip);
		variables->write(target.weightSlot, 1.f);
	}
	// The motor is kinematic. Feed the horizontal reaction back through its
	// collision-aware movement, without transferring arm motion into jumps.
	void recoil(Melee& game, Vec impulse) {
		constexpr float bracedMass = 25.f;
		impulse.y = 0.f;
		game.recoilVelocity = limited(game.recoilVelocity + impulse * (game.tuning.Recoil / bracedMass), 2.5f);
	}
	void updateGripLoad(Melee& game, Hand& hand, const Motor& motor, World& world, float dt) {
		hand.shock *= std::exp(-10.f * dt);
		auto* body = hand.held >= 0 && game.bodies[hand.held] ? game.bodies[hand.held]->body() : nullptr;
		if (!body || hand.gripTime < .3f) {
			return;
		}

		// Track the weapon's angular momentum around the player, not mouse
		// speed. Running straight with a weapon should not spend balance.
		const Vec radius = body->getPosition() - motor.motor.capsule.feet;
		const Vec relative = body->getVelocity() - motor.motor.velocity;
		const float momentum = std::abs(radius.cross(relative).y) * body->getMass();
		const float load = motor.motor.grounded ? ease((momentum - 11.f) / 19.f) : 0.f;
		game.strain = std::clamp(game.strain + dt * (2.1f * load * (game.braced ? .65f : 1.f)), 0.f, 1.f);

		// A single collision can report several body pairs. Count the biggest
		// jolt once, including hits against the floor and rails.
		float jolt = 0.f;
		Vec normal {};
		if (world.tick() != game.lastTick) {
			for (const auto& hit : world.impacts()) {
				if ((hit.bodyA != body->id && hit.bodyB != body->id) || hit.closingSpeed < 2.f) {
					continue;
				}
				const float transmitted = std::min(hit.normalImpulse, body->getMass() * hit.closingSpeed);
				if (transmitted > jolt) {
					jolt = transmitted;
					normal = hit.bodyA == body->id ? -hit.normal : hit.normal;
				}
			}
		}
		if (jolt > 0.f) {
			recoil(game, normal * jolt);
			hand.shock = std::max(hand.shock, std::min(1.f, jolt / 16.f));
			if (motor.motor.grounded) {
				game.strain = std::min(1.f, game.strain + .26f * ease((jolt - 5.f) / 23.f));
			}
		}
		if (game.strain >= 1.f) {
			const Vec carry = limited(Vec { relative.x, 0, relative.z } * (4.f * body->getMass()), 150.f);
			game.player->push(carry + Vec { 0, 20.f, 0 });
			game.player->activate();
			MeleeSystem::releaseWeapon(game, hand.held);
		}
		else if (game.parryFlash <= 0.f && tryDisarm(game, hand, *game.player, world, dt, game.braced || game.blocking)) {
			MeleeSystem::releaseWeapon(game, hand.held);
		}
	}
	void driveGrip(Melee& game, Hand& hand, Motor& motor, VariableContextComponent& context, World& world, const Melee::Input& input, float dt,
		bool left, bool blocking, bool remote = false) {
		if (hand.held < 0) {
			return;
		}
		auto& item = game.bodies[hand.held];
		auto* body = item ? item->body() : nullptr;
		const auto& weapon = game.settings.Weapons[hand.held];
		const auto velocity = motor.motor.velocity;
		const Quat facing(Vec { 0, motor.desiredHeading, 0 });
		const Quat view = facing * Quat(Vec { input.pitch, 0, 0 });
		if (!body || (left ? input.leftToss : input.toss)) {
			if (body) {
				const Vec launch = velocity + limited(body->getVelocity() - velocity, 8.f) * .45f
					+ view * Vec { 0, 1.35f, 10.f * std::sqrt(game.tuning.Strength) };
				const Vec spin = body->getRotation() * .6f + view * Vec { 7, 0, 0 };
				if (!remote) {
					recoil(game, (body->getVelocity() - launch) * body->getMass());
				}
				world.setVelocity(body->id, launch, spin);
			}
			MeleeSystem::releaseWeapon(game, hand.held);
			return;
		}
		hand.gripTime += dt;
		const Vec shoulder = motor.motor.capsule.feet + facing * Vec { left ? .19f : -.19f, 1.36f, 0 };
		const Vec grip = body->getPointInWorldSpace(weapon.Grip);
		hand.grip.snagTime = hand.gripTime > .55f && (grip - shoulder).magnitude() > 1.65f ? hand.grip.snagTime + dt : 0.f;
		if (hand.grip.snagTime > .4f) {
			MeleeSystem::releaseWeapon(game, hand.held);
			return;
		}
		const bool braced = !remote && !left && game.braced;
		auto pose = meleePose(game, hand, input, motor.desiredHeading, body->getMass(), dt, left, blocking, braced);
		const Vec eye = motor.motor.capsule.feet + Vec { 0, eyeHeight, 0 };
		const Vec destination = shoulder + limited(eye + view * pose.palm - shoulder, pose.reach);
		const auto impulse = pullWeapon(world, *body, weapon.Grip, destination, velocity, view * Quat(pose.angles), pose.softness, dt);
		if (!remote) {
			recoil(game, -impulse * ease((hand.gripTime - .22f) / .1f) * (braced ? .55f : 1.f));
		}
		context.write(hand.handSlot, grip);
		context.write(hand.weightSlot, std::min(1.f, hand.gripTime * 7.f));
		if (braced) {
			context.write(game.left.handSlot, body->getPointInWorldSpace(weapon.Grip + Vec { 0, 0, .18f }));
			context.write(game.left.weightSlot, 1.f);
		}
	}
	void selectWeapon(Melee& game, Hand& hand, Motor& motor, float pitch, bool guest = false) {
		if (hand.held >= 0) {
			MeleeSystem::releaseWeapon(game, hand.held);
			return;
		}
		const Vec forward = Quat(Vec { 0, motor.desiredHeading, 0 }) * Vec { 0, 0, 1 };
		const auto gaze = Quat(Vec { 0, motor.desiredHeading, 0 }) * Quat(Vec { pitch, 0, 0 }) * Vec { 0, 0, 1 };
		const int index = nearest(game, motor.motor.capsule.feet, forward, gaze);
		if (index < 0) {
			return;
		}
		hand.clear();
		hand.held = index;
		auto* body = game.bodies[index]->body();
		if (!guest) {
			body->mask &= static_cast<uint32_t>(game.settings.HeldWeaponMask);
		}
		game.feedback.play(MeleeCue::Pickup, body->getPosition(), .65f, metal(game, index));
	}
	void weaponClashes(Melee& game, World& world) {
		if (game.lastTick == world.tick()) {
			return;
		}
		for (const auto& hit : world.impacts()) {
			if (hit.closingSpeed < 2.4f) {
				continue;
			}
			int a = -1;
			int b = -1;
			for (size_t i = 0; i < game.bodies.size(); ++i) {
				const auto& item = game.bodies[i];
				if (!item || game.wear[i].respawn > 0.f) {
					continue;
				}
				if (item->simulationId() == hit.bodyA) {
					a = int(i);
				}
				if (item->simulationId() == hit.bodyB) {
					b = int(i);
				}
			}
			if (a < 0 || b < 0) {
				continue;
			}
			const bool first = game.right.held == a || game.left.held == a;
			const bool second = game.right.held == b || game.left.held == b;
			if (first && second) {
				continue;
			}
			const bool remote = hasGuest(game) && !first && !second && (game.targets.front().held == a || game.targets.front().held == b);
			if (!first && !second && !remote) {
				continue;
			}
			const bool defendA = first || (remote && game.targets.front().held == a);
			const int attacker = defendA ? b : a;
			const int defender = defendA ? a : b;
			const auto incoming = defendA ? hit.closingSpeed - hit.normalSpeedA : hit.normalSpeedA;
			auto* body = game.bodies[attacker]->body();
			if (!body) {
				continue;
			}
			const Vec outward = defendA ? hit.normal : -hit.normal;
			const float intensity = std::clamp(hit.closingSpeed / 10.f, .2f, 1.f);
			auto& window = remote ? game.targets.front().parryWindow : game.parryWindow;
			bool blocking = remote ? game.targets.front().blocking : game.blocking;
			const bool perfect = blocking && window > 0.f && incoming > 1.5f;
			if (game.clashCooldown <= 0.f || perfect) {
				game.feedback.play(perfect ? MeleeCue::Parry : MeleeCue::Clash, hit.point, intensity, metal(game, a) || metal(game, b));
				if (game.clashEffect) {
					game.clashEffect->obj->tryGetTransform()->setLocalPosition(hit.point);
					game.clashEffect->restart(world.tick() + body->id);
				}
				game.clashCooldown = .12f;
			}
			if (!blocking || incoming <= 1.5f) {
				continue;
			}
			if (perfect) {
				window = 0.f;
				if (!remote) {
					game.parryFlash = .2f;
				}
				world.applyImpulse(body->id, outward * (body->getMass() * std::min(hit.closingSpeed, 7.f)), hit.point);
				for (auto& dummy : game.targets) {
					if (dummy.held == attacker && dummy.ragdoll && dummy.respawn <= 0.f) {
						dummy.reaction.shove(*dummy.ragdoll, outward, 1.3f, false);
					}
				}
			}
			else if (!remote && hit.normalImpulse > (metal(game, defender) ? 21.f : 15.f) && game.parryFlash <= 0.f) {
				game.guardBreak = .36f;
				game.blocking = false;
				recoil(game, -outward * (hit.normalImpulse * 1.4f));
			}
		}
	}
	void shoveNearby(Melee& game, Motor& motor, bool shove, Melee::Dummy* self = nullptr) {
		const Vec forward = Quat(Vec { 0, motor.desiredHeading, 0 }) * Vec { 0, 0, 1 };
		for (auto& target : game.targets) {
			if (&target == self || !target.motor || !target.ragdoll || target.respawn > 0 || target.ragdoll->state() != RagdollState::Active) {
				continue;
			}
			const Vec delta = target.motor->motor.capsule.feet - motor.motor.capsule.feet;
			const float distance = delta.magnitude();
			const bool sprinting = distance < .85f && motor.motor.velocity.dot(forward) > 4.5f;
			if (delta.dot(forward) > .52f * distance && ((shove && distance < 1.55f) || sprinting)) {
				target.reaction.shove(*target.ragdoll, forward, game.tuning.Strength, sprinting);
				if (shove) {
					game.feedback.play(MeleeCue::Shove, target.ragdoll->pelvisPosition(), .8f, false);
				}
			}
		}
	}
	// A capped pull leaves contact solving to the ragdoll. A guest with
	// an empty primary hand can help pull the same dummy as the host.
	void grabTarget(Melee& game, Motor& motor, VariableContextComponent& context, float dt, Melee::Dummy* guest = nullptr) {
		const Vec forward = Quat(Vec { 0, motor.desiredHeading, 0 }) * Vec { 0, 0, 1 };
		const Vec origin = motor.motor.capsule.feet + Vec { 0, 1.f, 0 };
		const Vec goal = origin + forward * .85f;
		int selected = guest ? -1 : game.grabbed;
		if (selected < 0) {
			float nearest = 1.55f;
			for (size_t i = 0; i < game.targets.size(); ++i) {
				auto& target = game.targets[i];
				if (&target == guest || !target.ragdoll || target.respawn > 0.f) {
					continue;
				}
				const Vec delta = target.ragdoll->pelvisPosition() - origin;
				if (delta.dot(forward) > .55f * delta.magnitude() && delta.magnitude() < nearest) {
					selected = int(i);
					nearest = delta.magnitude();
				}
			}
		}
		if (selected < 0) {
			return;
		}
		auto& dummy = game.targets[selected];
		if (!dummy.ragdoll || dummy.respawn > 0.f || (dummy.ragdoll->pelvisPosition() - origin).magnitude() > 2.1f) {
			if (!guest) {
				game.grabbed = -1;
			}
			return;
		}
		const auto position = dummy.ragdoll->pelvisPosition();
		const Vec impulse = limited((goal - position) * 380.f + motor.motor.velocity * 30.f, 450.f) * dt;
		dummy.ragdoll->push(impulse);
		if (!guest) {
			game.grabbed = selected;
			recoil(game, -impulse * .3f);
		}
		const Hand& hand = guest ? static_cast<Hand&>(*guest) : game.left;
		context.write(hand.handSlot, position);
		context.write(hand.weightSlot, 1.f);
	}
	void poseArm(Melee& game, const Hand& hand, bool left, bool support) {
		// Ragdoll interpolation reconstructs this presentation pose each frame.
		// Stretch only here, keeping the simulation's joint anchors at rest length.
		if (hand.held < 0 || !game.player || game.player->state() != RagdollState::Active || hand.gripTime <= 0) {
			return;
		}
		const auto item = game.bodies[hand.held];
		const auto weaponTransform = item ? item->obj->tryGetTransform() : nullptr;
		const auto visual = game.player->obj->getComponent<SkeletalComponent>();
		const auto transform = game.player->obj->tryGetTransform();
		auto* playable = visual ? visual->sourcePlayable(nullptr) : nullptr;
		auto* pose = playable ? playable->getPose() : nullptr;
		if (!weaponTransform || !transform || !pose || !visual->getSkeleton()) {
			return;
		}
		const auto& rig = *visual->getSkeleton();
		const auto& chain = left ? game.left.grip.armChain : game.right.grip.armChain;
		if (chain.size() != 3 || pose->numKeyframes != rig.joints().size() || static_cast<size_t>(chain.back()) >= rig.joints().size()) {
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
		const Vec grip = weaponTransform->getRenderMatrix() * (game.settings.Weapons[hand.held].Grip + Vec { 0, 0, support ? .18f : 0.f });
		goal.target = MATH::Matrix4f::Inverse(transform->getRenderMatrix()) * grip;
		goal.pole = shoulder + Vec { left ? .55f : -.55f, -1.f, -.25f } * length;
		goal.weight = ease((hand.gripTime - .04f) / .15f);
		goal.preserveTipRotation = true;
		// Begin yielding just before full extension, keeping a slight elbow bend.
		const float ratio = (goal.target - shoulder).magnitude() / length;
		const float bend = .96f - .14f * hand.sweepReach - .06f * hand.shock - .04f * game.strain;
		const float stretch = std::clamp(ratio / bend, 1.f, game.settings.MaxArmStretch);
		if (stretch > 1.f) {
			const float scale = 1.f + (stretch - 1.f) * goal.weight;
			pose->keyframes[chain[1]].translation *= scale;
			pose->keyframes[chain[2]].translation *= scale;
			local = locals.generateTransforms(pose);
			global = globals.generateTransforms(local);
		}
		SKELETON::IK::solve(rig, chain, goal, *local, *global, pose);
	}
	void runGuest(Melee& game, World& world, float dt) {
		auto& guest = game.targets.front();
		if (!guest.motor || guest.respawn > 0.f || !guest.ragdoll) {
			return;
		}
		auto context = guest.motor->obj->getComponent<VariableContextComponent>();
		if (!context || !context->runtime() || guest.grip.armChain.size() != 3) {
			return;
		}
		context->write(guest.weightSlot, 0.f);
		if (guest.ragdoll->state() == RagdollState::Simulated) {
			MeleeSystem::releaseWeapon(game, guest.held);
			return;
		}
		const auto& command = game.coop.remote();
		Melee::Input input {};
		input.pick = command.pick;
		input.strike = command.strike;
		input.running = command.running;
		input.toss = command.toss;
		input.pitch = command.pitch;
		if (input.pick) {
			selectWeapon(game, guest, *guest.motor, input.pitch, true);
		}
		guest.shoveCooldown = std::max(0.f, guest.shoveCooldown - dt);
		const bool shove = guest.shoveCooldown <= 0.f && (command.shove || (input.strike && guest.held < 0));
		if (shove) {
			guest.shoveCooldown = .6f;
		}
		shoveNearby(game, *guest.motor, shove, &guest);
		if (command.grab && guest.held < 0) {
			grabTarget(game, *guest.motor, *context, dt, &guest);
		}
		driveGrip(game, guest, *guest.motor, *context, world, input, dt, false, guest.blocking, true);
	}
}
void MeleeSystem::poseGrip(Melee& game) {
	poseArm(game, game.right, false, false);
	if (game.settings.LeftHand) {
		if (game.braced && game.right.held >= 0) {
			poseArm(game, game.right, true, true);
		}
		else {
			poseArm(game, game.left, true, false);
		}
	}
}
void MeleeSystem::releaseWeapon(Melee& game, int index) {
	if (index < 0 || static_cast<size_t>(index) >= game.bodies.size()) {
		return;
	}
	auto item = game.bodies[index];
	if (item && item->body()) {
		item->body()->mask = static_cast<uint32_t>(item->settings.Mask);
	}
	const auto clear = [index](Hand& hand, Motor* motor) {
		if (hand.held != index) {
			return;
		}
		if (motor) {
			auto variables = motor->obj->getComponent<VariableContextComponent>();
			if (variables && variables->runtime()) {
				variables->write(hand.weightSlot, 0.f);
			}
		}
		hand.clear();
	};
	auto motor = game.obj->getComponent<Motor>();
	if (game.right.held == index) {
		game.braced = game.blocking = false;
	}
	clear(game.right, motor.get());
	clear(game.left, motor.get());
	for (auto& target : game.targets) {
		clear(target, target.motor.get());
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
	auto& world = game.obj->getScene()->physics3d();
	auto& input = game.input;
	game.feedback.advance(dt);
	game.hitFlash = std::max(0.f, game.hitFlash - dt);
	game.parryFlash = std::max(0.f, game.parryFlash - dt);
	game.clashCooldown = std::max(0.f, game.clashCooldown - dt);
	game.guardBreak = std::max(0.f, game.guardBreak - dt);
	if (game.coop.step(game, *motor, dt)) {
		return;
	}
	updatePlayer(game, *motor, world, dt);
	const bool standing = game.respawn <= 0.f && game.player->state() != RagdollState::Simulated && !motor->resetRequested;
	const bool shove = standing && (input.shove || (input.strike && game.right.held < 0)) && game.shoveCooldown <= 0.f;
	game.shoveCooldown = shove ? .6f : std::max(0.f, game.shoveCooldown - dt);
	const bool guest = hasGuest(game);
	auto updateBlock = [dt](bool requested, bool& blocking, float& window) {
		window = requested ? (blocking ? std::max(0.f, window - dt) : .18f) : 0.f;
		blocking = requested;
	};
	updateBlock(standing && input.block && game.guardBreak <= 0.f && (game.right.held >= 0 || game.left.held >= 0), game.blocking, game.parryWindow);
	if (guest) {
		auto& player = game.targets.front();
		updateBlock(game.coop.remote().block && player.held >= 0, player.blocking, player.parryWindow);
	}
	weaponClashes(game, world);
	for (auto& target : game.targets) {
		if (!target.motor || !target.ragdoll || !target.burst) {
			continue;
		}
		updateTarget(target, game, dt);
		if (target.respawn > 0.f || !target.motor->obj->getIsActive()) {
			continue;
		}
		if (world.tick() != game.lastTick && target.cooldown <= 0.f) {
			damage(game, target, world);
		}
		if (tryDisarm(game, target, *target.ragdoll, world, dt, target.blocking)) {
			disarm(game, target, world, {});
		}
	}
	// Resolve the last hit before a broken weapon releases its holder.
	MeleeDurability::step(game, world, dt);
	for (auto& target : game.targets) {
		if (guest && &target == &game.targets.front()) {
			continue;
		}
		if (target.motor && target.ragdoll && target.respawn <= 0.f) {
			holdGuard(game, target, world, dt);
		}
	}
	context->write(game.right.weightSlot, 0.f);
	if (game.settings.LeftHand) {
		context->write(game.left.weightSlot, 0.f);
	}
	if (!standing) {
		releaseWeapon(game, game.right.held);
		releaseWeapon(game, game.left.held);
		game.recoilVelocity = {};
		game.strain = 0.f;
		game.grabbed = -1;
	}
	else {
		game.recoilVelocity *= std::exp(-7.f * dt);
		game.strain = std::max(0.f, game.strain - dt * (game.right.held < 0 && game.left.held < 0 ? 1.f : .75f));
		shoveNearby(game, *motor, shove);
		const auto process = [&](Hand& hand, bool pick) {
			const int held = hand.held;
			updateGripLoad(game, hand, *motor, world, dt);
			if (pick && held == hand.held) {
				selectWeapon(game, hand, *motor, input.pitch);
			}
		};
		process(game.right, input.pick);
		if (game.settings.LeftHand) {
			process(game.left, input.leftPick);
		}
		game.braced = game.settings.LeftHand && game.blocking && game.left.held < 0 && game.right.held >= 0 && !input.grab;
		driveGrip(game, game.right, *motor, *context, world, input, dt, false, game.blocking);
		driveGrip(game, game.left, *motor, *context, world, input, dt, true, game.blocking);
		if (game.settings.LeftHand && game.left.held < 0 && input.grab) {
			grabTarget(game, *motor, *context, dt);
		}
		else {
			game.grabbed = -1;
		}
	}
	if (guest) {
		runGuest(game, world, dt);
	}
	game.lastTick = world.tick();
	input.strike = input.shove = input.pick = input.toss = false;
	input.leftPick = input.leftToss = input.leftStrike = false;
	input.wheel = 0.f;
}
}
#endif
