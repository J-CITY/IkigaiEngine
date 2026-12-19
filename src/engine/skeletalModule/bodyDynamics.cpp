#include "bodyDynamics.h"
#include "animationTransform.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>

namespace IKIGAI::SKELETON::IK {
namespace {
	using Vec = MATH::Vector3f;
	using Quat = MATH::QuaternionF;
	using Mat = MATH::Matrix4f;
	constexpr float radians = MATH::PI / 180.f;
	bool finite(Vec v) {
		return std::isfinite(v.squareMagnitude());
	}
	bool range(float v, float lo, float hi) {
		return v >= lo && v <= hi;
	}
	void require(bool ok, const std::string& message) {
		if (!ok) {
			throw std::invalid_argument("Body dynamics: " + message);
		}
	}
	Vec horizontal(Vec v) {
		return { v.x, 0, v.z };
	}
	Vec limited(Vec v, float bound) {
		const float len = v.magnitude();
		return len > bound ? v * (bound / len) : v;
	}
	// Closed-form damped oscillator for a constant equilibrium during this tick.
	// Keeping velocity across samples lets a new force interrupt a recovery.
	struct Spring {
		Vec value {};
		Vec velocity {};
		void advance(Vec target, float omega, float damping, float dt, float limit) {
			const float decay = damping * omega;
			const float frequency = omega * std::sqrt(std::max(0.f, 1 - damping * damping));
			const float sine = frequency < 1.e-5f ? dt : std::sin(frequency * dt) / frequency;
			const float cosine = std::cos(frequency * dt);
			const float envelope = std::exp(-decay * dt);
			const auto delta = value - target;
			value = target + (delta * (cosine + decay * sine) + velocity * sine) * envelope;
			velocity = (velocity * (cosine - decay * sine) - delta * (omega * omega * sine)) * envelope;
			if (value.squareMagnitude() > limit * limit) {
				value = limited(value, limit);
				if (limit <= 1.e-6f) {
					velocity = {};
				}
				else {
					velocity -= value * (std::max(0.f, velocity.dot(value)) / (limit * limit));
				}
			}
		}
		void turn(Quat rotation) {
			value = rotation * value;
			velocity = rotation * velocity;
		}
	};
	struct Mass {
		int bone = -1;
		float weight = 0;
	};
	struct Limb {
		std::vector<int> chain {};
		std::optional<BodyPin> pin {};
		Spring lag {};
		Spring stretch {};
		Vec target {};
		Vec tip {};
		float reach = 0;
		float loadFraction = 0;
		float lever = 0;
		float pinWeight = 0;
		bool support = false;
	};
	float cross(Vec a, Vec b) {
		return a.x * b.z - a.z * b.x;
	}
	// Monotone chain in the ground plane. A single planted foot degenerates to
	// a point and two contacts to a segment. Sole radius is applied separately.
	Vec closestSupport(Vec point, std::span<Vec> contacts) {
		if (contacts.size() == 1) {
			return contacts[0];
		}
		std::sort(contacts.begin(), contacts.end(), [](Vec a, Vec b) { return a.x != b.x ? a.x < b.x : a.z < b.z; });
		std::array<Vec, MAXBONES * 2> hull {};
		size_t count = 0;
		const auto add = [&](Vec p, size_t start) {
			while (count >= start + 2 && cross(hull[count - 1] - hull[count - 2], p - hull[count - 1]) <= 0) {
				--count;
			}
			hull[count++] = p;
		};
		for (auto p : contacts) {
			add(p, 0);
		}
		const auto lower = count - 1;
		for (size_t i = contacts.size() - 1; i > 0; --i) {
			add(contacts[i - 1], lower);
		}
		Vec nearest = hull[0];
		bool inside = count >= 4;
		for (size_t i = 1; i < count; ++i) {
			Vec a = hull[i - 1], edge = hull[i] - a;
			inside &= cross(edge, point - a) >= 0;
			Vec projection = a + edge * std::clamp((point - a).dot(edge) / std::max(1.e-12f, edge.squareMagnitude()), 0.f, 1.f);
			if ((projection - point).squareMagnitude() < (nearest - point).squareMagnitude()) {
				nearest = projection;
			}
		}
		return inside ? point : nearest;
	}
	float reachAt(float a, float b, float bend) {
		return std::sqrt(std::max(0.f, a * a + b * b + 2 * a * b * std::cos(bend * radians)));
	}
}

struct BodyDynamics::State {
	std::shared_ptr<Skeleton> skeleton {};
	BodySettings settings {};
	float units = 1;
	float mass = 0;
	std::vector<Mass> masses {};
	std::vector<int> spine {};
	std::vector<Limb> limbs {};
	Spring pelvis {};
	Spring lean {};
	Vec previousVelocity {};
	bool history = false;
	bool grounded = false;
	Vec center(const PoseTransforms& global) const {
		Vec result {};
		for (const auto& m : masses) {
			result += (global.transforms[m.bone] * Vec {}) * m.weight;
		}
		return result * (1.f / mass);
	}
};

BodyDynamics::BodyDynamics(std::shared_ptr<Skeleton> skeleton, const BodySettings& settings, float unitsToMeters)
	: mState(std::make_unique<State>()) {
	require(skeleton && skeleton->getNumJolts() > 0 && skeleton->joints().size() <= MAXBONES && skeleton->joints().size() == skeleton->getNumJolts(),
		"invalid rig");
	require(range(unitsToMeters, .00001f, 100.f), "invalid units");
	for (int i = 0; i < skeleton->getNumJolts(); ++i) {
		const int parent = skeleton->joints()[i].parentIndex;
		require(parent >= -1 && parent < i, "expected parent-first skeleton");
	}
	const auto& cfg = settings;
	require(range(cfg.Frequency, .1f, 30.f) && range(cfg.Damping, .1f, 1) && range(cfg.MaxShift, 0, 2) && range(cfg.MaxLean, 0, 80)
			&& range(cfg.SupportRadius, 0, 1) && range(cfg.Balance, 0, 1) && range(cfg.Inertia, 0, 4) && range(cfg.Landing, 0, 2)
			&& range(cfg.Gravity, .01f, 100) && range(cfg.MaxAcceleration, .01f, 500) && range(cfg.TeleportDistance, .01f, 1000) && cfg.Iterations > 0
			&& cfg.Iterations <= 32,
		"invalid spring, support or balance settings");
	auto& state = *mState;
	state.units = unitsToMeters;
	state.skeleton = std::move(skeleton);
	state.settings = settings;
	const auto& rig = *state.skeleton;
	int root = rig.findJointIndex(cfg.Pelvis);
	state.spine = resolveChain(rig, root, rig.findJointIndex(cfg.Chest));
	require(state.spine.size() >= 2, "expected a pelvis to chest chain");
	std::set<int> assigned;
	for (const auto& m : cfg.Masses) {
		int bone = rig.findJointIndex(m.Joint);
		require(!resolveChain(rig, root, bone).empty() && assigned.insert(bone).second && range(m.Mass, .001f, 10000.f), "invalid mass " + m.Joint);
		state.masses.push_back({ bone, m.Mass });
		state.mass += m.Mass;
	}
	require(state.mass > 0, "no masses");
	assigned.clear();
	for (const auto& desc : cfg.Limbs) {
		Limb limb;
		limb.chain = resolveChain(rig, rig.findJointIndex(desc.Start), rig.findJointIndex(desc.Tip));
		require(limb.chain.size() == 3 && resolveChain(rig, root, limb.chain.front()).size() > 1, "invalid two-bone chain " + desc.Tip);
		for (int bone : limb.chain) {
			require(assigned.insert(bone).second && std::ranges::find(state.spine, bone) == state.spine.end(), "overlapping limb " + desc.Tip);
		}
		require(desc.ContactBit >= -1 && desc.ContactBit < 8 && range(desc.MaxStretch, 1, 2) && range(desc.MinBend, 0, 160)
				&& range(desc.MaxBend, desc.MinBend, 179.9f) && range(desc.Lag, 0, 5) && range(desc.MaxLag, 0, 2)
				&& range(desc.StretchFrequency, .1f, 40.f),
			"invalid limb settings " + desc.Tip);
		for (int i = 1; i < 3; ++i) {
			require(rig.joints()[limb.chain[i]].bindPose.translation.magnitude() > 1.e-6f, "zero length " + desc.Tip);
		}
		// Approximate the mass transported by a reach. The middle joint
		// travels about half as far as the tip, distal bones follow it.
		for (const auto& mass : state.masses) {
			if (!resolveChain(rig, limb.chain[2], mass.bone).empty()) {
				limb.loadFraction += mass.weight / state.mass;
			}
			else if (!resolveChain(rig, limb.chain[1], mass.bone).empty()) {
				limb.loadFraction += .5f * mass.weight / state.mass;
			}
		}
		mResult.limbs.push_back({ limb.chain.back() });
		state.limbs.push_back(std::move(limb));
	}
}
BodyDynamics::~BodyDynamics() = default;
void BodyDynamics::reset() {
	auto& s = *mState;
	s.history = false;
	s.grounded = false;
	s.pelvis = {};
	s.lean = {};
	s.previousVelocity = {};
	auto results = std::move(mResult.limbs);
	mResult = {};
	mResult.limbs = std::move(results);
	for (size_t i = 0; i < s.limbs.size(); ++i) {
		auto& limb = s.limbs[i];
		limb.lag = {};
		limb.stretch = {};
		limb.pin.reset();
		mResult.limbs[i] = { limb.chain.back() };
	}
}
void BodyDynamics::pin(size_t index, std::optional<BodyPin> target) {
	if (target) {
		require(finite(target->target) && (!target->pole || finite(*target->pole)) && range(target->weight, 0, 1), "invalid pin");
	}
	mState->limbs.at(index).pin = target;
}
void BodyDynamics::impulse(Vec newtonSeconds) {
	require(finite(newtonSeconds), "non-finite impulse");
	auto& s = *mState;
	Vec kick = limited(newtonSeconds * (1.f / s.mass), s.settings.MaxAcceleration);
	s.pelvis.velocity += kick;
	s.lean.velocity += horizontal(kick);
	for (size_t i = 0; i < s.limbs.size(); ++i) {
		s.limbs[i].lag.velocity -= kick * s.settings.Limbs[i].Lag;
	}
}
void BodyDynamics::update(Pose& pose, const BodyInput& input, float dt) {
	auto& s = *mState;
	const auto& cfg = s.settings;
	auto& rig = *s.skeleton;
	if (pose.numKeyframes != rig.joints().size() || !finite(input.velocity) || !std::isfinite(input.yawDeltaDegrees)
		|| !std::isfinite(input.landingSpeed) || !(dt > 0 && dt <= .25f)) {
		reset();
		return;
	}
	const float units = s.units;
	const float omega = 2.f * MATH::PI * cfg.Frequency;
	const auto turn = Quat(Vec { 0, -input.yawDeltaDegrees, 0 });
	s.pelvis.turn(turn);
	s.lean.turn(turn);
	const Vec acceleration = s.history ? limited((input.velocity - turn * s.previousVelocity) * (1.f / dt), cfg.MaxAcceleration) : Vec {};
	if (s.history && !s.grounded && input.grounded) {
		const float impact = std::max(input.landingSpeed, -s.previousVelocity.y);
		s.pelvis.velocity.y -= std::clamp(impact, 0.f, cfg.MaxAcceleration) * cfg.Landing;
	}
	s.previousVelocity = input.velocity;
	s.history = true;
	s.grounded = input.grounded;
	AnimLocalTransform locals(&rig);
	AnimGlobalTransform globals(&rig);
	auto local = locals.generateTransforms(&pose);
	auto global = globals.generateTransforms(local);
	auto refresh = [&]() {
		local = locals.generateTransforms(&pose);
		global = globals.generateTransforms(local);
	};
	const auto point = [&](int joint) { return global->transforms[joint] * Vec {}; };
	Vec center = s.center(*global) * units;
	float floor = std::numeric_limits<float>::max();
	for (size_t i = 0; i < s.limbs.size(); ++i) {
		if (cfg.Limbs[i].ContactBit >= 0) {
			floor = std::min(floor, point(s.limbs[i].chain.back()).y * units);
		}
	}
	std::array<Vec, MAXBONES> contacts {};
	size_t count = 0;
	float supportHeight = 0;
	for (size_t i = 0; i < s.limbs.size(); ++i) {
		auto& limb = s.limbs[i];
		const auto& desc = cfg.Limbs[i];
		auto& chain = limb.chain;
		limb.tip = point(chain.back());
		float a = (point(chain[1]) - point(chain[0])).magnitude();
		float b = (limb.tip - point(chain[1])).magnitude();
		limb.reach = reachAt(a, b, desc.MinBend);
		const bool foot = input.grounded && desc.ContactBit >= 0
			&& (input.contacts ? ((*input.contacts & (1u << desc.ContactBit)) != 0) : limb.tip.y * units <= floor + cfg.SupportRadius);
		const bool pinned = limb.pin && limb.pin->weight > 0;
		limb.support = pinned ? limb.pin->support : foot;
		limb.pinWeight = pinned ? limb.pin->weight : float(foot);
		limb.lag.turn(turn);
		limb.lag.advance(acceleration * (-desc.Lag / (omega * omega)), omega, cfg.Damping, dt, desc.MaxLag);
		limb.target = pinned ? limb.pin->target : limb.tip;
		limb.lever = std::max(0.f, (point(chain[0]).y - point(s.spine.front()).y) * units);
		if (pinned) {
			const auto base = point(chain[0]);
			const auto reachable = base + limited(limb.target - base, limb.reach * desc.MaxStretch);
			center += (reachable - limb.tip) * (units * limb.loadFraction * limb.pinWeight);
		}
		if (limb.support) {
			contacts[count++] = horizontal(limb.target * units);
			supportHeight += limb.target.y * units;
		}
	}
	mResult.supportCount = count;
	Vec balance {};
	Vec lean {};
	if (count) {
		supportHeight /= float(count);
		const float height = std::max(.01f, center.y - supportHeight);
		// A horizontal acceleration shifts the projected load behind the COM.
		// Correct only the part outside the sole-expanded support polygon.
		const Vec load = horizontal(center - acceleration * (height / cfg.Gravity));
		const auto support = closestSupport(load, std::span(contacts).first(count));
		const auto delta = support - load;
		balance = delta - limited(delta, cfg.SupportRadius);
		mResult.support = (support + Vec { 0, supportHeight, 0 }) * (1.f / units);
		lean = limited(balance * (cfg.Balance / height), cfg.MaxLean * radians);
	}
	else {
		mResult.support = {};
	}
	mResult.imbalanceMeters = balance.magnitude();
	Vec targetShift = limited(balance * cfg.Balance, cfg.MaxShift) - horizontal(acceleration) * (cfg.Inertia / (omega * omega));
	if (!input.grounded) {
		targetShift.y = -acceleration.y * cfg.Inertia / (omega * omega);
	}
	// Project the same trial pelvis into all reach spheres before integrating
	// the body. Unreachable pins leave a measurable residual at the stretch cap.
	for (int pass = 0; pass < cfg.Iterations; ++pass) {
		Vec correction {};
		Vec rotationCorrection {};
		float total = 0;
		for (const auto& limb : s.limbs) {
			if (limb.pinWeight <= 0) {
				continue;
			}
			// Linearized shoulder travel from spine tilt. Project translation
			// and tilt together, using the same trial pose for every goal.
			const float lever = limb.lever * .5f;
			Vec delta = (limb.target - point(limb.chain.front())) * units - targetShift - lean * lever;
			Vec excess = delta - limited(delta, limb.reach * units);
			const float radius = std::max(.05f, limb.reach * units);
			const float share = limb.pinWeight / (radius * radius + lever * lever);
			correction += excess * (radius * radius * share);
			rotationCorrection += horizontal(excess) * (lever * share);
			total += limb.pinWeight;
		}
		if (correction.squareMagnitude() + rotationCorrection.squareMagnitude() < 1.e-10f) {
			break;
		}
		const float relaxation = 1.f / std::max(total, 1.f);
		targetShift = limited(targetShift + correction * relaxation, cfg.MaxShift);
		lean = limited(lean + rotationCorrection * relaxation, cfg.MaxLean * radians);
	}
	s.pelvis.advance(limited(targetShift, cfg.MaxShift), omega, cfg.Damping, dt, cfg.MaxShift);
	s.lean.advance(lean, omega, cfg.Damping, dt, cfg.MaxLean * radians);
	mResult.shiftMeters = s.pelvis.value;
	mResult.leanDegrees = s.lean.value.magnitude() / radians;
	const int root = s.spine.front();
	const int parent = rig.joints()[root].parentIndex;
	const auto frame = parent < 0 ? Mat::Identity : global->transforms[parent];
	if (std::abs(Mat::Determinant(frame)) < 1.e-12f) {
		reset();
		return;
	}
	const auto localShift = Mat::Inverse(frame) * MATH::Vector4f(s.pelvis.value * (1.f / units), 0.f);
	pose.keyframes[root].translation += Vec { localShift.x, localShift.y, localShift.z };
	// Distribute a model-space tilt along the spine. Keep authored twist.
	Quat parentRotation = Quat::Identity;
	for (int i = parent; i >= 0; i = rig.joints()[i].parentIndex) {
		parentRotation = pose.keyframes[i].rotation * parentRotation;
	}
	const float angle = s.lean.value.magnitude();
	const auto axis = Vec { s.lean.value.z, 0, -s.lean.value.x };
	const float half = angle / (2.f * float(s.spine.size() - 1));
	const auto vector = angle > 1.e-7f ? axis * (std::sin(half) / angle) : Vec {};
	const Quat tilt { vector.x, vector.y, vector.z, std::cos(half) };
	for (int bone : s.spine) {
		auto& q = pose.keyframes[bone].rotation;
		if (bone != root) {
			q = Quat::Normalize(Quat::Conjugate(parentRotation) * tilt * parentRotation * q);
		}
		parentRotation = Quat::Normalize(parentRotation * q);
	}
	refresh();
	for (size_t i = 0; i < s.limbs.size(); ++i) {
		auto& limb = s.limbs[i];
		const auto& desc = cfg.Limbs[i];
		auto& result = mResult.limbs[i];
		const auto& chain = limb.chain;
		Vec base = point(chain[0]);
		Vec animated = point(chain[2]);
		const Vec freeTip = animated + limb.lag.value * (1.f / units);
		Vec target = Vec::Lerp(freeTip, limb.target, limb.pinWeight);
		Vec delta = target - base;
		float length = delta.magnitude();
		float required = std::clamp(length / std::max(limb.reach, 1.e-6f), 1.f, desc.MaxStretch);
		limb.stretch.advance({ required - 1, 0, 0 }, 2.f * MATH::PI * desc.StretchFrequency, cfg.Damping, dt, desc.MaxStretch - 1);
		// A planted foot must absorb a sudden change on this very tick. Length
		// relaxes on release. Always work from the freshly sampled local offsets.
		const float floorStretch = limb.support ? required - 1.f : 0.f;
		if (limb.stretch.value.x < floorStretch) {
			limb.stretch.value.x = floorStretch;
			limb.stretch.velocity.x = 0;
		}
		const float ratio = 1 + limb.stretch.value.x;
		if (ratio > 1.f) {
			pose.keyframes[chain[1]].translation *= ratio;
			pose.keyframes[chain[2]].translation *= ratio;
			refresh();
		}
		const float a = (point(chain[1]) - base).magnitude();
		const float b = (point(chain[2]) - point(chain[1])).magnitude();
		const float lo = reachAt(a, b, desc.MaxBend);
		const float hi = reachAt(a, b, desc.MinBend);
		Vec forward = length > 1.e-6f ? delta * (1.f / length) : animated - base;
		if (length <= 1.e-6f) {
			forward = forward.magnitude() > 1.e-6f ? forward * (1.f / forward.magnitude()) : Vec { 0, -1, 0 };
		}
		Goal goal;
		goal.target = base + forward * std::clamp(length, lo, hi);
		if (limb.pin && limb.pinWeight > 0) {
			goal.pole = limb.pin->pole;
		}
		goal.preserveTipRotation = desc.PreserveRotation;
		if (goal.pole || (point(chain.back()) - goal.target).squareMagnitude() > 1.e-12f) {
			solve(rig, chain, goal, *local, *global, &pose);
		}
		result.position = point(chain.back());
		result.supporting = limb.support;
		result.lengthRatio = ratio;
		result.errorMeters = (result.position - target).magnitude() * units;
	}
	mResult.center = s.center(*global);
}
}
