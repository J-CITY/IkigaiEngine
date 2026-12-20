#include "meleeHand.h"
#if USE_PHYSICS_3D
#include <algorithm>
#include <cmath>
namespace IKIGAI::ECS {
namespace {
	using Game = MeleeComponent;
	using Vec = MATH::Vector3f;
	using Stroke = Game::Stroke;
	using Kind = Game::WeaponKind;
	float smooth(float x) {
		const float t = std::clamp(x, 0.f, 1.f);
		return t * t * (3.f - 2.f * t);
	}
	Stroke direction(float yaw, float pitch, bool forward, Kind kind) {
		if (std::abs(pitch) > std::max(6.f, std::abs(yaw))) {
			return pitch < 0 ? Stroke::Overhead : Stroke::Rising;
		}
		if (std::abs(yaw) > 6.f) {
			return yaw < 0 ? Stroke::Side : Stroke::Backhand;
		}
		if (forward && kind == Kind::Sword) {
			return Stroke::Thrust;
		}
		return kind == Kind::Hammer ? Stroke::Overhead : Stroke::Side;
	}
	void prepare(Game& game, Game::Hand& hand, const Game::Input& input, float yaw, float dt, bool left) {
		const auto& weapon = game.settings.Weapons[hand.held];
		const bool press = left ? input.leftStrike : input.strike;
		const bool down = left ? input.leftRunning : input.running;
		if (press && !hand.charging) {
			hand.charging = true;
			hand.charge = 0.f;
			hand.aimYaw = yaw;
			hand.aimPitch = input.pitch;
		}
		if (hand.charging && down) {
			hand.charge = std::min(.85f, hand.charge + dt);
		}
		if (hand.charging && !down) {
			hand.charging = false;
			hand.queued = .15f;
		}
		// Never overwrite a stroke in progress when buffering the next click.
		if (hand.queued > 0.f && hand.swing <= 0.f) {
			hand.queued = 0.f;
			hand.power = smooth((hand.charge - .1f) / .48f);
			const float turn = std::remainder(yaw - hand.aimYaw, 360.f) * (left ? -1.f : 1.f);
			hand.stroke = hand.charge < .12f ? Stroke::Side : direction(turn, input.pitch - hand.aimPitch, input.thrust, weapon.Kind);
			hand.charge = 0.f;
			hand.swing = weapon.SwingSeconds;
			if (auto* body = game.bodies[hand.held]->body()) {
				game.feedback.play(MeleeCue::Swing, body->getPosition(), .55f + .45f * hand.power, weapon.Kind != Kind::Bat);
			}
		}
		hand.queued = std::max(0.f, hand.queued - dt);
	}
	void strokePose(MeleePose& pose, Game::Hand& hand, const Game::Weapon& weapon, float& extension) {
		const float phase = 1.f - hand.swing / weapon.SwingSeconds;
		const float cut = smooth((phase - .22f) / .35f);
		const float wind = smooth(phase / .22f) - cut;
		const float follow = cut - smooth((phase - .57f) / .43f);
		const float cast = smooth((phase - .18f) / .26f) - smooth((phase - .48f) / .34f);
		extension = std::max(extension, pose.reach * cast);
		switch (hand.stroke) {
		case Stroke::Overhead:
		case Stroke::Rising: {
			const float sign = hand.stroke == Stroke::Overhead ? 1.f : -1.f;
			pose.palm += Vec { .18f * cast, sign * (.24f * wind - .16f * follow), -.1f * wind };
			pose.angles.x += sign * (-40.f * wind + 74.f * follow) + 20.f * cast;
			pose.angles.y += 11.f * cast;
			break;
		}
		case Stroke::Thrust:
			pose.palm += Vec { .19f * cast, 0.f, -.16f * wind + .17f * cast };
			pose.angles.x += 40.f * cast;
			pose.angles.y += 9.f * cast;
			break;
		default: {
			const float sign = hand.stroke == Stroke::Side ? 1.f : -1.f;
			pose.palm += Vec { sign * (-.15f - .075f * pose.softness), .08f, -.09f } * wind
				+ Vec { sign * (.36f + .11f * pose.softness), -.03f, .05f } * follow;
			pose.angles.y += sign * (-46.f * wind + 68.f * follow);
			pose.angles.x += 13.f * wind + 47.f * follow;
			break;
		}
		}
	}
}
MeleePose meleePose(Game& game, Game::Hand& hand, const Game::Input& input, float yaw, float mass, float dt, bool left, bool blocking, bool braced) {
	const auto& weapon = game.settings.Weapons[hand.held];
	const float sway = std::sin(hand.gripTime * 2.7f);
	const auto look = MATH::QuaternionF(Vec { 0, yaw, 0 }) * MATH::QuaternionF(Vec { input.pitch, 0, 0 }) * Vec { 0, 0, 1 };
	const float turn = (look - hand.previousLook).magnitude() / dt;
	hand.previousLook = look;
	const float elastic = std::min(1.f, game.settings.MaxArmStretch - 1.f) * smooth((hand.gripTime - .14f) / .14f);
	hand.reachOffset = std::clamp(hand.reachOffset + input.wheel * .045f, -.16f, .2f);
	const float reach = game.tuning.Reach;
	const float flick = hand.gripTime > dt ? reach * smooth((turn * game.tuning.Sensitivity - .1f) / 1.25f) : 0.f;
	hand.sweepReach = std::max(flick, hand.sweepReach * std::exp(-5.f * dt));
	const bool firm = blocking || braced || hand.charging;
	const float softness = elastic * game.tuning.Softness * (firm ? .33f : 1.f);
	MeleePose pose { { -.235f, -.235f + .009f * sway, .46f }, { -37.f + 2.f * sway, -8.f, 0 }, softness, reach };
	float extension = hand.sweepReach * (firm ? .45f : 1.f);
	const bool sawing = weapon.ContactInterval > 0 && (left ? input.leftRunning : input.running);
	if (weapon.ContactInterval == 0) {
		prepare(game, hand, input, yaw, dt, left);
	}
	if (sawing) {
		pose.palm = { -.13f, -.19f + .027f * std::sin(55.f * hand.gripTime), .57f };
		pose.angles = { -8.f, 5.f, 0 };
		if (auto* body = game.bodies[hand.held]->body()) {
			game.feedback.play(MeleeCue::Saw, body->getPosition(), .8f, true);
		}
	}
	else if (hand.swing > 0.f) {
		strokePose(pose, hand, weapon, extension);
		// Briefly hold only this drive target. Physics, input and other actors keep advancing.
		if (hand.hitStop <= 0.f) {
			hand.swing = std::max(0.f, hand.swing - dt * game.tuning.SwingSpeed * (1.f + .17f * hand.power));
		}
	}
	else if (hand.charging) {
		const float tension = smooth(hand.charge / .3f);
		pose.palm += Vec { -.12f, .08f, -.09f } * tension;
		pose.angles.y -= 32.f * tension;
	}
	else if (blocking) {
		pose.palm = { -.24f, -.19f, .58f };
		pose.angles = { -21.f, 65.f, 0 };
		extension = 0.f;
	}
	hand.hitStop = std::max(0.f, hand.hitStop - dt);
	const float weight = std::clamp((mass - 1.25f) / 2.15f, 0.f, 1.f);
	const float fatigue = 1.f - hand.grip.stability * .01f;
	const float tremor = std::sin(42.f * hand.gripTime) * smooth((fatigue - .4f) / .6f);
	pose.palm.y -= .048f * weight + .11f * fatigue + .022f * tremor;
	pose.palm.z += extension * elastic + hand.reachOffset - .13f * hand.shock;
	pose.angles.x += 8.f * weight - 17.f * hand.shock + 11.f * fatigue + 4.f * tremor;
	if (left) {
		pose.palm.x = -pose.palm.x;
		pose.angles.y = -pose.angles.y;
	}
	pose.reach = .63f + reach * elastic + hand.reachOffset;
	return pose;
}
}
#endif
