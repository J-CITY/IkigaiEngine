#include "arenaInteractionSystem.h"
#include "coreModule/ecs/components/variableContextComponent.h"
#if USE_AI && USE_PHYSICS_3D
#include "coreModule/ecs/componentReference.inl"
#include "coreModule/ecs/components/arenaCombatComponent.h"
#include "coreModule/ecs/components/characterMotorComponent.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/ragdollComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "sceneModule/scene.h"
#include "skeletalModule/characterAnimation.h"
#include <cmath>
#include <utility>

namespace IKIGAI::ECS {
namespace {
	using Scene = SCENE_SYSTEM::Scene;
	using Actor = ArenaCombatComponent;
	using Motor = CharacterMotorComponent;
	using Action = ArenaAction;
	using Phase = ArenaPhase;
	using Kind = ArenaKind;
	using Variant = ArenaVariant;
	using Vec = MATH::Vector3f;
	using SKELETON::CHARACTER::smooth;
	Vec forward(float heading) {
		const float radians = heading * MATH::PI / 180.f;
		return { std::sin(radians), 0, std::cos(radians) };
	}
	Vec facing(Vec local, float heading) {
		return MATH::QuaternionF(Vec { 0, heading, 0 }) * local;
	}
	float angle(Vec v) {
		return std::atan2(v.x, v.z) * 180.f / MATH::PI;
	}
	void begin(Actor& a, Phase phase, Action action, float length = 0) {
		auto& w = a.activity;
		w.time = 0;
		w.length = length > 0 ? length : a.clipDuration(action);
		w.applied = false;
		w.phase = phase;
		a.play(action, w.length);
	}
	void finish(Actor& a) {
		auto& w = a.activity;
		w.phase = w.carried >= 0 ? Phase::Carry : Phase::Free;
		w.time = 0;
		w.station = -1;
		w.variant = Variant::Default;
		w.exitMoving = false;
		w.autoTraversal = false;
		w.slideTransition = false;
		w.slideCovered = false;
		w.gripWeight = 0;
		w.pullPressed = w.dropPressed = false;
		w.partner = -1;
		w.warp.cancel();
		a.play(Action::None, 0);
	}
	bool dynamic(Kind kind) {
		return kind == Kind::Can || kind == Kind::Pickup;
	}
	auto prop(Scene& scene, const ArenaStation& station) {
		return Resolve<Physics3DComponent>(scene, station.Target);
	}
	Vec point(Scene& scene, const ArenaStation& station) {
		if (!dynamic(station.Kind)) {
			return station.Spot;
		}
		auto body = prop(scene, station);
		return body && body->body() ? body->body()->getPosition() : station.End;
	}
	void updateGaze(Scene& scene, Actor& a, Motor& m) {
		auto& gaze = a.attention;
		gaze.targetYaw = 0;
		gaze.targetPitch = 0;
		gaze.tracking = false;
		if (a.activity.phase != Phase::Free || a.health <= 0 || a.stun > 0 || a.attackTime > 0) {
			return;
		}
		const Vec eye = m.motor.capsule.feet + Vec { 0, a.crouched ? 1.12f : 1.62f, 0 };
		if (gaze.captured) {
			const float relative = std::remainder(gaze.viewYaw - m.heading, 360.f);
			if (gaze.aiming || std::abs(relative) < 108.f) {
				gaze.targetYaw = relative;
				gaze.targetPitch = gaze.viewPitch;
				gaze.tracking = true;
			}
			if (gaze.aiming || std::abs(relative) > 38.f) {
				return;
			}
		}
		float limit = a.guard() ? 8.f : 4.5f;
		const auto consider = [&](Vec goal, float range) {
			auto d = goal - eye;
			const float gap = d.magnitude();
			if (gap < .18f || gap >= std::min(limit, range) || d.dot(forward(m.heading)) < .18f * gap) {
				return;
			}
			auto filter = m.motor.filter;
			filter.staticsOnly = true;
			if (PHYSICS::CHARACTER::raycast(scene.physics3d(), eye, d * .84f, filter)) {
				return;
			}
			gaze.targetYaw = std::remainder(angle(d) - m.heading, 360.f);
			gaze.targetPitch = std::asin(std::clamp(-d.y / gap, -1.f, 1.f)) * 180.f / MATH::PI;
			gaze.tracking = true;
			limit = gap;
		};
		if (a.guard()) {
			if (auto player = Resolve<Motor>(scene, a.settings.Player); player && player->initialized) {
				consider(player->motor.capsule.feet + Vec { 0, 1.55f, 0 }, limit);
			}
			return;
		}
		if (a.activity.nearest >= 0 && a.activity.nearest < int(a.settings.Stations.size())) {
			const auto& station = a.settings.Stations[a.activity.nearest];
			if (station.Kind < Kind::Hurdle) {
				auto goal = point(scene, station);
				if (!dynamic(station.Kind)) {
					goal += forward(station.Heading) * .55f + Vec { 0, station.Kind <= Kind::Bench ? .65f : 1.15f, 0 };
				}
				consider(goal, 2.5f);
			}
		}
		for (auto& object : scene.getObjects()) {
			auto other = object->getComponent<Actor>();
			if (!other || !other->guard() || !object->getIsActive()) {
				continue;
			}
			if (auto motor = object->getComponent<Motor>(); motor && motor->initialized) {
				consider(motor->motor.capsule.feet + Vec { 0, other->health > 0 ? 1.56f : .35f, 0 }, limit);
			}
		}
	}
	int nearestStation(Scene& scene, const Actor& a, Vec feet) {
		int best = -1;
		float limit = 1.48f;
		for (size_t i = 0; i < a.settings.Stations.size(); ++i) {
			const auto& st = a.settings.Stations[i];
			if (st.Kind >= Kind::Hurdle) {
				continue;
			}
			Vec delta = point(scene, st) - feet;
			if (std::abs(delta.y) > .85f) {
				continue;
			}
			delta.y = 0;
			const float d = delta.magnitude();
			if (d >= limit) {
				continue;
			}
			if (!dynamic(st.Kind) && st.Kind != Kind::Bench && st.Kind != Kind::Chair && delta.dot(forward(st.Heading)) < -.32f) {
				continue;
			}
			best = static_cast<int>(i);
			limit = d;
		}
		return best;
	}
	// Probe geometry in front of the motor. The station supplies timing only.
	int obstacle(Scene& scene, Actor& a, Motor& m, Vec direction) {
		using namespace PHYSICS::CHARACTER;
		auto& w = a.activity;
		auto& world = scene.physics3d();
		const auto capsule = m.motor.capsule;
		const Vec feet = capsule.feet;
		auto filter = m.motor.filter;
		filter.staticsOnly = true;
		direction = unit(Vec { direction.x, 0, direction.z }, forward(m.heading));
		auto wall = raycast(world, feet + Vec { 0, .54f, 0 }, direction * 1.65f, filter);
		if (!wall || std::abs(wall.normal.y) > .25f || direction.dot(wall.normal) > -.55f) {
			return -1;
		}
		const Vec inward = unit(Vec { -wall.normal.x, 0, -wall.normal.z });
		auto probe = [&](float depth) {
			auto p = wall.point + inward * depth;
			p.y = feet.y + 2.8f;
			return raycast(world, p, { 0, -3.2f, 0 }, filter);
		};
		auto lip = probe(.09f);
		const float height = lip.point.y - feet.y;
		if (!lip || lip.body != wall.body || lip.normal.y < .93f || height < .55f || height > 2.52f) {
			return -1;
		}
		auto level = [&](float depth) {
			const auto hit = probe(depth);
			return hit && hit.normal.y > .92f && std::abs(hit.point.y - lip.point.y) < .09f;
		};
		const bool over = height <= 1.22f && !level(1.12f);
		const Kind kind = over ? (level(.42f) ? Kind::Vault : Kind::Hurdle) : (height > 1.39f ? Kind::Climb : Kind::Mantle);
		if (!over && (!level(.4f) || !level(.91f))) {
			return -1;
		}
		auto land = probe(over ? 1.55f : .72f);
		if (!land || land.normal.y < .93f || std::abs(land.point.y - (over ? feet.y : lip.point.y)) > .28f) {
			return -1;
		}
		auto end = land.point + Vec { 0, .003f, 0 };
		auto start = wall.point - inward * .86f;
		start.y = feet.y;
		auto clear = capsule;
		if (!clearPath(world, clear, start, filter)) {
			return -1;
		}
		clear.feet = start;
		const Vec up { start.x, lip.point.y + .04f, start.z };
		if (!clearPath(world, clear, up, filter)) {
			return -1;
		}
		clear.feet = up;
		const Vec above { end.x, up.y, end.z };
		if (!clearPath(world, clear, above, filter)) {
			return -1;
		}
		clear.feet = above;
		if (!clearPath(world, clear, end, filter)) {
			return -1;
		}
		clear.feet = end;
		if (overlaps(world, clear, filter)) {
			return -1;
		}
		for (size_t i = 0; i < a.settings.Stations.size(); ++i) {
			if (a.settings.Stations[i].Kind != kind) {
				continue;
			}
			w.autoTraversal = true;
			w.obstacleHeight = height;
			w.landing = end;
			w.approach = start;
			w.direction = inward;
			return static_cast<int>(i);
		}
		return -1;
	}
	// Check both wrist locations. A single center ray also hits narrow posts.
	bool supportedRim(Scene& scene, const Actor& a, const Motor& m) {
		using namespace PHYSICS::CHARACTER;
		const auto& w = a.activity;
		const auto side = Vec { w.direction.z, 0, -w.direction.x } * a.settings.Parkour.GripHalfWidth;
		for (float sign : { -1.f, 1.f }) {
			const Vec edge = w.lip + side * sign;
			const auto surface = raycast(scene.physics3d(), edge + w.direction * .055f + Vec { 0, .11f, 0 }, { 0, -.22f, 0 }, m.motor.filter);
			if (!surface || surface.normal.y < .93f || std::abs(surface.point.y - w.lip.y) > .045f) {
				return false;
			}
		}
		return true;
	}
	bool clearPullUp(Scene& scene, const Actor& a, const Motor& m) {
		using namespace PHYSICS::CHARACTER;
		const auto& w = a.activity;
		auto capsule = m.motor.capsule;
		const auto& world = scene.physics3d();
		const auto filter = m.motor.filter;
		// Check support behind the edge and the complete L-shaped path of the standing capsule.
		const auto support = raycast(world, w.landing + Vec { 0, .1f, 0 }, { 0, -.2f, 0 }, filter);
		if (!support || support.normal.y < .93f || std::abs(support.point.y - w.lip.y) > .035f) {
			return false;
		}
		Vec raised = w.endpoint;
		raised.y = w.landing.y;
		capsule.feet = w.endpoint;
		if (!clearPath(world, capsule, raised, filter)) {
			return false;
		}
		capsule.feet = raised;
		if (!clearPath(world, capsule, w.landing, filter)) {
			return false;
		}
		capsule.feet = w.landing;
		return !overlaps(world, capsule, filter);
	}
	bool catchLedge(Scene& scene, Actor& a, Motor& m) {
		using namespace PHYSICS::CHARACTER;
		auto& w = a.activity;
		auto& body = m.motor;
		const auto& cfg = a.settings.Parkour;
		const Vec feet = body.capsule.feet;
		const Vec aim = unit(Vec { m.wish.x, 0, m.wish.z }, forward(m.heading));
		const auto& world = scene.physics3d();
		const auto wall = raycast(world, feet + Vec { 0, cfg.GripHeight - .46f, 0 }, aim * cfg.GripReach, body.filter);
		if (!wall || std::abs(wall.normal.y) > .2f || aim.dot(wall.normal) > -.65f) {
			return false;
		}
		const Vec into = unit(Vec { -wall.normal.x, 0, -wall.normal.z });
		const auto top = raycast(world, wall.point + into * .065f + Vec { 0, .76f, 0 }, { 0, -.98f, 0 }, body.filter);
		if (!top || top.body != wall.body || top.normal.y < .93f) {
			return false;
		}
		const float dy = top.point.y - feet.y - cfg.GripHeight;
		if (dy < -.21f || dy > .19f) {
			return false;
		}
		w.lip = wall.point;
		w.lip.y = top.point.y;
		w.direction = into;
		w.origin = feet;
		w.endpoint = w.lip - into * (body.capsule.radius + .045f) - Vec { 0, cfg.GripHeight, 0 };
		w.landing = w.lip + into * cfg.TopInset + Vec { 0, .006f, 0 };
		if (!supportedRim(scene, a, m) || !clearPath(world, body.capsule, w.endpoint, body.filter)) {
			return false;
		}
		w.topClear = clearPullUp(scene, a, m);
		w.nearest = -1;
		w.autoTraversal = false;
		w.variant = Variant::Default;
		w.gripBuffer = 0;
		a.crouched = false;
		a.cancelAttack();
		a.blocking = false;
		begin(a, Phase::LedgeCatch, Action::Catch, .18f);
		body.velocity = {};
		body.coyote = body.jumpBuffer = body.stepGrace = 0;
		return true;
	}
	void letGo(Actor& a, Motor& m) {
		auto& w = a.activity;
		w.gripCooldown = .55f;
		w.gripBuffer = 0;
		m.motor.velocity = w.direction * (-.95f);
		m.motor.velocity.y = -.55f;
		m.motor.grounded = false;
		begin(a, Phase::Drop, Action::Catch, .14f);
	}
	bool updateLedge(Scene& scene, Actor& a, Motor& m, float dt, bool pull, bool drop) {
		auto& w = a.activity;
		auto& body = m.motor;
		const auto& cfg = a.settings.Parkour;
		auto& feet = body.capsule.feet;
		const auto& world = scene.physics3d();
		m.wish = {};
		if (w.phase != Phase::Drop && ((drop && w.phase != Phase::PullUp) || !supportedRim(scene, a, m))) {
			letGo(a, m);
		}
		if (w.phase == Phase::LedgeCatch && pull && !drop) {
			w.pullPressed = true;
		}
		if (w.phase == Phase::Hang) {
			w.topClear = clearPullUp(scene, a, m);
			if (pull && w.topClear) {
				begin(a, Phase::PullUp, Action::Catch, cfg.PullEnd - cfg.GripTime);
			}
		}
		w.time += dt;
		const float t = std::min(1.f, w.time / w.length);
		w.gripWeight = 0;
		if (w.phase == Phase::Drop) {
			body.move(world, {}, false, dt);
			if (t >= 1) {
				finish(a);
			}
			return true;
		}
		body.velocity = {};
		body.grounded = false;
		m.heading += std::remainder(angle(w.direction) - m.heading, 360.f) * std::min(1.f, dt * 26.f);
		Vec target = w.endpoint;
		w.gripWeight = 1;
		if (w.phase == Phase::LedgeCatch) {
			target = Vec::Lerp(w.origin, w.endpoint, smooth(0, 1, t));
			w.gripWeight = smooth(.32f, .94f, t);
			if (t >= 1) {
				begin(a, Phase::Hang, Action::Catch, 1.f);
			}
		}
		else if (w.phase == Phase::PullUp) {
			// The captured hands move from overhead to hip level before the
			// feet cross the rim. Raise first so the capsule never cuts the corner.
			target.y = std::lerp(w.endpoint.y, w.landing.y, smooth(.02f, .55f, t));
			target = Vec::Lerp(target, w.landing, smooth(.56f, .90f, t));
			w.gripWeight = 1.f - smooth(.39f, .55f, t);
		}
		if (!PHYSICS::CHARACTER::clearPath(world, body.capsule, target, body.filter)) {
			letGo(a, m);
			w.gripWeight = 0;
			return true;
		}
		feet = target;
		w.gripLocal = facing(w.lip + Vec { 0, .035f, 0 } - feet, -m.heading);
		if (w.phase == Phase::PullUp && t >= 1) {
			body.grounded = true;
			finish(a);
		}
		return true;
	}
	void trackHand(Scene& scene, Actor& a) {
		auto& w = a.activity;
		if (a.guard() || a.context.expired() || w.ikSlots[0] == w.ikSlots[1]) {
			return;
		}
		w.handWeight = 0;
		if (w.phase == Phase::Use && w.station >= 0) {
			const auto& st = a.settings.Stations[w.station];
			if (!st.Handle.empty()) {
				if (auto handle = Resolve<TransformComponent>(scene, st.Handle)) {
					const float t = w.time / std::max(.001f, w.length);
					const bool door = st.Kind == Kind::Door;
					w.handTarget = handle->getWorldPosition() + st.Contact;
					w.handWeight = smooth(.11f, .29f, t) * (1 - smooth(door ? .36f : .54f, door ? .5f : .72f, t));
				}
			}
		}
		auto ctx = a.obj->getComponent<VariableContextComponent>();
		ctx->write(w.ikSlots[0], w.handTarget);
		ctx->write(w.ikSlots[1], w.leftHand ? w.handWeight : 0.f);
		ctx->write(w.ikSlots[2], w.leftHand ? 0.f : w.handWeight);
	}
	bool finishDowned(Scene& scene, Actor& a, Motor& m) {
		if (a.stamina < 20.f) {
			return false;
		}
		for (auto& o : scene.getObjects()) {
			auto g = o->getComponent<Actor>();
			if (!g || !g->guard() || !g->activity.physical || g->activity.rising || g->activity.finisher || g->activity.downTime < .24f
				|| !o->getIsActive()) {
				continue;
			}
			for (auto child : o->getChildren()) {
				auto rag = child->getComponent<RagdollComponent>();
				if (!rag || rag->state() != RagdollState::Simulated) {
					continue;
				}
				const Vec at = rag->pelvisPosition();
				Vec delta = at - m.motor.capsule.feet;
				if (std::abs(delta.y) > 1.25f) {
					continue;
				}
				delta.y = 0;
				if (delta.magnitude() > 1.62f || delta.dot(forward(m.heading)) < -.12f) {
					continue;
				}
				auto heading = angle(delta);
				Vec start = at - forward(heading) * .68f;
				start.y = m.motor.capsule.feet.y;
				if (!PHYSICS::CHARACTER::clearPath(scene.physics3d(), m.motor.capsule, start, m.motor.filter)) {
					continue;
				}
				a.stamina -= 20;
				a.cancelAttack();
				a.activity.partner = static_cast<int>(o->getID().getUniqueId());
				a.activity.warp.begin({ start, heading, {}, .32f, 1.f, 180.f });
				begin(a, Phase::Paired, Action::KickCan, 1.1f);
				g->activity.finisher = true;
				g->activity.downTime = 0;
				a.cooldown = 1.25f;
				return true;
			}
		}
		return false;
	}
	void applyFinisher(Scene& scene, Actor& a) {
		for (auto& o : scene.getObjects()) {
			if (static_cast<int>(o->getID().getUniqueId()) != a.activity.partner) {
				continue;
			}
			for (auto child : o->getChildren()) {
				auto rag = child->getComponent<RagdollComponent>();
				if (!rag || rag->state() != RagdollState::Simulated) {
					continue;
				}
				auto d = rag->pelvisPosition() - a.obj->tryGetTransform()->getWorldPosition();
				d.y = 0;
				if (d.magnitude() < 1.55f) {
					rag->applyImpulse(0, PHYSICS::CHARACTER::unit(d, {}) * 22.f + Vec { 0, -8, 0 }, rag->pelvisPosition());
					++a.hits;
					++a.activity.finishes;
				}
				return;
			}
		}
	}
	void align(Scene& scene, Actor& a, Motor& m, int station) {
		auto& w = a.activity;
		const auto& st = a.settings.Stations[station];
		Vec spot = st.Spot;
		float heading = st.Heading;
		const auto local = facing(m.motor.capsule.feet - point(scene, st), -heading);
		w.approachAngle = angle(local);
		w.otherFoot = a.hasPose && a.contactPoints[6].z > a.contactPoints[5].z;
		w.variant = Variant::Default;
		w.leftHand = false;
		w.fromSide = false;
		if (w.autoTraversal) {
			spot = w.approach;
			heading = angle(w.direction);
			if (w.shortThrow && (st.Kind == Kind::Mantle || st.Kind == Kind::Vault) && std::abs(w.obstacleHeight - 1.f) < .24f) {
				w.variant = Variant::Alternate;
			}
			else if (st.Kind == Kind::Hurdle && w.obstacleHeight < .91f && a.lastSpeed > .4f) {
				w.variant = a.lastSpeed > 2.5f ? (w.otherFoot ? Variant::AlternateSprint : Variant::AlternateRun)
											   : (w.otherFoot ? Variant::AlternateSecond : Variant::AlternateWalk);
			}
			else {
				if (a.lastSpeed > 2.5f) {
					w.variant = w.otherFoot ? Variant::RightSecond : Variant::Run;
				}
				else if (a.lastSpeed > .4f) {
					w.variant = w.otherFoot ? Variant::LeftSecond : Variant::Walk;
				}
				else if (w.otherFoot) {
					w.variant = Variant::Second;
				}
			}
		}
		else if (st.Kind == Kind::Bench || st.Kind == Kind::Chair) {
			const auto side = std::abs(w.approachAngle);
			if (side > 120) {
				w.variant = local.x < 0 ? (w.otherFoot ? Variant::Alternate : Variant::RearLeft)
										: (w.otherFoot ? Variant::AlternateSecond : Variant::RearRight);
			}
			else if (side > 48) {
				w.variant = local.x < 0 ? (w.otherFoot ? Variant::LeftSecond : Variant::Left) : (w.otherFoot ? Variant::RightSecond : Variant::Right);
			}
			else if (w.otherFoot) {
				w.variant = Variant::Second;
			}
			if (st.Kind == Kind::Bench) {
				spot.x += std::clamp(local.x, -.65f, .65f);
			}
		}
		else if (st.Kind >= Kind::Button && st.Kind <= Kind::Pickup && st.Kind != Kind::Door) {
			w.leftHand = w.alternate || local.x > .23f;
			w.fromSide = std::abs(local.x) > .67f;
			w.variant = w.fromSide ? (w.leftHand ? Variant::SideLeft : Variant::SideRight) : w.leftHand ? Variant::Left : Variant::Default;
			if (st.Kind == Kind::Button && w.shortThrow) {
				w.fromSide = false;
				w.leftHand = false;
				w.variant = Variant::Alternate;
			}
		}
		if (dynamic(st.Kind)) {
			auto body = prop(scene, st);
			if (!body || !body->body()) {
				return;
			}
			Vec center = body->body()->getPosition();
			center.y = m.motor.capsule.feet.y;
			Vec diff = center - m.motor.capsule.feet;
			if (diff.magnitude() > .05f) {
				heading = angle(diff);
			}
			spot = center - forward(heading) * (st.Kind == Kind::Pickup ? .40f : .70f);
		}
		if (w.fromSide) {
			heading += w.leftHand ? -90.f : 90.f;
		}
		spot.y = m.motor.capsule.feet.y;
		w.station = station;
		w.origin = m.motor.capsule.feet;
		w.endpoint = spot;
		a.blocking = false;
		w.phase = Phase::Approach;
		w.time = 0;
		const float distance = (spot - w.origin).magnitude();
		w.length = w.autoTraversal ? std::clamp(distance / std::max(2.f, a.lastSpeed), .10f, .32f) : .25f + distance * .26f;
		w.warp.begin({ spot, heading, {}, w.length, 1.9f, 180.f });
		a.cancelAttack();
		a.crouched = false;
		if (w.autoTraversal) {
			const auto action = st.Kind == Kind::Hurdle ? Action::Hurdle
				: st.Kind == Kind::Vault				? Action::Vault
				: st.Kind == Kind::Mantle				? Action::Mantle
														: Action::ClimbWall;
			// The vault set only has one lead foot at each pace.
			if (st.Kind == Kind::Vault && w.variant != Variant::Alternate) {
				w.variant = a.lastSpeed > 2.5f ? Variant::Run : a.lastSpeed > .4f ? Variant::LeftSecond : Variant::Default;
			}
			a.play(action, w.length + a.clipDuration(action));
			if (a.playing >= 0 && a.settings.Clips[a.playing].TraversalEnd > 0) {
				return;
			}
			const auto variant = w.variant;
			const float h = w.obstacleHeight;
			const auto pace = a.relaxed ? 0 : a.lastSpeed > 2.5f ? 2 : a.lastSpeed > .4f ? 1 : 0;
			if (st.Kind == Kind::Climb) {
				a.play(Action::Climb, w.length);
			}
			else {
				constexpr std::array hurdleLow { Variant::Low, Variant::Walk, Variant::Run };
				constexpr std::array hurdleMiddle { Variant::Idle, Variant::AlternateWalk, Variant::AlternateRun };
				constexpr std::array hurdleHigh { Variant::Alternate, Variant::Sprint, Variant::AlternateSprint };
				constexpr std::array mantleLow { Variant::AlternateLow, Variant::Left, Variant::LeftSecond };
				constexpr std::array mantleMiddle { Variant::AlternateIdle, Variant::Right, Variant::RightSecond };
				if (st.Kind == Kind::Hurdle) {
					w.variant = (h < .8f ? hurdleLow : h < 1.08f ? hurdleMiddle : hurdleHigh)[pace];
				}
				else if (st.Kind == Kind::Vault) {
					w.variant = h < .8f ? Variant::SideLeft : h < 1.08f ? Variant::Back : Variant::SideRight;
				}
				else {
					w.variant = (h < .9f ? mantleLow : mantleMiddle)[pace];
				}
				a.play(Action::Catch, w.length);
			}
			w.variant = variant;
		}
		else {
			a.play(Action::None, 0);
		}
	}
	void perform(Actor& a) {
		auto& w = a.activity;
		const auto& st = a.settings.Stations[w.station];
		w.origin = w.endpoint;
		w.endpoint = w.autoTraversal ? w.landing : st.End;
		if (w.autoTraversal && a.playing >= 0 && a.settings.Clips[a.playing].TraversalEnd > 0) {
			w.phase = Phase::Use;
			w.time = std::max(0.f, w.time - w.length);
			w.length = a.duration - w.length;
			w.applied = false;
			return;
		}
		switch (st.Kind) {
		case Kind::Chair:
			if (w.variant != Variant::Default && w.variant != Variant::Second) {
				begin(a, Phase::Use, Action::BenchIn, 2.23f);
			}
			else {
				begin(a, Phase::Use, Action::SitDown);
			}
			break;
		case Kind::Bench:
			begin(a, Phase::Use, Action::BenchIn, 2.23f);
			break;
		case Kind::Button:
			begin(a, Phase::Use, Action::Button);
			break;
		case Kind::Lever:
			begin(a, Phase::Use, Action::Lever);
			break;
		case Kind::Keypad:
			begin(a, Phase::Use, Action::Keypad);
			break;
		case Kind::Door:
			begin(a, Phase::Use, Action::Door);
			break;
		case Kind::Can:
			begin(a, Phase::Use, Action::KickCan);
			break;
		case Kind::Pickup:
			begin(a, Phase::Use, Action::PickUp);
			break;
		case Kind::Vault:
			begin(a, Phase::Use, Action::Vault);
			break;
		case Kind::Mantle:
			begin(a, Phase::Use, Action::Mantle);
			break;
		case Kind::Hurdle:
			begin(a, Phase::Use, Action::Hurdle);
			break;
		case Kind::Climb:
			begin(a, Phase::Use, Action::ClimbWall);
			break;
		}
	}
	void switchProp(Scene& scene, const ArenaStation& st, float value) {
		auto t = Resolve<TransformComponent>(scene, st.Target);
		if (!t) {
			return;
		}
		if (st.Kind == Kind::Door) {
			t->setLocalRotationDeg({ 0, 95 * value, 0 });
		}
		else if (st.Kind == Kind::Lever) {
			t->setLocalRotationDeg({ -30.f + 65.f * value, 0, 0 });
		}
		else {
			t->setLocalPosition(st.End + Vec { 0, value * .42f, 0 });
		}
	}
	void hold(Scene& scene, Actor& a, Motor& m) {
		auto& w = a.activity;
		auto p = prop(scene, a.settings.Stations[w.carried]);
		if (!p || !p->body()) {
			w.carried = -1;
			finish(a);
			return;
		}
		Vec hand = a.hasPose ? a.contactPoints[w.leftHand ? 3 : 4] : Vec { -.28f, .85f, .13f };
		w.carryPoint = m.motor.capsule.feet + facing(hand + Vec { 0, -.045f, .08f }, m.heading);
		if (w.carryPoint.y < .11f) {
			w.carryPoint.y = .11f;
		}
		auto& world = scene.physics3d();
		world.teleport(p->simulationId(), w.carryPoint, MATH::QuaternionF::Identity);
		world.setVelocity(p->simulationId(), {});
	}
	void launch(Scene& scene, Actor& a, Motor& m) {
		auto& w = a.activity;
		auto p = prop(scene, a.settings.Stations[w.carried]);
		if (p && p->body()) {
			const Vec front = forward(m.heading);
			const bool longThrow = a.action == Action::ThrowFar;
			const bool drop = a.action == Action::Drop;
			const Vec at = m.motor.capsule.feet + front * (drop ? .55f : .73f) + Vec { 0, drop ? .68f : longThrow ? 1.28f : .92f, 0 };
			scene.physics3d().teleport(p->simulationId(), at, MATH::QuaternionF::Identity);
			scene.physics3d().setVelocity(p->simulationId(),
				front
						* (drop				? 1.f
								: longThrow ? 9.5f
											: 4.f)
					+ Vec { 0,
					drop			? .2f
						: longThrow ? 4.4f
									: 2.6f,
					0 },
				{ 4, 2, 0 });
			w.thrown = w.carried;
			w.lastProjectile = at;
			w.throwTime = drop ? 0.f : 1.65f;
		}
		w.carried = -1;
	}
	void interact(Scene& scene, Actor& a, Motor& m, float t) {
		auto& w = a.activity;
		if (w.station < 0) {
			return;
		}
		const auto& st = a.settings.Stations[w.station];
		const auto kind = st.Kind;
		if (kind >= Kind::Button && kind <= Kind::Door) {
			float f = smooth(.28f, .53f, t);
			if (kind == Kind::Door) {
				switchProp(scene, st, f * (1 - smooth(.83f, 1, t)));
				m.motor.capsule.feet = MATH::Vector3f::Lerp(w.origin, w.endpoint, smooth(.44f, .94f, t));
			}
			else {
				switchProp(scene, st, w.switches[w.station] ? 1 - f : f);
				if (t >= 1) {
					w.switches[w.station] = !w.switches[w.station];
				}
			}
		}
		if (kind == Kind::Pickup && t >= .39f) {
			w.carried = w.station;
		}
		if (kind == Kind::Can && t >= .48f && !w.applied) {
			auto p = prop(scene, st);
			if (p && p->body()) {
				scene.physics3d().setVelocity(p->simulationId(), forward(m.heading) * 5.8f + Vec { 0, 3, 0 }, { 6, 4, 1 });
			}
			w.applied = true;
		}
		if (kind >= Kind::Hurdle) {
			const auto& path = st.Path;
			auto next = std::lower_bound(path.begin() + 1, path.end(), t, [](const ArenaWaypoint& key, float phase) { return key.Phase < phase; });
			const auto& previous = *(next - 1);
			const float blend = (t - previous.Phase) / (next->Phase - previous.Phase);
			const float progress = std::lerp(previous.Progress, next->Progress, blend);
			Vec p = Vec::Lerp(w.origin, w.endpoint, progress);
			const float lift = std::lerp(previous.Height, next->Height, blend);
			const bool over = kind == Kind::Vault || kind == Kind::Hurdle;
			const float scale = w.obstacleHeight / (kind == Kind::Climb ? 2.f : 1.f);
			p.y = w.origin.y + lift * scale + (over ? (w.endpoint.y - w.origin.y) * smooth(.44f, .68f, t) : 0.f);
			m.motor.capsule.feet = p;
		}
	}
	void warpPair(Actor& a, Motor& m, Vec spot, float heading, Action action, float length) {
		a.cancelAttack();
		a.blocking = false;
		a.activity.warp.begin({ spot, heading, {}, .30f, 1.7f, 180.f });
		begin(a, Phase::Paired, action, length);
		m.motor.velocity = {};
	}
	bool grapple(Scene& scene, Actor& a, Motor& m) {
		const bool running = m.sprint || a.activity.alternate;
		float best = running ? 2.4f : 1.32f;
		Actor* victim = nullptr;
		Motor* target = nullptr;
		for (auto& object : scene.getObjects()) {
			auto g = object->getComponent<Actor>();
			if (!g || !g->guard() || !object->getIsActive() || g->health <= 0 || g->immunity > 0 || g->activity.phase != Phase::Free) {
				continue;
			}
			auto motor = object->getComponent<Motor>();
			if (!motor) {
				continue;
			}
			const auto delta = motor->motor.capsule.feet - m.motor.capsule.feet;
			const float d = delta.magnitude();
			if (d > .15f && d < best && delta.dot(forward(m.heading)) > d * .4f) {
				victim = g.get();
				target = motor.get();
				best = d;
			}
		}
		if (!victim || a.stamina < 35.f) {
			return false;
		}
		Vec toward = target->motor.capsule.feet - m.motor.capsule.feet;
		float heading = angle(toward);
		float relative = std::remainder(heading - target->heading, 360.f);
		Action attack = Action::ThrowFront;
		Action response = Action::ThrowTarget;
		float offset = 180;
		if (running) {
			attack = Action::Tackle;
			response = Action::TackleTarget;
			const bool second = a.hasPose && a.contactPoints[6].z > a.contactPoints[5].z;
			auto variant = second ? Variant::Second : Variant::Default;
			if (std::abs(relative) < 45) {
				offset = 0;
				variant = second ? Variant::BackSecond : Variant::Back;
			}
			else if (std::abs(relative) < 135) {
				offset = relative < 0 ? 90 : -90;
				if (relative < 0) {
					variant = second ? Variant::LeftSecond : Variant::Left;
				}
				else {
					variant = second ? Variant::RightSecond : Variant::Right;
				}
			}
			a.activity.variant = victim->activity.variant = variant;
		}
		else if (std::abs(relative) < 45) {
			attack = Action::GrappleBack;
			response = Action::BackTarget;
			offset = 0;
		}
		else if (std::abs(relative) < 135) {
			attack = relative < 0 ? Action::GrappleLeft : Action::GrappleRight;
			response = relative < 0 ? Action::LeftTarget : Action::RightTarget;
			offset = relative < 0 ? 90 : -90;
		}
		auto end = target->motor.capsule.feet;
		auto start = end - forward(heading) * .79f;
		if (!PHYSICS::CHARACTER::clearPath(scene.physics3d(), m.motor.capsule, start, m.motor.filter)) {
			return false;
		}
		if (!running && a.lastSpeed > .35f) {
			const auto variant = a.lastSpeed < 2.65f ? Variant::Walk : Variant::Run;
			a.activity.variant = victim->activity.variant = variant;
		}
		a.stamina -= 35;
		++a.strikes;
		++a.hits;
		warpPair(a, m, start, heading, attack, 1.55f);
		warpPair(*victim, *target, end, heading + offset, response, 1.55f);
		a.activity.partner = static_cast<int>(target->obj->getID().getUniqueId());
		victim->activity.partner = static_cast<int>(m.obj->getID().getUniqueId());
		a.immunity = 1.55f;
		a.cooldown = 1.95f;
		victim->health = 0;
		victim->stun = 2.52f;
		victim->immunity = 3.4f;
		return true;
	}
	void evade(Actor& a, Motor& m) {
		auto& w = a.activity;
		Vec wish = m.wish.magnitude() > .1f ? m.wish : forward(m.heading) * -1.f;
		const bool longer = w.alternate;
		const int count = longer ? 4 : 8;
		float deg = 360.f / count;
		int dir = (static_cast<int>(std::round(std::remainder(m.heading - angle(wish), 360.f) / deg)) + count) % count;
		constexpr std::array small { Action::DodgeF, Action::DodgeFR, Action::DodgeR, Action::DodgeBR, Action::DodgeB, Action::DodgeBL,
			Action::DodgeL, Action::DodgeFL };
		constexpr std::array large { Action::LongF, Action::LongR, Action::LongB, Action::LongL };
		a.cancelAttack();
		a.blocking = false;
		a.stamina -= longer ? 23 : 15;
		++w.evasions;
		w.dodge = .65f;
		w.direction = forward(m.heading - dir * deg);
		w.origin = m.motor.capsule.feet;
		w.endpoint = w.origin + w.direction * (longer ? 1.f : .6f);
		begin(a, Phase::Step, longer ? large[dir] : small[dir], longer ? .46f : .34f);
	}
	void projectile(Scene& scene, Actor& a, float dt) {
		auto& w = a.activity;
		if (w.thrown < 0 || w.throwTime <= 0) {
			return;
		}
		w.throwTime -= dt;
		auto body = prop(scene, a.settings.Stations[w.thrown]);
		if (!body || !body->body()) {
			return;
		}
		auto p = body->body()->getPosition();
		Vec travel = p - w.lastProjectile;
		if (body->body()->getVelocity().magnitude() > 2.f) {
			for (auto& obj : scene.getObjects()) {
				auto guard = obj->getComponent<Actor>();
				if (!guard || !guard->guard() || guard->health <= 0 || guard->immunity > 0 || !obj->getIsActive()) {
					continue;
				}
				auto motor = obj->getComponent<Motor>();
				if (!motor) {
					continue;
				}
				Vec feet = motor->motor.capsule.feet;
				Vec center = feet + Vec { 0, std::clamp(p.y - feet.y, .32f, 1.55f), 0 };
				float fraction = std::clamp((center - w.lastProjectile).dot(travel) / std::max(.0001f, travel.squareMagnitude()), 0.f, 1.f);
				if ((center - w.lastProjectile - travel * fraction).magnitude() > .44f) {
					continue;
				}
				guard->cancelAttack();
				guard->health = std::max(0, guard->health - 2);
				guard->stun = guard->health ? .42f : 2.45f;
				guard->immunity = guard->health ? .5f : 3.3f;
				guard->play(guard->health ? Action::HardLeft : Action::Knockdown, guard->health ? .65f : 1.55f);
				motor->motor.velocity += body->body()->getVelocity() * .23f;
				ArenaInteractionSystem::react(*motor, p.y - feet.y > 1.28f ? 2 : 1, 3.f);
				++a.hits;
				w.throwTime = 0;
				scene.physics3d().setVelocity(body->simulationId(), body->body()->getVelocity() * -.22f);
				break;
			}
		}
		w.lastProjectile = p;
	}
}
void ArenaInteractionSystem::reset(Scene& scene, Motor& motor) {
	auto a = motor.obj->getComponent<Actor>();
	if (!a || a->guard()) {
		return;
	}
	if (a->activity.atLedge() || a->activity.phase == Phase::Slide) {
		finish(*a);
	}
	a->activity.gripHeld = false;
	a->activity.gripCooldown = a->activity.gripBuffer = 0;
	for (const auto& st : a->settings.Stations) {
		if (dynamic(st.Kind)) {
			auto body = prop(scene, st);
			if (body && body->body()) {
				scene.physics3d().teleport(body->simulationId(), st.End, MATH::QuaternionF::Identity);
				scene.physics3d().setVelocity(body->simulationId(), {});
			}
		}
		else if (st.Kind >= Kind::Button && st.Kind <= Kind::Door) {
			switchProp(scene, st, 0);
		}
	}
}
void ArenaInteractionSystem::react(Motor& motor, int segment, float strength) {
	for (auto child : motor.obj->getChildren()) {
		auto rag = child->getComponent<RagdollComponent>();
		if (!rag
			|| (rag->state() != RagdollState::Active && !(rag->state() == RagdollState::Animated && rag->settings.ActiveSecondsAfterImpulse > 0))) {
			continue;
		}
		auto v = motor.motor.velocity;
		Vec dir = PHYSICS::CHARACTER::unit(Vec { v.x, 0, v.z }, forward(motor.heading) * -1.f);
		Vec at = motor.motor.capsule.feet + Vec { 0, segment == 2 ? 1.54f : segment == 0 ? .88f : 1.2f, 0 };
		rag->applyImpulse(segment, dir * strength, at);
	}
}
void ArenaInteractionSystem::tactics(Scene& scene, Actor& a, Motor& m, float dt) {
	auto& w = a.activity;
	updateGaze(scene, a, m);
	w.retreat = std::max(0.f, w.retreat - dt);
	w.impactCooldown = std::max(0.f, w.impactCooldown - dt);
	w.shoveTime = std::max(0.f, w.shoveTime - dt);
	if (w.phase == Phase::Free && a.health > 0 && w.impactCooldown <= 0 && m.motor.grounded) {
		const auto v = w.shoveTime > 0 ? w.shove : m.motor.velocity;
		Vec horizontal { v.x, 0, v.z };
		if (horizontal.magnitude() > (w.shoveTime > 0 ? 1.6f : 4.6f)) {
			const auto hit = PHYSICS::CHARACTER::sweep(scene.physics3d(), m.motor.capsule, horizontal * std::min(.055f, dt * 1.6f), m.motor.filter);
			if (hit && std::abs(hit.normal.y) < .45f && horizontal.dot(hit.normal) < -1.55f) {
				++w.wallHits;
				w.impactCooldown = .84f;
				w.shoveTime = 0;
				a.cancelAttack();
				a.stun = .34f;
				a.play(hit.normal.dot(forward(m.heading + 90)) > 0 ? Action::HardLeft : Action::HardRight, .49f);
				m.motor.velocity = hit.normal * 1.8f;
				react(m, 1, std::min(9.f, horizontal.magnitude() * 1.6f));
			}
		}
	}
	if (a.inside != w.wasInside) {
		if (w.phase == Phase::Free && a.stun <= 0 && a.attackTime <= 0 && !a.crouched) {
			if (a.inside && a.guard() && a.settings.Offset.x < 0) {
				a.play(Action::Alert, .54f);
			}
			else {
				a.play(a.inside ? Action::EnterGuard : Action::LeaveGuard, a.inside ? .38f : .54f);
			}
		}
		w.wasInside = a.inside;
		w.idle = 0;
	}
	if (w.phase != Phase::Free || a.attackTime > 0 || a.stun > 0 || a.inside || !m.motor.grounded || a.lastSpeed > .15f || a.attention.aiming
		|| a.attention.expression >= 0) {
		w.idle = 0;
		return;
	}
	w.idle += dt;
	if (w.idle > 5.f && a.playing < 0) {
		constexpr std::array idles { Action::IdleA, Action::IdleB, Action::IdleC, Action::IdleD, Action::IdleE };
		if (!a.crouched && a.health > 2 && w.variation % 4 != 3 && a.express(ArenaLayer::Break, w.variation - w.variation / 4)) {
			++w.variation;
			return;
		}
		auto pick = idles[w.variation++ % idles.size()];
		w.variant = a.crouched ? Variant::Low : Variant::Default;
		a.play(a.health <= 2 ? Action::Injured : pick, 0);
		w.variant = Variant::Default;
		w.idle = 0;
	}
}
bool ArenaInteractionSystem::drive(Scene& scene, Motor& m, float dt) {
	auto actor = m.obj->getComponent<Actor>();
	if (!actor || !actor->worldEnabled) {
		return false;
	}
	auto& a = *actor;
	auto& w = a.activity;
	const bool use = std::exchange(w.use, false);
	const bool pull = std::exchange(w.pullPressed, false);
	const bool drop = std::exchange(w.dropPressed, false);
	w.gripCooldown = std::max(0.f, w.gripCooldown - dt);
	w.gripBuffer = std::max(0.f, w.gripBuffer - dt);
	const bool dodge = std::exchange(w.dodgePressed, false);
	const bool slide = std::exchange(w.slidePressed, false);
	const bool grab = std::exchange(w.grapple, false);
	const bool cancel = std::exchange(w.abort, false);
	const bool release = std::exchange(w.release, false);
	w.dodge = std::max(0.f, w.dodge - dt);
	w.counter = std::max(0.f, w.counter - dt);
	projectile(scene, a, dt);
	trackHand(scene, a);
	if (a.guard() && dodge && a.inside && a.stun <= 0 && w.phase == Phase::Free && a.attackTime <= 0 && w.dodge <= 0 && a.stamina >= 15) {
		m.wish = forward(m.heading + (a.settings.Offset.x < 0 ? -90.f : 90.f));
		evade(a, m);
		w.counter = .93f;
	}
	if (w.atLedge() && a.stun <= 0) {
		return updateLedge(scene, a, m, dt, pull || use, drop);
	}
	if (w.phase == Phase::Free && !a.guard()) {
		if (!m.motor.grounded && use) {
			w.gripBuffer = .25f;
		}
		if (!m.motor.grounded && (w.gripHeld || w.gripBuffer > 0) && w.gripCooldown <= 0 && a.health > 0 && a.stun <= 0 && a.attackTime <= 0
			&& !a.settings.Stations.empty() && catchLedge(scene, a, m)) {
			return updateLedge(scene, a, m, dt, false, false);
		}
		w.autoTraversal = false;
		w.nearest = nearestStation(scene, a, m.motor.capsule.feet);
		if (w.nearest < 0 && !a.settings.Stations.empty() && m.motor.grounded) {
			w.nearest = obstacle(scene, a, m, m.wish.magnitude() > .3f ? m.wish : forward(m.heading));
		}
		if (m.motor.grounded && a.attackTime <= 0 && a.stun <= 0) {
			if ((use || (m.jump && w.autoTraversal)) && w.nearest >= 0) {
				align(scene, a, m, w.nearest);
			}
			else if (use && !m.jump && !a.inside) {
				a.play(w.alternate ? Action::Climb : Action::Catch, 0);
			}
			else if (grab && a.inside && a.cooldown <= 0) {
				if (!finishDowned(scene, a, m)) {
					grapple(scene, a, m);
				}
			}
			else if (dodge && w.dodge <= 0 && a.stamina >= (w.alternate ? 23.f : 15.f)) {
				evade(a, m);
			}
			else if (slide && m.wish.magnitude() > 1 && a.stamina >= 18 && a.settings.Parkour.SlideHeight >= 2 * m.motor.capsule.radius) {
				a.stamina -= 18;
				w.direction = forward(angle(m.wish));
				w.slideTime = 0;
				w.slideCovered = false;
				w.slideExitWish = m.wish;
				w.lowSlide = a.crouched;
				w.otherFoot = a.hasPose && a.contactPoints[6].z > a.contactPoints[5].z;
				const bool sprint = a.relaxed && a.lastSpeed > 4.8f;
				w.variant = w.lowSlide
					? (sprint ? (w.otherFoot ? Variant::AlternateSprintSecond : Variant::AlternateSprint)
							  : (w.otherFoot ? Variant::AlternateSecond : Variant::Alternate))
					: (sprint ? (w.otherFoot ? Variant::SprintSecond : Variant::Sprint) : (w.otherFoot ? Variant::Second : Variant::Default));
				a.crouched = false;
				if (!a.relaxed && !w.lowSlide && a.lastSpeed > 4.8f) {
					w.variant = Variant::Transition;
				}
				begin(a, Phase::Slide, Action::SlideIn, .42f);
			}
		}
	}
	if (w.phase == Phase::Free) {
		if (a.playing >= 0 && a.action >= Action::IdleA && a.action <= Action::Shrug && (m.wish.magnitude() > .1f || m.jump)) {
			a.play(Action::None, 0);
		}
		if (a.attackTime > 0) {
			if (a.attacking == Action::MovingLeft || a.attacking == Action::MovingRight || a.attacking == Action::FirstPunch) {
				m.wish = forward(m.heading) * (a.windup > 0 ? 1.85f : .22f);
			}
			else {
				m.wish = {};
			}
			m.jump = false;
		}
		return false;
	}
	if (a.stun > 0 && w.phase != Phase::Paired && w.phase != Phase::Rest) {
		if (w.phase == Phase::Slide && PHYSICS::CHARACTER::overlaps(scene.physics3d(), m.motor.capsule, m.motor.filter)) {
			m.motor.capsule.height = std::min(m.motor.capsule.height, a.settings.Parkour.SlideHeight);
			m.wish = {};
			m.motor.velocity = {};
			if (a.action != Action::SlideHold) {
				w.variant = w.lowSlide ? Variant::Alternate : Variant::Default;
				begin(a, Phase::Slide, Action::SlideHold, .36f);
			}
			return true;
		}
		const Action hit = a.action;
		const float duration = a.duration;
		if (w.carried >= 0) {
			a.play(Action::Drop, 0);
			launch(scene, a, m);
		}
		finish(a);
		a.play(hit, duration);
		return false;
	}
	if (w.carried >= 0) {
		hold(scene, a, m);
	}
	if (w.phase == Phase::Carry) {
		if (w.variant == Variant::Second || w.variant == Variant::AlternateSecond) {
			const bool nearThrow = w.variant == Variant::Second;
			w.variant = Variant::Second;
			begin(a, Phase::Throw, nearThrow ? Action::ThrowNear : Action::ThrowFar, 1.f);
		}
		else if (use) {
			w.variant = w.leftHand ? Variant::Left : Variant::Default;
			begin(a, Phase::Throw, Action::Drop, .66f);
		}
		else if (w.throwHeld) {
			begin(a, Phase::Aiming, Action::ThrowStart, .40f);
		}
		else {
			return false;
		}
	}
	if (w.phase == Phase::Seated && use) {
		w.exitMoving = w.moving;
		w.variant = w.exitMoving ? (w.shortThrow ? Variant::Walk : Variant::Run) : Variant::Default;
		w.direction = PHYSICS::CHARACTER::unit(w.exitWish, forward(m.heading));
		begin(a, Phase::Use, a.action == Action::Seated && !w.exitMoving ? Action::StandUp : Action::BenchOut, w.exitMoving ? 1.38f : 0.f);
	}
	if (w.phase == Phase::Aiming) {
		m.heading = m.desiredHeading;
		if (cancel) {
			begin(a, Phase::Throw, Action::ThrowCancel, .46f);
		}
		else if (release || !w.throwHeld) {
			begin(a, Phase::Throw, w.shortThrow ? Action::ThrowNear : Action::ThrowFar, .96f);
		}
	}
	w.time += dt;
	const float t = std::min(1.f, w.time / std::max(.001f, w.length));
	m.wish = {};
	m.motor.velocity = {};
	if (w.phase == Phase::Approach || w.phase == Phase::Paired) {
		if (w.phase == Phase::Paired && a.action == Action::KickCan && t >= .48f && !w.applied) {
			w.applied = true;
			applyFinisher(scene, a);
		}
		auto correction = w.warp.advance(m.motor.capsule.feet, m.heading, {}, dt);
		m.motor.capsule.feet += correction.translation;
		m.heading = correction.headingDegrees;
		if (t >= 1) {
			if (w.phase == Phase::Approach) {
				perform(a);
				// Consume the remainder of this tick in the obstacle window.
				if (w.autoTraversal && w.phase == Phase::Use && w.time > 0) {
					interact(scene, a, m, std::min(1.f, w.time / w.length));
				}
			}
			else {
				finish(a);
			}
		}
	}
	else if (w.phase == Phase::Use) {
		interact(scene, a, m, t);
		if (w.exitMoving && t > .65f) {
			auto speed = (w.variant == Variant::Walk ? 1.5f : 3.55f) * smooth(.65f, 1.f, t);
			m.heading += std::remainder(angle(w.direction) - m.heading, 360.f) * std::min(1.f, dt * 10);
			const auto end = m.motor.capsule.feet + w.direction * (speed * dt);
			if (PHYSICS::CHARACTER::clearPath(scene.physics3d(), m.motor.capsule, end, m.motor.filter)) {
				m.motor.capsule.feet = end;
				if (t >= 1) {
					m.motor.velocity = w.direction * speed;
				}
			}
		}
		if (t >= 1) {
			if (a.action == Action::SitDown || a.action == Action::BenchIn) {
				begin(a, Phase::Seated, a.settings.Stations[w.station].Kind == Kind::Chair ? Action::Seated : Action::BenchIdle);
			}
			else {
				finish(a);
			}
		}
	}
	else if (w.phase == Phase::Throw) {
		if (t >= (w.variant == Variant::Second ? .44f : .27f) && w.carried >= 0 && a.action != Action::ThrowCancel) {
			launch(scene, a, m);
		}
		if (t >= 1) {
			finish(a);
		}
	}
	else if (w.phase == Phase::Aiming && a.action == Action::ThrowStart && t >= 1) {
		begin(a, Phase::Aiming, Action::ThrowIdle);
	}
	else if (w.phase == Phase::Step || w.phase == Phase::Slide) {
		const bool sliding = w.phase == Phase::Slide;
		w.slideTime += dt;
		auto& body = m.motor;
		const auto& world = scene.physics3d();
		// The collider supplies the standing capsule at the beginning of every tick.
		auto standing = body.capsule;
		Vec target = Vec::Lerp(w.origin, w.endpoint, smooth(0, 1, t));
		if (sliding) {
			const bool low = (a.action == Action::SlideIn && w.time >= .13f) || a.action == Action::SlideHold;
			if (low) {
				body.capsule.height = std::min(standing.height, a.settings.Parkour.SlideHeight);
			}
			const bool reverse = w.slideCovered && w.slideExitWish.dot(w.direction) < -.2f;
			const float speed = reverse ? -2.15f : std::max(w.slideCovered ? 2.35f : .6f, 5.8f - w.slideTime * 3.4f);
			target = body.capsule.feet + w.direction * (dt * speed);
		}
		if (!PHYSICS::CHARACTER::clearPath(world, body.capsule, target, body.filter)) {
			if (sliding && a.action == Action::SlideIn && w.time < .13f) {
				// Finish ducking at the threshold if the player triggered the slide late.
				auto low = standing;
				low.height = std::min(low.height, a.settings.Parkour.SlideHeight);
				if (PHYSICS::CHARACTER::clearPath(world, low, target, body.filter)) {
					return true;
				}
			}
			if (sliding && PHYSICS::CHARACTER::overlaps(world, standing, body.filter)) {
				w.slideCovered = true;
				if (a.action != Action::SlideHold) {
					w.variant = w.lowSlide ? Variant::Alternate : Variant::Default;
					begin(a, Phase::Slide, Action::SlideHold, .36f);
				}
				return true;
			}
			body.capsule = standing;
			finish(a);
		}
		else {
			body.capsule.feet = target;
			if (sliding) {
				standing.feet = target;
				const bool wasCovered = w.slideCovered;
				w.slideCovered = PHYSICS::CHARACTER::overlaps(world, standing, body.filter);
				if (wasCovered && !w.slideCovered && w.slideExitWish.dot(w.direction) < -.2f) {
					// Carry the exit momentum away from the roof during recovery.
					w.direction = w.direction * (-1.f);
				}
			}
			if (t >= 1) {
				if (sliding && a.action == Action::SlideIn) {
					w.variant = w.lowSlide ? Variant::Alternate : Variant::Default;
					begin(a, Phase::Slide, Action::SlideHold, .36f);
				}
				else if (sliding && a.action == Action::SlideHold) {
					if (w.slideCovered) {
						return true;
					}
					body.capsule = standing;
					if (w.slideTransition && a.relaxed) {
						w.slideTransition = false;
						w.variant = w.lowSlide ? Variant::Transition : Variant::Second;
						w.lowSlide = !w.lowSlide;
						begin(a, Phase::Slide, Action::SlideHold, .46f);
						return true;
					}
					a.crouched = !w.moving && !w.alternate;
					if (!w.moving) {
						w.variant = w.lowSlide ? (a.crouched ? Variant::AlternateLow : Variant::AlternateIdle)
											   : (a.crouched ? Variant::Low : Variant::Idle);
					}
					else if (w.alternate && a.relaxed) {
						w.variant = w.lowSlide ? Variant::AlternateSprint : Variant::Sprint;
					}
					else {
						w.variant = w.lowSlide ? Variant::Alternate : Variant::Default;
					}
					begin(a, Phase::Slide, a.crouched ? Action::SlideCrouch : w.shortThrow ? Action::SlideWalk : Action::SlideOut, .64f);
				}
				else {
					finish(a);
				}
			}
		}
	}
	// Rest ends on the health timer in ArenaCombatSystem, which also returns the guard to its post.
	return true;
}
}
#endif
