#include "ragdollBalance.h"
#if USE_PHYSICS_3D
#include "ragdollInstance.h"
#include "skeletalModule/animationTransform.h"
#include "skeletalModule/poseIK.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::SKELETON {
namespace {
	using Vec = MATH::Vector3f;
	Vec horizontal(Vec p) {
		return { p.x, 0, p.z };
	}
	float smooth(float t) {
		t = std::clamp(t, 0.f, 1.f);
		return t * t * (3.f - 2.f * t);
	}
	bool inRange(float value, float low, float high) {
		return value >= low && value <= high;
	}
}
void BalanceSettings::validate() const {
	if ((!Feet.empty() && (Feet.size() != 2 || Feet.front() == Feet.back())) || !inRange(SupportRadius, .01f, .5f)
		|| !inRange(StepThreshold, .01f, 1.f) || !inRange(MaxStep, .05f, 1.f) || !inRange(Lift, .01f, .5f) || !inRange(StepDuration, .1f, 1.f)
		|| !inRange(SettleTime, .05f, 2.f) || !inRange(ImpactSpeed, .01f, 100.f) || !inRange(ImpactImpulse, .01f, 1000.f)
		|| !inRange(RecoveryTime, .05f, 3.f)) {
		throw std::invalid_argument("Invalid ragdoll balance or impact settings");
	}
}
void RagdollBalance::configure(const RagdollDefinition& def, const BalanceSettings& settings) {
	clear();
	settings.validate();
	const auto& rig = *def.skeleton;
	for (size_t i = 0; i < settings.Feet.size(); ++i) {
		int joint = rig.findJointIndex(settings.Feet[i]);
		for (int slot = 2; slot >= 0; --slot) {
			if (joint < 0 || (slot == 2 && def.boneSegments[joint] < 0)) {
				throw std::invalid_argument("Expected a physical foot with a two-bone leg: " + settings.Feet[i]);
			}
			if (i && std::ranges::find(mLegs[0].chain, joint) != mLegs[0].chain.end()) {
				throw std::invalid_argument("Overlapping balance legs");
			}
			mLegs[i].chain[slot] = joint;
			joint = rig.joints()[joint].parentIndex;
		}
	}
	mConfig = settings;
	mDefinition = &def;
	mReactions.assign(def.segments.size(), 0);
}
void RagdollBalance::clear() {
	*this = RagdollBalance {};
}
float RagdollBalance::reaction(size_t segment) const {
	return segment < mReactions.size() ? mReactions[segment] : 0.f;
}
void RagdollBalance::hit(size_t segment, float impulse) {
	if (!mDefinition || segment >= mReactions.size() || impulse < mConfig.ImpactImpulse || !std::isfinite(impulse)) {
		return;
	}
	const float mass = mDefinition->segments[segment].body.mass;
	const float response = std::clamp(impulse / (mass * mConfig.ImpactSpeed * 2), 0.f, 1.f);
	mReactions[segment] = std::max(mReactions[segment], response);
	if (impulse >= mReport.hitImpulse) {
		mReport.hitBone = static_cast<int>(mDefinition->segments[segment].bone);
		mReport.hitImpulse = impulse;
	}
}
void RagdollBalance::observe(const PHYSICS::World& world, std::span<const PHYSICS::Id> bodies, float dt) {
	if (!mDefinition || bodies.size() != mReactions.size()) {
		return;
	}
	const float decay = std::exp(-4.f * dt / mConfig.RecoveryTime);
	mReport.hitImpulse *= decay;
	if (mReport.hitImpulse < mConfig.ImpactImpulse * .01f) {
		mReport.hitBone = -1;
		mReport.hitImpulse = 0;
	}
	float mass = 0;
	Vec center {};
	Vec velocity {};
	for (size_t i = 0; i < bodies.size(); ++i) {
		auto found = world.bodies().find(bodies[i]);
		if (found == world.bodies().end()) {
			return;
		}
		const auto* b = &found->second;
		mReactions[i] *= decay;
		mass += b->getMass();
		center += b->getPosition() * b->getMass();
		velocity += b->getVelocity() * b->getMass();
	}
	if (mass <= 0) {
		return;
	}
	velocity *= 1.f / mass;
	// Compare the post-impulse and post-solver samples. Consume the stronger
	// planar motion once, even if the drive damps a push within a single tick.
	if (!mMeasured || horizontal(velocity).squareMagnitude() > horizontal(mVelocity).squareMagnitude()) {
		mCenter = center * (1.f / mass);
		mVelocity = velocity;
		mMeasured = true;
	}
	if (dt == 0) {
		return;
	}
	// Impacts already include the solver impulse. Only modulate the drive and
	// the visible contribution of the struck segment; never apply the impulse twice.
	for (const auto& event : world.impacts()) {
		if (event.closingSpeed < mConfig.ImpactSpeed || event.normalImpulse < mConfig.ImpactImpulse) {
			continue;
		}
		auto a = std::ranges::find(bodies, event.bodyA);
		auto b = std::ranges::find(bodies, event.bodyB);
		if ((a == bodies.end()) == (b == bodies.end())) {
			continue;
		}
		const bool first = a != bodies.end();
		const size_t index = static_cast<size_t>((first ? a : b) - bodies.begin());
		const Vec normal = first ? -event.normal : event.normal;
		const int bone = static_cast<int>(mDefinition->segments[index].bone);
		if (!mConfig.Feet.empty() && normal.y > .65f && (bone == mLegs[0].chain[2] || bone == mLegs[1].chain[2])) {
			continue;
		}
		hit(index, event.normalImpulse);
	}
}
void RagdollBalance::cancel() {
	mReport.phase = BalancePhase::Standing;
	mReport.progress = 0;
	mReport.swingBone = -1;
	mReport.excess = 0;
	mElapsed = 0;
	mReady = 0;
	mCooldown = 0;
}
bool RagdollBalance::plan(const PHYSICS::World& world, const PHYSICS::CHARACTER::Motor& motor) {
	using namespace PHYSICS::CHARACTER;
	const auto origin = motor.capsule.feet;
	const Vec a = horizontal(mLegs[0].ankle);
	const Vec edge = horizontal(mLegs[1].ankle) - a;
	// Linear inverted pendulum extrapolation, bounded by the available swing time.
	const float height = std::max(.05f, mCenter.y - origin.y);
	const float horizon = std::min(.5f * mConfig.StepDuration, std::sqrt(height / std::max(.1f, -world.settings.gravity.y)));
	const auto predicted = horizontal(mCenter + mVelocity * horizon);
	const auto closest = a + edge * std::clamp((predicted - a).dot(edge) / std::max(1.e-6f, edge.squareMagnitude()), 0.f, 1.f);
	const auto delta = predicted - closest;
	const float length = delta.magnitude();
	mReport.excess = std::max(0.f, length - mConfig.SupportRadius);
	if (mReport.excess < mConfig.StepThreshold) {
		return false;
	}
	// A distant capture point is outside a single step. Don't move the capsule
	// under a falling puppet and inadvertently cancel the fall threshold.
	mCooldown = mConfig.StepDuration;
	if (mReport.excess > 2 * mConfig.MaxStep) {
		mCooldown += mConfig.SettleTime;
		return false;
	}
	const auto direction = delta * (1.f / length);
	const float distance = std::min(mConfig.MaxStep, mReport.excess);
	auto filter = motor.filter;
	filter.staticsOnly = true;
	const auto supported = [&](Vec point) {
		auto hit = raycast(world, { point.x, origin.y + .12f, point.z }, { 0, -.24f, 0 }, filter);
		return hit && hit.normal.y >= motor.slopeCos && std::abs(hit.point.y - origin.y) < .04f;
	};
	const auto footprint = [&](Vec point) {
		const float radius = mConfig.SupportRadius * .65f;
		const Vec x { radius, 0, 0 };
		const Vec z { 0, 0, radius };
		return supported(point) && supported(point + x) && supported(point - x) && supported(point + z) && supported(point - z);
	};
	for (auto& leg : mLegs) {
		if (!footprint(leg.ankle)) {
			++mReport.blocked;
			return false;
		}
	}
	for (float factor : { 1.f, .75f, .5f }) {
		const Vec displacement = direction * (distance * factor);
		if (sweep(world, motor.capsule, displacement, filter) || !supported(origin + displacement)) {
			continue;
		}
		bool safe = true;
		for (const auto& leg : mLegs) {
			const auto end = leg.ankle + displacement;
			if (!footprint(end) || !footprint(leg.ankle + displacement * .5f)
				|| PHYSICS::QUERY::sphereSweep(world, leg.ankle + Vec { 0, mConfig.Lift, 0 }, .055f, displacement, filter)) {
				safe = false;
				break;
			}
		}
		if (!safe) {
			continue;
		}
		mLeading = edge.dot(direction) > 0 ? 1 : 0;
		mOrigin = origin;
		mOffset = displacement;
		for (auto& leg : mLegs) {
			leg.start = leg.ankle;
		}
		mReport.phase = BalancePhase::Catch;
		mReport.destination = mLegs[mLeading].start + mOffset;
		mReport.stepLength = displacement.magnitude();
		mElapsed = 0;
		return true;
	}
	++mReport.blocked;
	return false;
}
void RagdollBalance::advance(const PHYSICS::World& world, PHYSICS::CHARACTER::Motor& motor, bool stationary, float dt) {
	if (!mDefinition || mConfig.Feet.empty() || !mMeasured || !mSampled) {
		return;
	}
	mMeasured = false;
	if (!stationary || !motor.grounded || horizontal(motor.velocity).magnitude() > .18f || !(dt > 0 && dt <= .1f)) {
		cancel();
		return;
	}
	mReady += dt;
	mCooldown = std::max(0.f, mCooldown - dt);
	if (mReport.phase == BalancePhase::Standing && (mReady < mConfig.SettleTime || mCooldown > 0 || !plan(world, motor))) {
		return;
	}
	mElapsed += dt;
	const float swing = mConfig.StepDuration;
	if (mElapsed >= 2 * swing + mConfig.SettleTime) {
		++mReport.steps;
		cancel();
		return;
	}
	const float phase = mElapsed / swing;
	const auto displacement = horizontal(mOrigin + mOffset * smooth(.5f * phase) - motor.capsule.feet);
	if (displacement.squareMagnitude() > 1.e-10f) {
		if (PHYSICS::CHARACTER::sweep(world, motor.capsule, displacement, motor.filter)) {
			++mReport.blocked;
			cancel();
			return;
		}
		motor.capsule.feet += displacement;
	}
	if (phase < 2) {
		mReport.phase = phase < 1 ? BalancePhase::Catch : BalancePhase::Gather;
		const int leg = phase < 1 ? mLeading : 1 - mLeading;
		mReport.swingBone = mLegs[leg].chain[2];
		mReport.progress = phase < 1 ? phase : phase - 1;
		mReport.destination = mLegs[leg].start + mOffset;
	}
	else {
		mReport.phase = BalancePhase::Settle;
		mReport.progress = (mElapsed - 2 * swing) / mConfig.SettleTime;
		mReport.swingBone = -1;
	}
}
void RagdollBalance::apply(Pose& pose, const RagdollFrame& root, bool presentation) {
	if (!mDefinition || mConfig.Feet.empty()) {
		return;
	}
	if (presentation && mReport.phase == BalancePhase::Standing) {
		return;
	}
	auto* rig = mDefinition->skeleton.get();
	if (pose.numKeyframes != rig->joints().size()) {
		throw std::invalid_argument("Balance pose/rig mismatch");
	}
	const float units = mDefinition->unitsToMeters;
	AnimLocalTransform localTransform(rig);
	AnimGlobalTransform globalTransform(rig);
	auto* local = localTransform.generateTransforms(&pose);
	auto* global = globalTransform.generateTransforms(local);
	for (auto& leg : mLegs) {
		if (!presentation) {
			leg.ankle = root.position + root.rotation * ((global->transforms[leg.chain[2]] * Vec {}) * units);
		}
	}
	if (!presentation) {
		mSampled = true;
	}
	if (mReport.phase == BalancePhase::Standing) {
		return;
	}
	const float phase = mElapsed / mConfig.StepDuration;
	const float release = mReport.phase == BalancePhase::Settle ? smooth(mReport.progress) : 0.f;
	const auto inverse = MATH::QuaternionF::Conjugate(root.rotation);
	const bool leading = phase < 1.f;
	const int stance = leading ? 1 - mLeading : mLeading;
	std::array<Vec, 2> targets {};
	for (int i = 0; i < 2; ++i) {
		const float t = smooth(phase - (i == mLeading ? 0.f : 1.f));
		Vec point = mLegs[i].start + mOffset * t;
		point.y += mConfig.Lift * (4 * t * (1 - t));
		targets[i] = (inverse * (point - root.position)) * (1.f / units);
	}
	Vec shift {};
	if (!presentation) {
		// Transfer weight to the stance side, leaving reserve knee flexion.
		const Vec support = mLegs[stance].start + (leading ? Vec {} : mOffset);
		const float load = std::sin(MATH::PI * std::min(phase, 2.f));
		const Vec error = horizontal(support - mCenter);
		const float radius = .3f * mConfig.SupportRadius;
		Vec correction = error * (load * load * radius / std::max(radius, error.magnitude()));
		correction.y = -.22f * mConfig.Lift * std::sin(.5f * MATH::PI * std::min(phase, 2.f));
		shift = (inverse * correction) * (1.f / units);
	}
	// A hit can move the blended hip beyond the length of the stance leg.
	// Project the hip back inside its reach before solving the knees. Give
	// priority to the planted foot, limiting visual separation from the bodies.
	const auto position = [&](int bone) { return global->transforms[bone] * Vec {}; };
	for (int i : { 1 - stance, stance }) {
		const auto& chain = mLegs[i].chain;
		const auto hip = position(chain[0]);
		const auto knee = position(chain[1]);
		const float reach = ((knee - hip).magnitude() + (position(chain[2]) - knee).magnitude()) * .999f;
		const Vec offset = targets[i] - hip - shift;
		const float length = offset.magnitude();
		if (length > reach) {
			shift += offset * (1.f - reach / length);
		}
	}
	const float maxShift = .4f * mConfig.MaxStep / units;
	shift *= (1.f - release) * maxShift / std::max(maxShift, shift.magnitude());
	if (shift.squareMagnitude() > 1.e-14f) {
		const int pelvis = mDefinition->segments[mDefinition->pelvis].bone;
		const int parent = rig->joints()[pelvis].parentIndex;
		const auto frame = parent < 0 ? MATH::Matrix4f::Identity : global->transforms[parent];
		const auto delta = MATH::Matrix4f::Inverse(frame) * MATH::Vector4f(shift, 0.f);
		pose.keyframes[pelvis].translation += Vec { delta.x, delta.y, delta.z };
		local = localTransform.generateTransforms(&pose);
		global = globalTransform.generateTransforms(local);
	}
	for (int i = 0; i < 2; ++i) {
		const auto& leg = mLegs[i];
		IK::Goal goal;
		goal.target = targets[i];
		goal.weight = 1.f - release;
		goal.preserveTipRotation = true;
		IK::solve(*rig, leg.chain, goal, *local, *global, &pose);
	}
}
}
#endif
