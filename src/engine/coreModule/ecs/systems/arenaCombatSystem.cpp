#include "arenaCombatSystem.h"
#include "arenaInteractionSystem.h"
#include "coreModule/ecs/components/ragdollComponent.h"
#if USE_AI && USE_PHYSICS_3D
#include "coreModule/ecs/componentReference.inl"
#include "coreModule/ecs/components/arenaCombatComponent.h"
#include "coreModule/ecs/components/characterMotorComponent.h"
#include "coreModule/ecs/components/variableContextComponent.h"
#include "sceneModule/scene.h"
#include <cmath>
namespace IKIGAI::ECS {
namespace {
	using Actor = ArenaCombatComponent;
	using Action = ArenaAction;
	using Motor = CharacterMotorComponent;
	using Vec = MATH::Vector3f;
	using Scene = SCENE_SYSTEM::Scene;
	enum Slot : size_t { Relaxed, Crouch, Uphill, Downhill, Hostile, Close, Target, Home, Station, Strike };
	void bindSlots(Actor& a, VariableContextComponent& context, const Motor& motor) {
		if (a.context.lock() == context.runtime()) {
			return;
		}
		constexpr std::array keys { "ArenaRelaxed", "ArenaCrouch", "ArenaUphill", "ArenaDownhill", "Hostile", "Close", "Target", "Home", "Station",
			"Strike" };
		for (size_t i = 0; i < (a.guard() ? keys.size() : size_t(Hostile)); ++i) {
			auto key = context.slot(keys[i]);
			const auto type = i >= Target && i <= Station ? DATA::ValueType::Vector3 : DATA::ValueType::Bool;
			if (context.type(key) != type || context.runtime()->schema().keys[key].Access != DATA::VariableAccess::Local) {
				throw std::invalid_argument("Invalid arena variable " + std::string(keys[i]));
			}
			a.slots[i] = key;
		}
		if (!a.guard() && std::ranges::any_of(a.settings.Stations, [](const auto& st) { return !st.Handle.empty(); })) {
			constexpr std::array targets { "ArenaHand", "ArenaLeft", "ArenaRight" };
			for (size_t i = 0; i < targets.size(); ++i) {
				auto key = context.slot(targets[i]);
				if (context.type(key) != (i == 0 ? DATA::ValueType::Vector3 : DATA::ValueType::Float)) {
					throw std::invalid_argument("Invalid arena IK binding");
				}
				a.activity.ikSlots[i] = key;
			}
		}
		a.home = motor.spawn;
		a.context = context.runtime();
	}
	bool inZone(const Actor& player, Vec position) {
		const Vec delta = position - player.settings.Center;
		const auto& extent = player.settings.Extent;
		return std::abs(delta.x) <= extent.x && std::abs(delta.y) <= extent.y && std::abs(delta.z) <= extent.z;
	}
	float distance(Vec a, Vec b) {
		auto d = a - b;
		return std::sqrt(d.x * d.x + d.z * d.z);
	}
	void animate(Actor& a, Motor& m, VariableContextComponent& context, float dt) {
		const auto v = m.motor.velocity;
		const float speed = distance(v, {});
		auto publish = [&](Slot slot, bool value) { context.write(a.slots[slot], value); };
		const bool moving = m.motor.grounded && speed > .55f;
		if (moving) {
			float slope = m.motionStep.appliedDelta.y / dt;
			if (m.motor.steppedUp || std::abs(slope) > speed * .8f) {
				slope = 0;
			}
			a.grade = slope > .15f ? 1 : slope < -.15f ? -1 : 0;
		}
		else {
			a.grade = 0;
		}
		publish(Relaxed, a.relaxed);
		publish(Crouch, a.crouched);
		publish(Uphill, a.grade == 1);
		publish(Downhill, a.grade == -1);
		const float turn = std::abs(m.turnRate);
		const float tilt = moving ? std::clamp(m.turnRate / 240.f, -.65f, .65f) : 0.f;
		a.lean += (tilt - a.lean) * (1.f - std::exp(-dt * 8.f));
		if (a.activity.phase != ArenaPhase::Free) {
			a.lastSpeed = speed;
			a.airTime = m.airTime;
			return;
		}
		const bool airborneEvent = m.jumpAccepted || m.landed;
		const bool canInterrupt = airborneEvent && a.action != Action::Strike && a.action != Action::Takedown && a.action != Action::Hit;
		if ((a.playing < 0 || canInterrupt) && a.stun <= 0 && a.attackTime <= 0 && !a.blocking) {
			if (canInterrupt && a.action != Action::None) {
				a.play(Action::None, 0);
			}
			using V = ArenaVariant;
			const bool right = m.turnRate < 0;
			const bool second = a.hasPose && a.contactPoints[6].z > a.contactPoints[5].z;
			const bool walk = m.wish.magnitude() < 2.65f;
			const V foot = second ? V::Second : V::Default;
			const V transition = second ? V::AlternateSecond : V::Alternate;
			auto play = [&](Action action, float seconds, V variant) {
				a.activity.variant = variant;
				a.play(action, seconds);
				a.activity.variant = V::Default;
			};
			const auto turnVariant = [&](bool aboutFace) {
				if (a.relaxed && second && !m.sprint) {
					if (a.crouched) {
						return aboutFace ? (right ? V::AlternateSecond : V::Alternate) : (right ? V::Transition : V::AlternateCrouch);
					}
					if (walk) {
						return aboutFace ? (right ? V::AlternateRun : V::Run) : (right ? V::BackSecond : V::Back);
					}
					return aboutFace ? (right ? V::RightSecond : V::LeftSecond) : (right ? V::Second : V::Default);
				}
				if (!a.relaxed && walk && aboutFace && !a.crouched && m.wish.dot(MATH::QuaternionF(Vec { 0, m.heading, 0 }) * Vec { 0, 0, 1 }) < 0) {
					return right ? V::BackSecond : V::Back;
				}
				if (a.crouched) {
					return aboutFace ? (right ? V::AlternateIdle : V::Idle) : (right ? V::AlternateLow : V::Low);
				}
				if (walk) {
					return aboutFace ? (right ? V::SideRight : V::SideLeft) : (right ? V::AlternateWalk : V::Walk);
				}
				if (m.sprint) {
					return aboutFace ? (right ? V::AlternateSprintSecond : V::SprintSecond) : (right ? V::AlternateSprint : V::Sprint);
				}
				return aboutFace ? (right ? V::RearRight : V::RearLeft) : (right ? V::Right : V::Left);
			};
			const V swivel = a.crouched ? (right ? (second ? V::AlternateIdle : V::Idle) : (second ? V::AlternateLow : V::Low))
				: walk					? (right ? (second ? V::SideRight : V::SideLeft) : (second ? V::AlternateWalk : V::Walk))
				: right					? (second ? V::RightSecond : V::Right)
										: (second ? V::LeftSecond : V::Default);
			// The graph already plays a normal landing. Reserve the fall overlays for
			// drops harder than a jump back onto level ground.
			const bool hardLanding = m.landed && a.airTime > .55f && m.impactSpeed > m.motor.jumpSpeed;
			if (hardLanding && speed <= 1.5f && a.worldEnabled && !a.relaxed) {
				play(Action::Stumble, m.impactSpeed > 8 ? .78f : .46f, m.impactSpeed > 8 ? V::Low : V::Idle);
			}
			else if (!m.motor.grounded && m.airTime > .82f && v.y < 0 && a.worldEnabled && !a.relaxed) {
				play(Action::Cliff, .82f, V::Low);
			}
			else if (hardLanding && speed > 1.5f) {
				play(m.impactSpeed > 8 ? Action::Roll : Action::Stumble, .85f, foot);
			}
			else if (m.jumpAccepted && speed > 4.8f) {
				play(Action::Across, .38f, foot);
			}
			else if (!m.motor.grounded && m.airTime > .22f && a.airTime <= .22f && v.y < 0) {
				play(Action::Cliff, .38f, foot);
			}
			else if (moving) {
				if (a.lastSpeed < .55f && turn > 80) {
					play(Action::Reface, .42f, turnVariant(std::abs(std::remainder(m.desiredHeading - m.heading, 360.f)) > 120.f));
				}
				else if (a.lastSpeed < 2.65f && speed >= 2.65f && !m.sprint) {
					play(Action::ToRun, .38f, foot);
				}
				else if (a.lastSpeed < 5.f && speed >= 5.f) {
					play(Action::ToSprint, .42f, a.lastSpeed < 2.65f ? transition : foot);
				}
				else if (a.lastSpeed >= 5.f && speed < 5.f) {
					play(walk ? Action::ToWalk : Action::FromSprint, .42f, walk ? transition : foot);
				}
				else if (a.lastSpeed >= 2.65f && speed < 2.65f && walk && m.wish.magnitude() > 1) {
					play(Action::ToWalk, .4f, foot);
				}
				else if (a.inside && !a.guard() && turn > 30.f && std::abs(std::remainder(m.desiredHeading - m.heading, 360.f)) < 35.f
					&& std::abs(std::cos(m.heading * MATH::PI / 180.f) * v.x - std::sin(m.heading * MATH::PI / 180.f) * v.z) > speed * .8f) {
					const float lateral = std::sin(m.heading * MATH::PI / 180.f) * v.z - std::cos(m.heading * MATH::PI / 180.f) * v.x;
					a.play(lateral < 0 ? Action::CircleLeft : Action::CircleRight, .65f);
				}
				else if (turn > 250.f) {
					const bool fullTurn = a.crouched && a.relaxed && turn > 430 && !right;
					play(Action::Spin, .58f, fullTurn ? (second ? V::Second : V::Transition) : swivel);
				}
			}
			else if (m.motor.grounded && turn > 90.f && !a.attention.aiming) {
				if (a.crouched) {
					const auto angle = std::abs(std::remainder(m.desiredHeading - m.heading, 360.f));
					auto side = angle < 67.5f ? (right ? V::RearRight : V::RearLeft)
						: angle < 112.5f	  ? (right ? V::Right : V::Left)
						: angle < 157.5f	  ? (right ? V::SideRight : V::SideLeft)
											  : (right ? V::BackSecond : V::Back);
					play(Action::Spin, .52f, side);
				}
				else {
					play(Action::Shuffle, .4f, swivel);
				}
			}
		}
		a.airTime = m.airTime;
		a.lastSpeed = speed;
	}
	bool canHit(const Motor& m, Vec target, float range) {
		const auto diff = target - m.motor.capsule.feet;
		float d = distance(diff, {});
		const float yaw = m.heading * MATH::PI / 180.f;
		return std::abs(diff.y) < 1.1f && d <= range && (d < .18f || std::sin(yaw) * diff.x + std::cos(yaw) * diff.z > d * .35f);
	}

	// Sweep the striking joint to the baked contact sample. The pose can lag the
	// fixed simulation tick, especially when a distant actor skips a render frame.
	int contact(const Actor& a, const Motor& from, const Actor& victim, const Motor& to, float range, const ArenaAttack* move) {
		if (!canHit(from, to.motor.capsule.feet, range)) {
			return -1;
		}
		if (!move) {
			return 1;
		}
		const auto local = MATH::QuaternionF(Vec { 0, -from.heading, 0 }) * (to.motor.capsule.feet - from.motor.capsule.feet);
		if (std::abs(local.x) > .46f || std::abs(local.y) > .65f) {
			return -1;
		}
		if (!a.hasPose || !victim.hasPose || move->Impact.squareMagnitude() < .01f) {
			return 1;
		}
		const auto kind = a.attacking;
		const bool leg = kind == Action::FrontKick || kind == Action::StepKick;
		const bool left = kind == Action::Jab || kind == Action::FirstPunch || kind == Action::MovingLeft || kind == Action::FrontKick;
		const Vec origin = a.contactPoints[(leg ? 5 : 3) + (left ? 0 : 1)];
		const Vec end = move->Impact + Vec { 0, 0, leg ? .17f : .13f };
		const Vec travel = end - origin;
		const auto rotation = MATH::QuaternionF(Vec { 0, to.heading - from.heading, 0 });
		constexpr std::array radii { .2f, .29f, .28f, .125f, .125f, .14f, .14f, .24f };
		constexpr std::array segments { 2, 1, 0, 4, 9, 7, 12, 1 };
		float best = leg ? .23f : .19f;
		int segment = -1;
		for (size_t i = 0; i < radii.size(); ++i) {
			Vec delta = local + rotation * victim.contactPoints[i] - origin;
			float t = std::clamp(delta.dot(travel) / std::max(.0001f, travel.squareMagnitude()), 0.f, 1.f);
			float gap = (delta - travel * t).magnitude() - radii[i];
			if (gap < best) {
				segment = segments[i];
				best = gap;
			}
		}
		return segment;
	}
	Action chooseAttack(const Actor& guard, float gap) {
		if (!guard.fighting) {
			return Action::Strike;
		}
		// Each post enters the sequence at a different point. Kicks can cover
		// the outer edge of the engagement radius where a jab would miss.
		const unsigned offset = guard.settings.Offset.x < 0 ? 1 : guard.settings.Offset.x > 0 ? 3 : 0;
		constexpr std::array sequence { Action::Jab, Action::FrontKick, Action::Cross, Action::StepKick, Action::Heavy };
		auto choice = sequence[(guard.strikes + offset) % sequence.size()];
		if (gap > guard.moveData(choice)->Reach) {
			choice = Action::FrontKick;
		}
		return choice;
	}
	bool start(Actor& a, Action kind) {
		if (a.activity.phase != ArenaPhase::Free || a.health <= 0 || a.cooldown > 0 || a.stun > 0 || a.attackTime > 0 || a.blocking
			|| a.action == Action::Takedown || !a.inside) {
			return false;
		}
		if (kind == Action::Jab && !a.guard()) {
			if (a.combo == 1) {
				kind = Action::Cross;
			}
			else if (a.combo == 2) {
				kind = Action::Heavy;
			}
		}
		const auto* move = a.moveData(kind);
		if (!move && kind != Action::Strike) {
			return false;
		}
		if (move && move->Cost > a.stamina) {
			return false;
		}
		a.activity.counterAttack = a.activity.counter > 0 && move;
		if (a.activity.counterAttack) {
			++a.activity.counters;
			a.activity.counter = 0;
		}
		const float lead = a.activity.counterAttack ? 0.f : a.guard() ? a.settings.Windup * .62f : .045f;
		a.attackTime = move ? move->Seconds + lead : .85f;
		a.windup = move ? move->Contact + lead : a.settings.Windup;
		a.cooldown = a.guard() ? std::max(a.settings.Cooldown, a.attackTime) : a.attackTime;
		a.stamina -= move ? move->Cost : 0.f;
		a.attacking = kind;
		a.combo = kind == Action::Jab ? 1 : kind == Action::Cross ? 2 : 0;
		a.chainTime = a.attackTime + .45f;
		++a.strikes;
		a.play(kind, a.attackTime);
		return true;
	}
	void tickAttack(Actor& a, float dt) {
		a.cooldown = std::max(0.f, a.cooldown - dt);
		a.attackTime = std::max(0.f, a.attackTime - dt);
		if (a.attackTime <= 0 && a.attacking != Action::None) {
			if (a.action == a.attacking) {
				a.play(Action::None, 0);
			}
			if (a.guard() && a.worldEnabled) {
				a.activity.retreat = .55f;
			}
			a.attacking = Action::None;
		}
		a.chainTime = std::max(0.f, a.chainTime - dt);
		if (a.chainTime <= 0) {
			a.combo = 0;
		}
		if (a.attackTime <= 0 && a.stun <= 0 && !a.blocking) {
			a.stamina = std::min(100.f, a.stamina + dt * 22.f);
		}
		a.inputTime = std::max(0.f, a.inputTime - dt);
		if (a.inputTime <= 0) {
			a.pending = Action::None;
		}
	}
	RagdollComponent* physicsBody(Actor& a) {
		for (auto child : a.obj->getChildren()) {
			if (auto rag = child->getComponent<RagdollComponent>()) {
				return rag.get();
			}
		}
		return nullptr;
	}
	void physicalRecovery(Actor& a, Motor& m, float dt) {
		auto& w = a.activity;
		if (!a.worldEnabled || a.health > 0 || w.phase != ArenaPhase::Free) {
			return;
		}
		auto* rag = physicsBody(a);
		if (!rag || rag->settings.GetUpClips.empty()) {
			return;
		}
		if (!w.physical) {
			const bool ready
				= rag->state() == RagdollState::Active || (rag->state() == RagdollState::Animated && rag->settings.ActiveSecondsAfterImpulse > 0);
			if (!ready || a.stun < 1.4f) {
				return;
			}
			rag->activate();
			w.physical = true;
			w.downTime = 0;
			w.rising = false;
			w.finisher = false;
			a.play(Action::None, 0);
		}
		w.downTime += dt;
		if (rag->state() == RagdollState::Simulated) {
			if (w.finisher && w.downTime >= 3.f) {
				rag->reset();
				w.rising = true;
			}
			else if (!w.finisher && !w.rising && w.downTime >= 1.65f) {
				w.rising = rag->tryGetUp();
				// An obstructed capsule can stay pinned in a corner. Retry until the body settles.
				if (!w.rising && w.downTime > 5.f) {
					rag->reset();
					w.rising = true;
				}
			}
		}
		else if (w.rising || w.downTime > 1.f) {
			if (w.finisher) {
				m.motor.reset(a.home);
				m.previous = m.rendered = a.home;
			}
			w.physical = w.rising = w.finisher = w.recovering = false;
			a.health = a.settings.Health;
			a.stun = 0;
			a.immunity = .85f;
			return;
		}
		a.stun = 1.5f;
		a.immunity = 1.55f;
		a.blocking = false;
	}
	void impact(Actor& attacker, Motor& from, Actor& victim, Motor& to, int segment) {
		if (victim.immunity > 0 || victim.health <= 0) {
			return;
		}
		auto& state = victim.activity;
		if (state.phase == ArenaPhase::Step && state.time < state.length * .8f) {
			state.counter = .75f;
			return;
		}
		const auto* move = attacker.moveData(attacker.attacking);
		const float blockCost = move ? move->Cost * 1.2f : 12.f;
		const bool defending
			= victim.blocking && to.motor.grounded && victim.attackTime <= 0 && victim.stun <= 0 && canHit(to, from.motor.capsule.feet, 3.f);
		const bool blocked = defending && victim.stamina >= blockCost;
		Vec direction = to.motor.capsule.feet - from.motor.capsule.feet;
		direction.y = 0;
		const float push = move ? move->Push : 2.f;
		to.motor.velocity += direction * ((blocked ? .25f : 1.f) * push / std::max(.01f, direction.magnitude()));
		if (defending) {
			victim.stamina = std::max(0.f, victim.stamina - blockCost);
		}
		if (blocked) {
			++victim.blocks;
			if (victim.worldEnabled) {
				state.counter = .65f;
				ArenaInteractionSystem::react(to, segment == 9 ? 9 : 4, 1.4f);
			}
			victim.immunity = .12f;
			return;
		}
		++attacker.hits;
		const int damage = move ? move->Damage + int(attacker.activity.counterAttack) : 1;
		if (victim.worldEnabled) {
			ArenaInteractionSystem::react(to, segment, push * 2.f);
			state.shove = PHYSICS::CHARACTER::unit(direction, {}) * push;
			state.shoveTime = .26f;
			if (victim.guard()) {
				state.retreat = .8f;
			}
		}
		victim.health = std::max(0, victim.health - damage);
		victim.cancelAttack();
		victim.blocking = false;
		const bool knockdown = victim.health == 0;
		victim.stun = knockdown ? 2.45f : defending ? .65f : .15f + .07f * damage;
		victim.immunity = knockdown ? 3.3f : victim.guard() ? .26f : .56f;
		if (knockdown && !move) {
			attacker.play(Action::Takedown, 1.45f);
		}
		const bool left = attacker.attacking == Action::Jab || attacker.attacking == Action::FrontKick || attacker.attacking == Action::FirstPunch
			|| attacker.attacking == Action::MovingLeft;
		if (knockdown && victim.guard() && attacker.activity.lethal && victim.worldEnabled) {
			state.phase = ArenaPhase::Rest;
			state.time = 0;
			victim.stun = state.length = 4.f;
			victim.play(left ? Action::DeathOne : Action::DeathTwo, state.length);
		}
		else if (knockdown && victim.worldEnabled && move && attacker.attacking != Action::FrontKick) {
			victim.play(left ? Action::FallRight : Action::FallLeft, 1.55f);
		}
		else if (knockdown) {
			victim.play(victim.fighting ? Action::Knockdown : Action::Fall, 1.55f);
		}
		else if (damage >= 2 && victim.worldEnabled) {
			victim.play(left ? Action::HardRight : Action::HardLeft, .55f);
		}
		else if (move && victim.fighting) {
			victim.play(left ? Action::HitRight : Action::HitLeft, .32f + damage * .07f);
		}
		else {
			const auto local = MATH::QuaternionF(Vec { 0, -to.heading, 0 }) * direction;
			state.variant = std::abs(local.x) > std::abs(local.z) ? (local.x > 0 ? ArenaVariant::Left : ArenaVariant::Right)
				: local.z > 0									  ? ArenaVariant::Back
																  : ArenaVariant::Default;
			victim.play(Action::Hit, .58f);
			state.variant = ArenaVariant::Default;
		}
	}
}
void ArenaCombatSystem::prepare(Scene& scene, float dt) {
	if (!(dt > 0)) {
		return;
	}
	for (auto& obj : scene.getObjects()) {
		auto actor = obj->getComponent<Actor>();
		if (!actor || !obj->getIsActive()) {
			continue;
		}
		auto motor = obj->getComponent<Motor>();
		auto ctx = obj->getComponent<VariableContextComponent>();
		if (!motor || !motor->initialized || !ctx || !ctx->runtime()) {
			continue;
		}
		auto& a = *actor;
		if (motor->motionStep.result == CharacterMotionResult::Reset) {
			const bool cheat = a.pacifist;
			a.onDisable();
			a.pacifist = cheat;
		}
		bindSlots(a, *ctx, *motor);
		tickAttack(a, dt);
		a.immunity = std::max(0.f, a.immunity - dt);
		physicalRecovery(a, *motor, dt);
		const auto previous = a.stun;
		a.stun = std::max(0.f, a.stun - dt);
		auto& state = a.activity;
		if (a.health == 0 && previous > .95f && a.stun <= .95f && state.phase != ArenaPhase::Rest) {
			Action recovery = a.crouched ? Action::RecoverCrouch : Action::RecoverRun;
			if (state.recovering) {
				recovery = state.direction.x < 0 ? Action::RollLeft : Action::RollRight;
			}
			else if (state.shortThrow) {
				recovery = Action::WalkUp;
			}
			state.recovering = false;
			if (a.action == Action::LeftTarget || a.action == Action::FallLeft) {
				state.variant = ArenaVariant::Left;
			}
			else if (a.action == Action::RightTarget || a.action == Action::FallRight) {
				state.variant = ArenaVariant::Right;
			}
			else if (a.action == Action::BackTarget) {
				state.variant = ArenaVariant::Alternate;
			}
			a.play(recovery, .95f);
			state.variant = ArenaVariant::Default;
		}
		if (a.health == 0 && a.stun <= 0) {
			if (state.phase == ArenaPhase::Rest) {
				motor->motor.reset(a.home);
				state.phase = ArenaPhase::Free;
				a.play(Action::None, 0);
			}
			a.health = a.settings.Health;
		}
		animate(a, *motor, *ctx, dt);
		const auto position = motor->motor.capsule.feet;
		if (!a.guard()) {
			a.inside = inZone(a, position);
			if (a.worldEnabled) {
				ArenaInteractionSystem::tactics(scene, a, *motor, dt);
			}
			if (!a.inside || !motor->motor.grounded) {
				a.cancelAttack();
				a.blocking = false;
			}
			continue;
		}
		auto player = Resolve<Motor>(scene, a.settings.Player);
		if (!player) {
			throw std::runtime_error("Missing arena player");
		}
		auto opponent = player->obj->getComponent<Actor>();
		if (!opponent || opponent->guard()) {
			throw std::runtime_error("Invalid arena target");
		}
		const Vec target = player->motor.capsule.feet;
		const bool enabled = a.health > 0 && player->initialized && player->obj->getIsActive() && !opponent->pacifist && inZone(*opponent, target)
			&& opponent->health > 0;
		if (a.action == Action::Takedown && (!inZone(*opponent, target) || opponent->pacifist)) {
			a.play(Action::None, 0);
		}
		if (!enabled && a.inside) {
			a.cancelAttack();
		}
		a.inside = enabled;
		if (a.worldEnabled) {
			ArenaInteractionSystem::tactics(scene, a, *motor, dt);
		}
		state.evadeCooldown = std::max(0.f, state.evadeCooldown - dt);
		const auto gap = distance(target, position);
		if (a.worldEnabled && enabled && state.phase == ArenaPhase::Free && state.observedStrike != opponent->strikes && opponent->windup > 0
			&& opponent->windup < .21f && a.windup <= 0 && a.attackTime < .32f && a.stun <= 0 && gap < 1.6f && canHit(*player, position, 1.65f)) {
			state.observedStrike = opponent->strikes;
			const Vec incoming = MATH::QuaternionF(Vec { 0, -player->heading, 0 }) * (position - target);
			const auto* attack = opponent->moveData(opponent->attacking);
			const bool dangerous = attack && attack->Damage >= 2 && std::abs(incoming.x) < .5f;
			if (state.evadeCooldown <= 0 && a.stamina >= 25 && (dangerous || (a.strikes + opponent->strikes) % 3 == 1)) {
				a.cancelAttack();
				state.dodgePressed = true;
				state.evadeCooldown = 2.2f;
			}
		}
		a.blocking = state.phase == ArenaPhase::Free && !state.dodgePressed && a.fighting && enabled && a.attackTime <= 0 && a.stun <= 0
			&& a.cooldown > .3f && a.stamina >= 15.f && distance(target, position) <= 1.4f && opponent->windup > 0 && opponent->windup < .20f
			&& (a.strikes + opponent->strikes) % 3 == 0;
		const auto& config = opponent->settings;
		const bool retreat = state.retreat > 0;
		Vec station = target + a.settings.Offset * (retreat ? 1.85f : 1.f);
		auto home = a.home;
		if (a.worldEnabled && !enabled && !opponent->pacifist && a.stun <= 0 && state.phase == ArenaPhase::Free) {
			if (state.rest > 0 || distance(home, position) < .35f) {
				state.rest += dt;
			}
			if (state.rest > 6) {
				home.x += 1.3f * std::sin((state.rest - 6) * 1.2f);
				if (a.action != Action::Patrol) {
					state.variant = a.relaxed ? ArenaVariant::Second : ArenaVariant::Default;
					a.play(Action::Patrol, a.relaxed ? a.clipDuration(Action::Patrol, 5.24f) : 5.24f);
					state.variant = ArenaVariant::Default;
				}
				if (state.rest > 6.f + a.duration) {
					state.rest = 0;
				}
			}
		}
		else {
			state.rest = 0;
			if (a.action == Action::Patrol) {
				a.play(Action::None, 0);
			}
		}
		station.x = std::clamp(station.x, config.Center.x - config.Extent.x, config.Center.x + config.Extent.x);
		station.z = std::clamp(station.z, config.Center.z - config.Extent.z, config.Center.z + config.Extent.z);
		ctx->write(a.slots[Hostile], enabled);
		ctx->write(
			a.slots[Close], enabled && !retreat && distance(target, position) <= a.settings.Reach * .88f && distance(station, position) < .65f);
		ctx->write(a.slots[Target], target);
		ctx->write(a.slots[Home], home);
		ctx->write(a.slots[Station], station);
		ctx->write(a.slots[Strike], false);
	}
	// Resolve already committed attacks against the current positions. Leaving
	// the volume, disabling aggression or dodging out of reach cancels damage.
	for (auto& obj : scene.getObjects()) {
		auto attacker = obj->getComponent<Actor>();
		if (!attacker || !obj->getIsActive() || attacker->windup <= 0) {
			continue;
		}
		auto& a = *attacker;
		a.windup = std::max(0.f, a.windup - dt);
		if (a.windup > 0 || !a.inside || a.stun > 0) {
			continue;
		}
		auto motor = obj->getComponent<Motor>();
		if (!motor || !motor->motor.grounded) {
			continue;
		}
		const auto* move = a.moveData(a.attacking);
		const float range = move ? move->Reach : a.settings.Reach;
		if (a.guard()) {
			auto target = Resolve<Motor>(scene, a.settings.Player);
			if (target) {
				auto victim = target->obj->getComponent<Actor>();
				const int segment = contact(a, *motor, *victim, *target, range, move);
				if (segment >= 0) {
					impact(a, *motor, *victim, *target, segment);
				}
			}
		}
		else {
			Actor* closest = nullptr;
			Motor* opponent = nullptr;
			float best = range;
			int part = -1;
			for (auto& other : scene.getObjects()) {
				auto guard = other->getComponent<Actor>();
				if (!guard || !guard->guard() || guard->health <= 0 || !other->getIsActive()) {
					continue;
				}
				auto candidate = other->getComponent<Motor>();
				if (!candidate) {
					continue;
				}
				const int segment = contact(a, *motor, *guard, *candidate, best, move);
				if (segment < 0) {
					continue;
				}
				part = segment;
				best = distance(motor->motor.capsule.feet, candidate->motor.capsule.feet);
				closest = guard.get();
				opponent = candidate.get();
			}
			if (closest) {
				impact(a, *motor, *closest, *opponent, part);
			}
		}
	}
}
void ArenaCombatSystem::resolve(Scene& scene) {
	bool committed = false;
	bool counterPending = false;
	for (auto& obj : scene.getObjects()) {
		auto a = obj->getComponent<Actor>();
		if (a && obj->getIsActive() && a->guard() && a->inside && a->activity.counter > 0 && a->stun <= 0) {
			counterPending = true;
		}
		if (a && obj->getIsActive() && a->guard() && a->attackTime > 0) {
			committed = true;
			break;
		}
	}
	for (auto& obj : scene.getObjects()) {
		auto a = obj->getComponent<Actor>();
		if (!a || !obj->getIsActive()) {
			continue;
		}
		auto motor = obj->getComponent<Motor>();
		if (!motor || !motor->initialized) {
			continue;
		}
		if (a->guard()) {
			if (auto context = a->context.lock()) {
				const auto& strike = context->readCurrent(a->slots[Strike]);
				const bool counter = a->activity.counter > 0 && a->activity.phase == ArenaPhase::Free;
				if (!committed && !a->activity.dodgePressed && a->inside && (counter || (!counterPending && strike && std::get<bool>(*strike)))
					&& motor->motor.grounded) {
					auto target = Resolve<Motor>(scene, a->settings.Player);
					if (target) {
						const auto gap = distance(motor->motor.capsule.feet, target->motor.capsule.feet);
						if (counter && canHit(*motor, target->motor.capsule.feet, 1.5f)) {
							a->cooldown = 0;
							a->blocking = false;
							committed = start(*a, gap > 1.1f ? Action::StepKick : Action::Cross);
						}
						else if (!counter) {
							committed = start(*a, chooseAttack(*a, gap));
						}
					}
				}
			}
		}
		else {
			if (a->attackRequested) {
				a->requestAttack(a->fighting ? Action::Jab : Action::Strike);
				a->attackRequested = false;
			}
			if (a->pending == Action::Strike) {
				float best = a->settings.Reach;
				for (auto& target : scene.getObjects()) {
					auto g = target->getComponent<Actor>();
					if (!g || !g->guard() || g->health <= 0 || !target->getIsActive()) {
						continue;
					}
					auto other = target->getComponent<Motor>();
					if (!other || !canHit(*motor, other->motor.capsule.feet, best)) {
						continue;
					}
					best = distance(other->motor.capsule.feet, motor->motor.capsule.feet);
					float angle = std::remainder(motor->heading - other->heading, 360.f);
					a->activity.variant = std::abs(angle) < 45 ? ArenaVariant::Back
						: std::abs(angle) > 135				   ? ArenaVariant::Default
						: angle < 0							   ? ArenaVariant::Left
															   : ArenaVariant::Right;
				}
			}
			if (a->pending != Action::None && motor->motor.grounded && start(*a, a->pending)) {
				a->pending = Action::None;
				a->inputTime = 0;
			}
			if (a->activity.phase == ArenaPhase::Free) {
				a->activity.variant = ArenaVariant::Default;
			}
		}
	}
}
}
#endif
