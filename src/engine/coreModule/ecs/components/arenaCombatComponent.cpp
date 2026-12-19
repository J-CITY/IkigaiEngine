#include "arenaCombatComponent.h"
#if USE_AI && USE_PHYSICS_3D
#include "characterMotorComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/scene.h"
#include "skeletalModule/animationBlend.h"
#include "skeletalModule/animationCodec.h"
#include "skeletalModule/animationTransform.h"
#include "skeletalModule/characterAnimation.h"
#include "skeletalModule/poseIK.h"

namespace IKIGAI::ECS {
namespace {
	// Normalized center of the change in each action family. These windows
	// apply only to timed overlays. The animation browser plays the full take.
	float overlayCenter(ArenaAction action, ArenaVariant variant) {
		using Action = ArenaAction;
		switch (action) {
		case Action::Roll:
			return .44f;
		case Action::Across:
			return .23f;
		case Action::Cliff:
			return variant == ArenaVariant::Low ? 0.f : .32f;
		case Action::Stumble:
			return variant == ArenaVariant::Idle || variant == ArenaVariant::Low ? 0.f : .40f;
		case Action::ToCrouch:
		case Action::Stand:
			return 0.f;
		default:
			return .5f;
		}
	}
	struct ArenaSample final : SKELETON::AnimSample {
		using SKELETON::AnimSample::AnimSample;
		float approachStart = 0;
	};
}
ArenaCombatComponent::ArenaCombatComponent(UTILS::Ref<Object> owner)
	: ComponentBase(owner) {
	__NAME__ = "ArenaCombatComponent";
	settings.Type = GetType<ArenaCombatComponent>();
}
ArenaCombatComponent::ArenaCombatComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& data)
	: ArenaCombatComponent(owner) {
	settings = static_cast<const Descriptor&>(data);
	const auto& cfg = settings;
	const auto& parkour = cfg.Parkour;
	if (!(parkour.SlideHeight > 0 && parkour.SlideHeight <= 1.5f && parkour.GripHeight >= 1.4f && parkour.GripHeight <= 2.f
			&& parkour.GripReach >= .35f && parkour.GripReach <= 1.1f && parkour.GripHalfWidth > 0 && parkour.GripHalfWidth < .5f
			&& parkour.TopInset >= .35f && parkour.TopInset <= 1.f && parkour.GripTime > .2f && parkour.PullEnd > parkour.GripTime + .5f
			&& parkour.PullEnd < 6.f)) {
		throw std::invalid_argument("Invalid arena parkour settings");
	}
	if (!(cfg.Reach > .1f && cfg.Reach <= 5 && cfg.Windup > 0 && cfg.Cooldown > cfg.Windup && cfg.Cooldown <= 15 && cfg.Health > 0
			&& cfg.Health <= 1000 && std::isfinite(cfg.Offset.squareMagnitude() + cfg.Center.squareMagnitude() + cfg.Extent.squareMagnitude())
			&& (guard() || (cfg.Extent.x > 0 && cfg.Extent.y > 0 && cfg.Extent.z > 0)))) {
		throw std::invalid_argument("Invalid arena combat configuration");
	}
	for (auto& grid : aimGrid) {
		grid.fill(-1);
	}
	for (size_t i = 0; i < cfg.Clips.size(); ++i) {
		const auto& clip = cfg.Clips[i];
		const auto layer = clip.Layer;
		if (layer == ArenaLayer::None) {
			continue;
		}
		if (layer >= ArenaLayer::Count || clip.Action != ArenaAction::None || clip.Seconds <= 0) {
			throw std::invalid_argument("Invalid arena overlay: " + clip.Name);
		}
		if (layer == ArenaLayer::Aim) {
			if (clip.Yaw < -135 || clip.Yaw > 135 || clip.Yaw % 45 || clip.Pitch < -90 || clip.Pitch > 90 || clip.Pitch % 90) {
				throw std::invalid_argument("Invalid aim grid angles");
			}
			auto& cell = aimGrid[clip.Low][(clip.Pitch / 90 + 1) * 7 + clip.Yaw / 45 + 3];
			if (cell >= 0) {
				throw std::invalid_argument("Duplicate aim cell");
			}
			cell = static_cast<int>(i);
		}
		if (layer == ArenaLayer::Turn && (clip.Yaw == 0 || clip.Yaw < -180 || clip.Yaw > 180)) {
			throw std::invalid_argument("Invalid turn angle");
		}
		layers[static_cast<size_t>(layer)].push_back(static_cast<int>(i));
	}
	if (!layers[static_cast<size_t>(ArenaLayer::Aim)].empty()) {
		for (const auto& grid : aimGrid) {
			if (std::ranges::find(grid, -1) != grid.end()) {
				throw std::invalid_argument("Incomplete standing or crouched aim grid");
			}
		}
	}
	for (auto& style : lookup) {
		style.fill(-1);
	}
	for (size_t i = 0; i < cfg.Clips.size(); ++i) {
		const auto& clip = cfg.Clips[i];
		auto role = static_cast<size_t>(clip.Action);
		if (clip.Name.empty() || clip.File.empty() || role >= lookup[0].size()) {
			throw std::invalid_argument("Invalid arena action");
		}
		const bool attack = (clip.Action >= ArenaAction::Jab && clip.Action <= ArenaAction::StepKick)
			|| (clip.Action >= ArenaAction::FirstPunch && clip.Action <= ArenaAction::MovingRight);
		if (!(clip.Seconds >= 0 && clip.Seconds <= 120)) {
			throw std::invalid_argument("Invalid arena clip duration");
		}
		if (clip.TraversalStart != 0 || clip.TraversalEnd != 0) {
			const bool traversal = clip.Action == ArenaAction::Hurdle || clip.Action == ArenaAction::Vault || clip.Action == ArenaAction::Mantle
				|| clip.Action == ArenaAction::ClimbWall;
			if (!traversal || !(clip.TraversalStart >= 0 && clip.TraversalEnd > clip.TraversalStart && clip.TraversalEnd <= clip.Seconds)) {
				throw std::invalid_argument("Invalid traversal window: " + clip.Name);
			}
		}
		if (attack != clip.Attack.has_value()) {
			throw std::invalid_argument("Expected attack data only on fighting moves: " + clip.Name);
		}
		if (clip.Attack) {
			const auto& move = *clip.Attack;
			if (!(move.Seconds > .15f && move.Seconds <= 4 && move.Contact > .04f && move.Contact < move.Seconds - .05f && move.Reach > .1f
					&& move.Reach <= 3 && move.Cost > 0 && move.Cost <= 100 && move.Push >= 0 && move.Push <= 8 && move.Damage > 0
					&& move.Damage <= 100 && std::isfinite(move.Impact.squareMagnitude()))) {
				throw std::invalid_argument("Invalid fighting move: " + clip.Name);
			}
		}
		if (clip.Action == ArenaAction::None) {
			continue;
		}
		if (clip.Variant != ArenaVariant::Default) {
			if (clip.Variant >= ArenaVariant::Count || attack || std::ranges::any_of(alternatives, [&](const Alternative& item) {
					return item.action == clip.Action && item.variant == clip.Variant && item.relaxed == clip.Relaxed;
				})) {
				throw std::invalid_argument("Invalid or duplicate arena variant: " + clip.Name);
			}
			alternatives.push_back({ clip.Action, clip.Variant, clip.Relaxed, static_cast<int>(i) });
			continue;
		}
		int& slot = lookup[clip.Relaxed][role];
		if (slot >= 0) {
			throw std::invalid_argument("Duplicate arena action: " + clip.Name);
		}
		slot = static_cast<int>(i);
	}
	for (size_t i = 1; i < lookup[0].size(); ++i) {
		if (lookup[1][i] < 0) {
			lookup[1][i] = lookup[0][i];
		}
		if (lookup[0][i] < 0) {
			lookup[0][i] = lookup[1][i];
		}
	}
	for (auto& style : lookup) {
		auto& fall = style[static_cast<size_t>(ArenaAction::Fall)];
		if (fall < 0) {
			fall = style[static_cast<size_t>(ArenaAction::ThrowTarget)];
		}
	}
	for (auto kind : { ArenaAction::Strike, ArenaAction::Hit, ArenaAction::Fall, ArenaAction::Takedown }) {
		if (lookup[0][static_cast<size_t>(kind)] < 0) {
			throw std::invalid_argument("Missing combat clip");
		}
	}
	fighting = lookup[0][static_cast<size_t>(ArenaAction::FightingIdle)] >= 0;
	if (fighting) {
		for (auto role = static_cast<size_t>(ArenaAction::Jab); role <= static_cast<size_t>(ArenaAction::Knockdown); ++role) {
			if (lookup[0][role] < 0) {
				throw std::invalid_argument("Incomplete fighting moves");
			}
		}
	}
	worldEnabled = lookup[0][static_cast<size_t>(ArenaAction::EnterGuard)] >= 0;
	if (worldEnabled) {
		for (auto& style : lookup) {
			// The original solo preview and the two-actor action share source frames.
			auto& front = style[static_cast<size_t>(ArenaAction::ThrowFront)];
			if (front < 0) {
				front = style[static_cast<size_t>(ArenaAction::Takedown)];
			}
			for (size_t role = static_cast<size_t>(ArenaAction::EnterGuard); role < style.size(); ++role) {
				if (style[role] < 0) {
					throw std::invalid_argument("Incomplete arena interaction library");
				}
			}
		}
	}
	for (const auto& station : cfg.Stations) {
		if (!worldEnabled || !std::isfinite(station.Spot.squareMagnitude() + station.End.squareMagnitude() + station.Heading)
			|| station.Prompt.empty() || (station.Kind >= ArenaKind::Button && station.Kind <= ArenaKind::Can && station.Target.empty())) {
			throw std::invalid_argument("Invalid arena station");
		}
		float previous = -1;
		for (const auto& key : station.Path) {
			if (!(key.Phase > previous && key.Phase >= 0 && key.Phase <= 1 && key.Progress >= 0 && key.Progress <= 1 && std::isfinite(key.Height))) {
				throw std::invalid_argument("Invalid arena traversal sample");
			}
			previous = key.Phase;
		}
		if (station.Kind >= ArenaKind::Hurdle
			&& (station.Path.size() < 2 || station.Path.front().Phase != 0 || station.Path.back().Phase != 1 || station.Path.front().Progress != 0
				|| station.Path.back().Progress != 1 || std::abs(station.Path.front().Height) > .001f
				|| std::abs(station.Path.back().Height - station.End.y + station.Spot.y) > .02f)) {
			throw std::invalid_argument("Arena path must connect its endpoints");
		}
	}
	samples.resize(cfg.Clips.size());
	onDisable();
}
const ArenaAttack* ArenaCombatComponent::moveData(ArenaAction kind) const {
	if (!fighting) {
		return nullptr;
	}
	const int index = lookup[relaxed].at(static_cast<size_t>(kind));
	if (index < 0) {
		return nullptr;
	}
	const auto& move = settings.Clips[index].Attack;
	return move ? &*move : nullptr;
}
void ArenaCombatComponent::requestAttack(ArenaAction kind) {
	if (stun <= 0 && !blocking && health > 0 && (kind == ArenaAction::Strike || moveData(kind))) {
		pending = kind;
		inputTime = .22f;
	}
}
void ArenaCombatComponent::cancelAttack() {
	if (attacking != ArenaAction::None && action == attacking) {
		play(ArenaAction::None, 0);
	}
	attacking = pending = ArenaAction::None;
	attackRequested = false;
	attackTime = windup = inputTime = chainTime = 0;
	combo = 0;
}
int ArenaCombatComponent::resolveClip(ArenaAction kind) const {
	int fallback = lookup[relaxed].at(static_cast<size_t>(kind));
	if (activity.variant != ArenaVariant::Default) {
		for (const auto& item : alternatives) {
			if (item.action == kind && item.variant == activity.variant) {
				if (relaxed == item.relaxed) {
					return item.index;
				}
				fallback = item.index;
			}
		}
	}
	return fallback;
}
float ArenaCombatComponent::clipDuration(ArenaAction kind, float fallback) const {
	const int code = resolveClip(kind);
	if (code < 0) {
		return fallback;
	}
	const auto& clip = settings.Clips[code];
	if (clip.TraversalEnd > 0) {
		return clip.TraversalEnd - clip.TraversalStart;
	}
	return clip.Seconds > 0 ? clip.Seconds : fallback;
}
void ArenaCombatComponent::updateContacts(const SKELETON::Pose& pose) {
	if (!worldEnabled || !rig) {
		return;
	}
	auto points = SKELETON::CHARACTER::positions(*rig, pose);
	for (size_t i = 0; i < contactBones.size(); ++i) {
		contactPoints[i] = points[contactBones[i]];
	}
	hasPose = true;
}
void ArenaCombatComponent::onDisable() {
	activity = {};
	attention = {};
	activity.switches.resize(settings.Stations.size());
	hasPose = false;
	context.reset();
	cancelAttack();
	blocking = false;
	stamina = 100.f;
	blocks = 0;
	stanceTime = stanceWeight = 0;
	health = settings.Health;
	relaxed = settings.Relaxed;
	attackRequested = inside = pacifist = crouched = false;
	windup = stun = immunity = cooldown = elapsed = duration = lastSpeed = lean = airTime = 0;
	strikes = hits = 0;
	playing = -1;
	action = ArenaAction::None;
	grade = 0;
}
void ArenaCombatComponent::play(ArenaAction next, float seconds) {
	const int index = next == ArenaAction::None ? -1 : resolveClip(next);
	playing = index;
	action = index < 0 ? ArenaAction::None : next;
	elapsed = 0;
	duration = seconds;
}
void ArenaCombatComponent::preview(size_t index) {
	if (index >= settings.Clips.size() || attackTime > 0 || stun > 0 || activity.phase != ArenaPhase::Free) {
		return;
	}
	playing = static_cast<int>(index);
	action = ArenaAction::None;
	elapsed = duration = 0;
}
SKELETON::AnimSample* ArenaCombatComponent::sample(int index) {
	if (index < 0) {
		return nullptr;
	}
	auto& cached = samples.at(index);
	if (!cached) {
		const auto& path = settings.Clips[index].File;
		auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getFile(path);
		if (!file || !file->isValid()) {
			throw std::runtime_error("Missing arena animation: " + path);
		}
		auto anim = std::make_shared<SKELETON::Animation>(SKELETON::decodeAnimation(file->read(), *rig));
		auto item = std::make_shared<ArenaSample>(rig, anim);
		item->setLooping(false);
		if (settings.Clips[index].Action == ArenaAction::BenchIn && settings.Clips[index].Variant != ArenaVariant::Default) {
			// Locate the seated part once. Different recordings start with 3-5 s of walking.
			float low = 0;
			float high = item->duration();
			for (int step = 0; step < 10; ++step) {
				float t = (low + high) * .5f;
				item->seek(t);
				auto points = SKELETON::CHARACTER::positions(*rig, *item->getPose());
				if (points[contactBones[2]].y > .745f) {
					low = t;
				}
				else {
					high = t;
				}
			}
			item->approachStart = std::max(0.f, high - .73f);
		}
		cached = std::move(item);
	}
	return cached.get();
}
bool ArenaCombatComponent::express(ArenaLayer kind, unsigned variation) {
	using L = ArenaLayer;
	auto& state = attention;
	if (kind < L::Agree || kind > L::Break || activity.phase != ArenaPhase::Free || attackTime > 0 || stun > 0 || health <= 0 || inside
		|| state.aiming || playing >= 0 || airTime > 0 || (kind == L::Break && (lastSpeed > .15f || crouched))) {
		return false;
	}
	const auto& choices = layers[static_cast<size_t>(kind)];
	if (choices.empty()) {
		return false;
	}
	if (kind != L::Break && state.expression >= 0 && settings.Clips[state.expression].Layer != L::Break) {
		state.releasing = true;
		return false;
	}
	unsigned count = 0;
	for (int id : choices) {
		if (kind != L::Break || settings.Clips[id].Relaxed == relaxed) {
			++count;
		}
	}
	if (!count) {
		return false;
	}
	auto pick = variation % count;
	for (int id : choices) {
		if (kind == L::Break && settings.Clips[id].Relaxed != relaxed) {
			continue;
		}
		if (pick-- != 0) {
			continue;
		}
		state.expression = id;
		state.expressionTime = 0;
		state.expressionWeight = 0;
		state.releasing = false;
		activity.idle = 0;
		return true;
	}
	return false;
}

float ArenaCombatComponent::orient(float heading, float change, float dt) {
	auto& t = attention;
	if (!t.aiming || inside || activity.moving || activity.phase != ArenaPhase::Free || lastSpeed > .18f || stun > 0 || attackTime > 0 || airTime > 0
		|| playing >= 0) {
		t.turn = -1;
		return change;
	}
	const float offset = std::remainder(t.viewYaw - heading, 360.f);
	if (crouched) {
		t.turn = -1;
		return std::copysign(std::max(0.f, std::abs(offset) - 55.f) * (1.f - std::exp(-9.f * dt)), offset);
	}
	if (t.turn < 0 && std::abs(offset) > 68.f) {
		float best = 360.f;
		for (int index : layers[static_cast<size_t>(ArenaLayer::Turn)]) {
			const auto& clip = settings.Clips[index];
			if (clip.Low != crouched || float(clip.Yaw) * offset <= 0) {
				continue;
			}
			const float score = std::abs(offset - clip.Yaw) + (clip.Relaxed != relaxed ? 12.f : 0.f);
			if (score < best) {
				best = score;
				t.turn = index;
			}
		}
		if (t.turn < 0) {
			return offset * (1.f - std::exp(-8.f * dt));
		}
		t.turnTime = 0;
		t.turnAngle = offset;
		t.turnLength = std::clamp(settings.Clips[t.turn].Seconds, .36f, .82f);
	}
	if (t.turn < 0) {
		return 0;
	}
	const auto ease = [](float x) { return x * x * (3.f - 2.f * x); };
	const float before = t.turnTime;
	t.turnTime = std::min(1.f, before + dt / t.turnLength);
	if (t.turnTime >= 1) {
		t.turn = -1;
	}
	return t.turnAngle * (ease(t.turnTime) - ease(before));
}

void ArenaCombatComponent::applyAttention(SKELETON::Pose& pose, float dt) {
	using L = ArenaLayer;
	using Q = MATH::QuaternionF;
	auto& t = attention;
	if (upperBody.empty()) {
		return;
	}
	const auto& clips = settings.Clips;
	const auto first = [&](L layer) {
		const auto& list = layers[static_cast<size_t>(layer)];
		return list.empty() ? -1 : list.front();
	};
	const auto follow = [dt](float& current, float target, float rate) { current += (target - current) * (1.f - std::exp(-rate * dt)); };
	const auto rotation = [&](int id, int bone) { return sample(id)->getPose()->keyframes[bone].rotation; };
	const auto apply = [&](int bone, Q delta, float weight) {
		auto& q = pose.keyframes[bone].rotation;
		q = Q::Normalize(Q::Slerp(Q::Identity, delta, weight) * q);
	};
	const bool free = activity.phase == ArenaPhase::Free && !activity.physical && health > 0 && stun <= 0 && attackTime <= 0 && airTime <= 0
		&& !blocking && (playing < 0 || action == ArenaAction::Patrol);
	if (!free) {
		t.expression = -1;
		t.expressionWeight = t.aimWeight = t.lookWeight = t.breathWeight = t.ambientWeight = 0.f;
		return;
	}
	if (t.turn >= 0) {
		auto* turn = sample(t.turn);
		turn->seek(t.turnTime * turn->duration());
		const float weight = std::min({ 1.f, t.turnTime * 6, (1.f - t.turnTime) * 6 });
		SKELETON::AnimBlend mixer(rig);
		pose = *mixer.blend(&pose, turn->getPose(), weight);
	}
	const L ambientKind = crouched ? L::Low
		: lastSpeed > 4.85f		   ? L::Sprint
		: lastSpeed > .25f		   ? (guard() ? L::PatrolWalk : L::Walk)
		: guard()				   ? L::PatrolIdle
		: relaxed				   ? L::RelaxedIdle
								   : L::None;
	const auto& options = layers[static_cast<size_t>(ambientKind)];
	const int selected = options.empty() || !t.tracking || t.aiming || inside ? -1 : options[activity.variation % options.size()];
	if (selected != t.ambient) {
		t.ambientWeight = std::max(0.f, t.ambientWeight - dt * 5.f);
		if (t.ambientWeight == 0) {
			t.ambient = selected;
			t.ambientTime = 0;
		}
	}
	else if (selected >= 0) {
		follow(t.ambientWeight, .32f, 6.f);
	}
	if (t.ambient >= 0 && t.ambientWeight > .001f) {
		auto* clip = sample(t.ambient);
		t.ambientTime = std::fmod(t.ambientTime + dt, clip->duration());
		clip->seek(t.ambientTime);
		for (int bone : upperBody) {
			auto& q = pose.keyframes[bone].rotation;
			q = Q::Normalize(Q::Slerp(q, rotation(t.ambient, bone), t.ambientWeight));
		}
	}
	if (t.expression >= 0) {
		const int id = t.expression;
		const bool idle = clips[id].Layer == L::Break;
		auto* clip = sample(id);
		t.expressionTime += dt;
		t.releasing |= inside || t.aiming || (idle && (lastSpeed > .15f || crouched || activity.moving || clips[id].Relaxed != relaxed));
		const float left = clip->duration() - t.expressionTime;
		t.expressionWeight = std::clamp(std::min(left / .24f, t.expressionWeight + dt * (t.releasing ? -8.f : 5.f)), 0.f, 1.f);
		if (t.expressionWeight <= 0) {
			t.expression = -1;
		}
		else {
			clip->seek(t.expressionTime);
			for (int bone : upperBody) {
				auto& q = pose.keyframes[bone].rotation;
				q = Q::Normalize(Q::Slerp(q, rotation(id, bone), t.expressionWeight));
			}
		}
	}
	const int breath = first(L::Breathe);
	if (breath >= 0) {
		auto* breathing = sample(breath);
		t.breathTime = std::fmod(t.breathTime + dt, breathing->duration());
		follow(t.breathWeight, (lastSpeed < .2f && !inside && !t.aiming) ? .8f : .15f, 4.f);
		breathing->seek(0);
		std::array<Q, 5> base {};
		for (size_t i = 0; i < spine.size(); ++i) {
			base[i] = rotation(breath, spine[i]);
		}
		breathing->seek(t.breathTime);
		for (size_t i = 0; i < spine.size(); ++i) {
			apply(spine[i], rotation(breath, spine[i]) * Q::Conjugate(base[i]), t.breathWeight);
		}
	}
	if (aimGrid[0][0] < 0) {
		return;
	}
	follow(t.aimWeight, t.aiming ? 1.f : 0.f, 12.f);
	follow(t.lookWeight, t.tracking ? 1.f : 0.f, 8.f);
	follow(t.yaw, std::clamp(t.targetYaw, -135.f, 135.f), 10.f);
	follow(t.pitch, std::clamp(t.targetPitch, -90.f, 90.f), 9.f);
	if (t.aimWeight + t.lookWeight < .001f) {
		return;
	}
	const auto& grid = aimGrid[crouched];
	const float yaw = 3.f + std::clamp(t.yaw, -65.f - 70 * t.aimWeight, 65.f + 70 * t.aimWeight) / 45.f;
	const float pitch = 1.f + t.pitch / 90.f;
	const int x = std::clamp(int(yaw), 0, 5), y = std::clamp(int(pitch), 0, 1);
	const int at = y * 7 + x;
	for (int index : { at, at + 1, at + 7, at + 8, 10 }) {
		sample(grid[index])->seek(0);
	}
	auto steer = [&](int bone, float weight) {
		const auto row = [&](int start) { return Q::Slerp(rotation(grid[start], bone), rotation(grid[start + 1], bone), yaw - x); };
		const auto target = Q::Slerp(row(at), row(at + 7), pitch - y);
		apply(bone, target * Q::Conjugate(rotation(grid[10], bone)), weight);
	};
	const float passive = t.lookWeight * (1.f - t.aimWeight) * (1.f - t.expressionWeight);
	for (int bone : spine) {
		steer(bone, t.aimWeight + .22f * passive);
	}
	// Passive glances have their own neck recordings. Leave shoulder and
	// spine rotation to the aim grid, and use its centre column for pitch.
	int neutral = -1, side = -1, sweep = -1;
	for (int id : layers[static_cast<size_t>(L::Head)]) {
		const int angle = clips[id].Yaw;
		if (angle == 0) {
			neutral = id;
		}
		else if (angle == 180) {
			sweep = id;
		}
		else if ((angle > 0) == (t.yaw >= 0)) {
			side = id;
		}
	}
	if (passive < .001f || neutral < 0 || side < 0 || sweep < 0) {
		for (int bone : neck) {
			steer(bone, t.aimWeight + passive);
		}
		return;
	}
	const int additive = first(L::RelaxedAdd);
	const bool watch = relaxed && lastSpeed < .25f && additive >= 0;
	const int sequence = watch ? additive : sweep;
	const float fraction = std::clamp(t.yaw / 65.f, -1.f, 1.f);
	auto* turn = sample(sequence);
	std::array<Q, 3> reference {};
	if (watch) {
		turn->seek(.5f * turn->duration());
	}
	else {
		sample(neutral)->seek(0);
	}
	for (size_t i = 0; i < neck.size(); ++i) {
		reference[i] = rotation(watch ? sequence : neutral, neck[i]);
	}
	turn->seek((.5f + (watch ? .5f : -.5f) * fraction) * turn->duration());
	sample(side)->seek(0);
	const int vertical = grid[t.pitch > 0 ? 17 : 3];
	sample(vertical)->seek(0);
	for (size_t i = 0; i < neck.size(); ++i) {
		const int bone = neck[i];
		steer(bone, t.aimWeight);
		const auto base = Q::Conjugate(reference[i]);
		const auto delta
			= lastSpeed > .25f ? Q::Slerp(Q::Identity, rotation(side, bone) * base, std::abs(fraction)) : rotation(sequence, bone) * base;
		apply(bone, delta, passive * .86f);
		apply(bone, rotation(vertical, bone) * Q::Conjugate(rotation(grid[10], bone)), passive * std::abs(t.pitch) / 90.f);
	}
}
void ArenaCombatComponent::applyPose(std::shared_ptr<SKELETON::Skeleton> skeleton, SKELETON::Pose& pose, float dt) {
	if (!skeleton || !(dt > 0)) {
		return;
	}
	if (rig != skeleton) {
		rig = std::move(skeleton);
		if (worldEnabled) {
			constexpr std::array names { "head", "spine_04", "pelvis", "hand_l", "hand_r", "foot_l", "foot_r", "spine_01" };
			for (size_t i = 0; i < names.size(); ++i) {
				contactBones[i] = rig->findJointIndex(names[i]);
				if (contactBones[i] < 0) {
					throw std::runtime_error("Missing arena contact joint");
				}
			}
		}
		if (worldEnabled && !guard()) {
			for (size_t i = 0; i < gripArms.size(); ++i) {
				gripArms[i] = SKELETON::IK::resolveChain(*rig, rig->findJointIndex(i == 0 ? "upperarm_l" : "upperarm_r"), contactBones[3 + i]);
				if (gripArms[i].size() != 3) {
					throw std::runtime_error("Ledge grip requires a two-bone arm");
				}
			}
		}
		upperBody.clear();
		neck.clear();
		spine.clear();
		if (worldEnabled && !layers[static_cast<size_t>(ArenaLayer::Breathe)].empty()) {
			for (const auto* name : { "spine_01", "spine_02", "spine_03", "spine_04", "spine_05", "neck_01", "neck_02", "head" }) {
				int id = rig->findJointIndex(name);
				if (id < 0) {
					throw std::runtime_error("Missing upper body joint");
				}
				if (spine.size() < 5) {
					spine.push_back(id);
				}
				else {
					neck.push_back(id);
				}
			}
			for (int i = 0; i < rig->getNumJolts(); ++i) {
				for (int j = i; j >= 0; j = rig->joints()[j].parentIndex) {
					if (j == spine.front()) {
						upperBody.push_back(i);
						break;
					}
				}
			}
		}
		samples.assign(settings.Clips.size(), nullptr);
	}
	using Action = ArenaAction;
	const bool gaitOverlay
		= (action >= Action::Spin && action <= Action::FromSprint) || action == Action::CircleLeft || action == Action::CircleRight;
	const bool allowLean = playing < 0 || gaitOverlay;
	const auto motor = allowLean ? obj->getComponent<CharacterMotorComponent>() : nullptr;
	const float acceleration = motor ? motor->wish.magnitude() - lastSpeed : 0;
	const bool pitch = motor && relaxed && !crouched && motor->motor.grounded && std::abs(lean) < .05f && std::abs(acceleration) > 1.f;
	if (allowLean && (pitch || std::abs(lean) > .02f)) {
		using V = ArenaVariant;
		float progress = 0;
		const float weight = pitch ? std::min(.32f, std::abs(acceleration) / 15.f) : std::abs(lean);
		const auto previous = activity.variant;
		activity.variant = lastSpeed > 5.f ? ArenaVariant::Sprint : lastSpeed < 2.65f ? ArenaVariant::Walk : ArenaVariant::Default;
		auto* base = sample(resolveClip(ArenaAction::LeanBase));
		if (pitch) {
			activity.variant = lastSpeed < 2.65f ? V::AlternateWalk : V::AlternateRun;
		}
		else if (motor && !relaxed && lastSpeed > 2.65f) {
			const float change = std::min(.65f, std::abs(motor->turnRate / 240.f)) - weight;
			if (std::abs(change) > .04f) {
				const bool into = change > 0;
				activity.variant = lastSpeed > 5.f ? (into ? V::AlternateSprint : V::SprintSecond) : (into ? V::Run : V::AlternateRun);
				progress = into ? weight / .65f : 1.f - weight / .65f;
			}
		}
		auto* tilt = sample(resolveClip((pitch ? acceleration > 0 : lean < 0) ? ArenaAction::LeanLeft : ArenaAction::LeanRight));
		activity.variant = previous;
		if (base && tilt) {
			base->seek(0);
			tilt->seek(progress * tilt->duration());
			using Q = MATH::QuaternionF;
			// Lean takes also contain a running stride. Applying that stride
			// after foot locking moves the support foot when a turn ends.
			for (const int i : spine) {
				const auto delta = tilt->getPose()->keyframes[i].rotation * Q::Conjugate(base->getPose()->keyframes[i].rotation);
				auto& q = pose.keyframes[i].rotation;
				q = Q::Normalize(Q::Slerp(Q::Identity, delta, weight) * q);
			}
		}
	}
	if (fighting) {
		const bool ready = inside && activity.phase == ArenaPhase::Free && health > 0 && !crouched && airTime <= 0 && lastSpeed < .55f;
		stanceWeight += (float(ready) - stanceWeight) * (1.f - std::exp(-14.f * dt));
		if (stanceWeight > .01f) {
			auto* stance = sample(lookup[relaxed][static_cast<size_t>(Action::FightingIdle)]);
			// The cooked idle ends with six frames of raising the guard at 30 Hz.
			const float loop = std::max(.01f, stance->duration() - .2f);
			if (blocking) {
				stanceTime = std::min(stance->duration(), std::max(loop, stanceTime) + dt * 1.6f);
			}
			else if (stanceTime > loop) {
				stanceTime = std::max(0.f, stanceTime - dt * 1.6f);
				if (stanceTime <= loop) {
					stanceTime = 0.f;
				}
			}
			else {
				stanceTime = std::fmod(stanceTime + dt, loop);
			}
			stance->seek(stanceTime);
			SKELETON::AnimBlend mixer(rig);
			pose = *mixer.blend(&pose, stance->getPose(), stanceWeight);
		}
	}
	if (action != Action::Patrol) {
		applyAttention(pose, dt);
	}
	auto* current = sample(playing);
	if (!current) {
		return;
	}
	if (activity.atLedge() && action == Action::Catch) {
		// The cliff recording includes the reach, a two-hand plant and the vault
		// onto the rim. Hold the contact, not the final standing pose.
		const auto& cfg = settings.Parkour;
		const float t = std::clamp(activity.time / activity.length, 0.f, 1.f);
		float clock = cfg.GripTime;
		float blend = 1.f;
		switch (activity.phase) {
		case ArenaPhase::LedgeCatch:
			clock -= .16f * (1.f - t);
			blend = SKELETON::CHARACTER::smooth(0.f, .85f, t);
			break;
		case ArenaPhase::Hang:
			clock += .018f * std::sin(activity.time * 2.6f);
			break;
		case ArenaPhase::PullUp:
			clock = std::lerp(cfg.GripTime, cfg.PullEnd, t);
			blend = 1.f - SKELETON::CHARACTER::smooth(.78f, 1.f, t);
			break;
		case ArenaPhase::Drop:
			blend = 1.f - SKELETON::CHARACTER::smooth(0.f, 1.f, t);
			break;
		default:
			break;
		}
		elapsed = clock;
		current->seek(clock);
		SKELETON::AnimBlend mixer(rig);
		pose = *mixer.blend(&pose, current->getPose(), blend);
		if (activity.gripWeight > 0) {
			SKELETON::AnimLocalTransform locals(rig.get());
			SKELETON::AnimGlobalTransform globals(rig.get());
			auto local = locals.generateTransforms(&pose);
			auto global = globals.generateTransforms(local);
			for (size_t i = 0; i < gripArms.size(); ++i) {
				SKELETON::IK::Goal goal;
				goal.target = activity.gripLocal;
				goal.target.x += i == 0 ? cfg.GripHalfWidth : -cfg.GripHalfWidth;
				goal.weight = activity.gripWeight;
				goal.preserveTipRotation = true;
				SKELETON::IK::solve(*rig, gripArms[i], goal, *local, *global, &pose);
			}
		}
		return;
	}
	if (duration <= 0) {
		duration = std::max(current->duration(), .75f);
	}
	elapsed = std::min(duration, elapsed + dt);
	// The UE pair has a long idle tail and the victim track cuts to simulation
	// mid-fall. Keep previews untrimmed and sample combat windows on the game clock.
	const auto* move = moveData(action);
	if (move && attacking == action) {
		// Combat runs on fixed ticks even when a distant actor skips pose updates.
		elapsed = std::clamp(duration - attackTime, 0.f, duration);
	}
	const bool managed = activity.phase != ArenaPhase::Free && activity.phase != ArenaPhase::Approach && activity.phase != ArenaPhase::Carry;
	const bool loop = action == Action::Seated || action == Action::BenchIdle || action == Action::ThrowIdle || action == Action::SlideHold;
	const auto& clip = settings.Clips[playing];
	const bool traversal
		= activity.autoTraversal && clip.TraversalEnd > 0 && (activity.phase == ArenaPhase::Approach || activity.phase == ArenaPhase::Use);
	if (traversal) {
		// The alignment and obstacle share one sampler. Both clocks are driven by
		// the motor, including ticks on which animation LOD skipped the pose.
		elapsed = activity.phase == ArenaPhase::Approach ? activity.time : duration - activity.length + activity.time;
		elapsed = std::clamp(elapsed, 0.f, duration);
	}
	else if (managed && activity.length > 0) {
		elapsed = std::min(duration, activity.time);
	}
	if (loop) {
		elapsed = std::fmod(activity.time, duration);
	}
	const float phase = elapsed / duration;
	float progress = phase;
	if (activity.phase == ArenaPhase::Approach && (action == Action::Catch || action == Action::Climb)) {
		progress = phase * std::min(1.f, duration / current->duration());
	}
	if (action == Action::SlideHold && (activity.variant == ArenaVariant::Default || activity.variant == ArenaVariant::Alternate)) {
		progress = std::fmod(activity.time, current->duration()) / current->duration();
	}
	if (action == Action::SlideIn && current->duration() > 1.2f) {
		// MAP_Slide is a complete action and rises again in its second half.
		progress = activity.variant == ArenaVariant::Transition ? .39f * phase : 1.f - (1.f - phase) * 1.17f / current->duration();
	}
	if (action == Action::SlideOut || action == Action::SlideWalk || action == Action::SlideCrouch) {
		progress = phase * std::min(1.f, 2.13f / current->duration());
	}
	// Side approaches and moving exits include recorded lead-in and travel after contact.
	if (action == Action::BenchIn && activity.variant != ArenaVariant::Default) {
		progress = std::min(1.f, (static_cast<ArenaSample*>(current)->approachStart + 2.23f * phase) / current->duration());
	}
	if (action == Action::BenchOut && activity.exitMoving) {
		progress = phase * std::min(1.f, 2.2f / current->duration());
	}
	if (action == Action::Tackle || action == Action::TackleTarget) {
		progress = .32f + .68f * phase;
	}
	const float fade = std::min(.13f, duration * .25f);
	float blendTime = std::min(elapsed, duration - elapsed);
	if (loop) {
		blendTime = fade;
	}
	if (action == Action::DeathOne || action == Action::DeathTwo) {
		blendTime = elapsed;
		progress = std::min(1.f, phase * 2.1f);
	}
	if (action == Action::WalkUp || action == Action::RollLeft || action == Action::RollRight) {
		blendTime = duration - elapsed;
	}
	if (action == Action::SitDown || action == Action::BenchIn || action == Action::ThrowStart || action == Action::SlideIn
		|| action == Action::LeaveGuard) {
		blendTime = elapsed;
	}
	if (action == Action::StandUp || action == Action::BenchOut || action == Action::ThrowNear || action == Action::ThrowFar
		|| action == Action::ThrowCancel || action == Action::SlideOut || action == Action::SlideWalk || action == Action::SlideCrouch
		|| action == Action::EnterGuard) {
		blendTime = duration - elapsed;
	}
	if (move) {
		// Add a readable windup without stretching the impact and recovery.
		const float lead = duration - move->Seconds;
		const float contact = lead + move->Contact;
		const float clipTime = elapsed < contact ? elapsed * move->Contact / contact : elapsed - lead;
		progress = std::clamp(clipTime / move->Seconds, 0.f, 1.f);
	}
	else if (action == Action::Strike) {
		const float contact = std::clamp(settings.Windup / duration, .05f, .95f);
		progress = phase <= contact ? .20f * phase / contact : .20f + .45f * (phase - contact) / (1.f - contact);
	}
	else if (action == Action::Hit) {
		progress = .37f + .31f * phase;
	}
	else if (action == Action::Takedown || (action == Action::ThrowFront && settings.Clips[playing].Variant == ArenaVariant::Default)) {
		progress = phase * .61f;
	}
	else if (action == Action::FallLeft || action == Action::FallRight || action == Action::ThrowTarget || action == Action::BackTarget
		|| action == Action::RightTarget || action == Action::LeftTarget || action == Action::TackleTarget) {
		blendTime = elapsed;
	}
	else if (action == Action::Knockdown) {
		progress = std::min(1.f, phase * 1.25f);
		blendTime = elapsed;
	}
	else if (action == Action::Fall) {
		progress = std::min(1.f, .34f + phase * 1.15f);
		blendTime = elapsed;
	}
	else if (action == Action::RecoverRun || action == Action::RecoverCrouch) {
		progress = phase * .36f;
		blendTime = duration - elapsed;
	}
	auto smooth = [](float t) {
		t = std::clamp(t, 0.f, 1.f);
		return t * t * (3.f - 2.f * t);
	};
	float sampleTime = current->duration() * progress;
	float weight = smooth(blendTime / fade);
	if (traversal) {
		const float lead = duration - (clip.TraversalEnd - clip.TraversalStart);
		sampleTime = clip.TraversalStart + elapsed - lead;
		if (elapsed < lead && clip.TraversalStart < lead) {
			sampleTime = clip.TraversalStart * elapsed / lead;
		}
	}
	else if (action != Action::None && !managed && !move) {
		// These recordings include several strides before and after the change.
		// Keep the authored tempo instead of squeezing all strides into one step.
		const bool posture = action == Action::ToCrouch || action == Action::Stand;
		const bool jump = action == Action::Across || action == Action::Cliff || action == Action::Stumble || action == Action::Roll;
		if (gaitOverlay || posture || jump) {
			// Crouch starts immediately, but the landing clips include the flight.
			// Retain the roll through recovery, including its inverted pose.
			const float center = overlayCenter(action, clip.Variant);
			const float span = std::min(action == Action::Roll ? std::max(duration, 1.2f) : duration, current->duration());
			const float start = std::clamp(center * current->duration() - .5f * span, 0.f, current->duration() - span);
			sampleTime = start + span * phase;
			if (gaitOverlay) {
				// Leave foot phase and heading under Motion Matching control.
				weight *= .22f;
			}
		}
	}
	current->seek(sampleTime);
	SKELETON::AnimBlend mixer(rig);
	pose = *mixer.blend(&pose, current->getPose(), weight);
	if ((action == Action::BenchIn && activity.variant != ArenaVariant::Default) || (action == Action::BenchOut && activity.exitMoving)) {
		const float seated = action == Action::BenchIn ? smooth((phase - .1f) / .52f) : 1.f - smooth(phase / .57f);
		pose.keyframes[0].translation.z -= .31f * seated;
		if (activity.station >= 0 && settings.Stations[activity.station].Kind == ArenaKind::Chair) {
			pose.keyframes[0].translation.y += .08f * seated;
		}
	}
	const bool movingPair = activity.phase == ArenaPhase::Paired && (activity.variant == ArenaVariant::Walk || activity.variant == ArenaVariant::Run);
	const float groundStart = action == Action::Knockdown || action == Action::TackleTarget || movingPair ? .76f : .5f;
	if ((action == Action::Fall || action == Action::Knockdown || action == Action::FallLeft || action == Action::FallRight
			|| action == Action::ThrowTarget || action == Action::BackTarget || action == Action::RightTarget || action == Action::LeftTarget
			|| action == Action::TackleTarget)
		&& phase > groundStart) {
		const auto previous = activity.variant;
		activity.variant = action == Action::TackleTarget || action == Action::ThrowTarget ? ArenaVariant::Transition : ArenaVariant::Low;
		auto* landing = sample(resolveClip(Action::Fall));
		activity.variant = previous;
		if (landing && landing != current) {
			const float progress = (phase - groundStart) / (1.f - groundStart);
			landing->seek(progress * landing->duration());
			pose = *mixer.blend(&pose, landing->getPose(), .32f * std::sin(progress * MATH::PI));
		}
		const auto recovery = crouched ? Action::RecoverCrouch : Action::RecoverRun;
		if (auto* ground = sample(lookup[relaxed][static_cast<size_t>(recovery)])) {
			ground->seek(0);
			pose = *mixer.blend(&pose, ground->getPose(), smooth((phase - groundStart) / .20f));
		}
	}
	if (action == Action::Patrol) {
		applyAttention(pose, dt);
	}
	if (!managed && elapsed >= duration) {
		play(ArenaAction::None, 0);
	}
}
}
namespace {
[[maybe_unused]] const bool registered = IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::ArenaCombatComponent>();
}
#endif
