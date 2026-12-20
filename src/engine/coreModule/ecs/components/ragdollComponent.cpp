#include "ragdollComponent.h"
#if USE_PHYSICS_3D
#include "characterMotorComponent.h"
#include "coreModule/ecs/object.h"
#include "sceneModule/scene.h"
#include "skeletalAnimationComponent.h"
#include "skeletalComponent.h"
#include "skeletalModule/animationInstance.h"
#include "skeletalModule/characterAnimation.h"
#include "skeletalStateGraphComponent.h"
#include "traversalComponent.h"
#include <algorithm>

namespace IKIGAI::ECS {
RagdollComponent::RagdollComponent(UTILS::Ref<Object> owner)
	: ComponentBase(owner) {
	__NAME__ = "RagdollComponent";
	settings.Type = GetType<RagdollComponent>();
}
RagdollComponent::RagdollComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: RagdollComponent(owner) {
	settings = static_cast<const Descriptor&>(descriptor);
	settings.Active.validate();
	if (!std::isfinite(settings.JumpLandingGrace) || settings.JumpLandingGrace < 0) {
		throw std::invalid_argument("JumpLandingGrace must be finite and nonnegative");
	}
	if (!std::isfinite(settings.GetUpDuration) || settings.GetUpDuration < 0
		|| (settings.GetUpDuration > 0 && settings.GetUpDuration <= 2 * settings.RecoveryBlend)) {
		throw std::invalid_argument("GetUpDuration must be zero or longer than both recovery blends");
	}
	if (!std::isfinite(settings.ActiveSecondsAfterImpulse) || settings.ActiveSecondsAfterImpulse < 0
		|| (settings.ActiveSecondsAfterImpulse > 0 && settings.Active.FrequencyHz <= 0)) {
		throw std::invalid_argument("Invalid impulse tracking duration");
	}
	if (settings.Active.FrequencyHz > 0 && (settings.Motor.empty() || settings.Definition.empty())) {
		throw std::invalid_argument("Active ragdoll requires a motor and definition");
	}
}
RagdollComponent::~RagdollComponent() {
	release();
}
RagdollComponent::Descriptor RagdollComponent::getDescriptor() const {
	return settings;
}
void RagdollComponent::recordTimelinePose(SKELETON::IAnimationPlayable& pose, double seconds) {
	if (mTimelinePose == &pose && seconds == mTimelineTime) {
		return;
	}
	// Timeline runs on the presentation clock, independently of fixed physics ticks.
	mTimelineSampleDt = mTimelinePose && seconds > mTimelineTime ? static_cast<float>(seconds - mTimelineTime) : 0.f;
	mPreviousPose = mCurrentPose;
	mPreviousRoot = mCurrentRoot;
	mCurrentPose = *pose.getPose();
	const auto transform = obj->tryGetTransform();
	mCurrentRoot = { transform->getWorldPosition(), transform->getWorldRotation() };
	mSamples = mTimelineSampleDt > 0.f ? 2u : 1u;
	mTimelinePose = &pose;
	mTimelineTime = seconds;
}
void RagdollComponent::clearTimelinePose(const SKELETON::IAnimationPlayable* owner) {
	if (mTimelinePose && mTimelinePose == owner) {
		mTimelinePose = nullptr;
		mSamples = 0;
	}
}
void RagdollComponent::activate() {
	mGetUp.reset();
	mActivateRequested = true;
	mResetRequested = false;
	mRecovery.reset();
}
void RagdollComponent::recoverAt(MATH::Vector3f feet, float headingDegrees, float durationSeconds) {
	if (state() != RagdollState::Simulated || !PHYSICS_COMMON::finite(feet) || !std::isfinite(headingDegrees) || !std::isfinite(durationSeconds)
		|| durationSeconds <= 0) {
		throw std::invalid_argument("Recovery requires a simulated ragdoll and a valid landing frame and duration");
	}
	mGetUp.reset();
	mRecovery = Recovery { feet, headingDegrees, durationSeconds };
	mResetRequested = false;
}
MATH::Vector3f RagdollComponent::pelvisPosition() const {
	if (!mDefinition || !mInstance || !mInstance->simulated()) {
		return mCurrentRoot.position;
	}
	const auto frame = mInstance->root();
	const auto joint = mDefinition->segments[mDefinition->pelvis].bone;
	const auto bones = SKELETON::RagdollInstance::modelFrames(*mDefinition->skeleton, *mInstance->getPose(), mDefinition->unitsToMeters);
	return frame.position + frame.rotation * bones[joint].position;
}
bool RagdollComponent::tryGetUp() {
	using Vec = MATH::Vector3f;
	using Quat = MATH::QuaternionF;
	if (!mMotor || !obj->getScene() || state() != RagdollState::Simulated || mRecovery || mGetUpClips.empty()) {
		return false;
	}
	auto& motor = static_cast<CharacterMotorComponent&>(*mMotor);
	const auto& world = obj->getScene()->physics3d();
	const auto root = mInstance->root();
	const auto& rig = *mDefinition->skeleton;
	const auto pelvis = mDefinition->segments[mDefinition->pelvis].bone;
	const auto current = SKELETON::RagdollInstance::modelFrames(rig, *mInstance->getPose(), mDefinition->unitsToMeters);
	const Vec hip = root.position + root.rotation * current[pelvis].position;
	auto filter = motor.motor.filter;
	filter.staticsOnly = true;
	const auto ground = PHYSICS::QUERY::raycast(world, hip + Vec { 0, .1f, 0 }, { 0, -1.45f, 0 }, filter);
	if (!ground || ground.normal.y < motor.motor.slopeCos) {
		return false;
	}
	auto capsule = motor.motor.capsule;
	capsule.feet = ground.point + Vec { 0, .003f, 0 };
	if (PHYSICS::CHARACTER::overlaps(world, capsule, filter)) {
		return false;
	}
	// Fit the horizontal rotation of each entry pose to the simulated body
	// around the pelvis. Use all segments, including the side-lying poses.
	float minimum = std::numeric_limits<float>::infinity();
	float heading = 0;
	std::shared_ptr<SKELETON::AnimSample> best;
	for (const auto& playable : mGetUpClips) {
		auto sample = std::static_pointer_cast<SKELETON::AnimSample>(playable);
		sample->seek(0);
		const auto entry = SKELETON::RagdollInstance::modelFrames(rig, *sample->getPose(), mDefinition->unitsToMeters);
		float dot = 0, cross = 0;
		for (const auto& segment : mDefinition->segments) {
			auto a = entry[segment.bone].position - entry[pelvis].position;
			auto b = root.rotation * (current[segment.bone].position - current[pelvis].position);
			dot += a.x * b.x + a.z * b.z;
			cross += a.z * b.x - a.x * b.z;
		}
		float angle = std::atan2(cross, dot) * 180.f / MATH::PI;
		const Quat yaw(Vec { 0, angle, 0 });
		float cost = 0;
		for (const auto& segment : mDefinition->segments) {
			auto a = yaw * (entry[segment.bone].position - entry[pelvis].position);
			auto b = root.rotation * (current[segment.bone].position - current[pelvis].position);
			cost += (a - b).squareMagnitude();
		}
		cost += 1.f - std::abs(Quat::Dot(yaw * entry[pelvis].rotation, root.rotation * current[pelvis].rotation));
		if (cost < minimum) {
			minimum = cost;
			heading = angle;
			best = sample;
		}
	}
	if (!best) {
		return false;
	}
	recoverAt(capsule.feet, heading, settings.GetUpDuration > 0 ? settings.GetUpDuration : best->duration());
	mGetUp = best;
	return true;
}
SKELETON::RagdollFrame RagdollComponent::presentationRoot(SKELETON::RagdollFrame simulated) const {
	if (!mRecovery) {
		return simulated;
	}
	const auto& recovery = *mRecovery;
	const float weight = SKELETON::CHARACTER::smooth(0, 1, recovery.elapsed / (mGetUp ? settings.RecoveryBlend : recovery.duration));
	const auto rotation = MATH::QuaternionF(MATH::Vector3f { 0, recovery.heading, 0 });
	return { MATH::Vector3f::Lerp(simulated.position, recovery.feet, weight),
		MATH::QuaternionF::Normalize(MATH::QuaternionF::Slerp(simulated.rotation, rotation, weight)) };
}
void RagdollComponent::relocate(MATH::Vector3f position, MATH::QuaternionF rotation) {
	if (mInstance) {
		mInstance->relocate({ position, rotation });
	}
}
void RagdollComponent::reset() {
	mResetRequested = true;
	mActivateRequested = false;
	mImpulses.clear();
}
void RagdollComponent::push(MATH::Vector3f worldImpulse) {
	if (!PHYSICS_COMMON::finite(worldImpulse)) {
		throw std::invalid_argument("Invalid ragdoll push");
	}
	if (state() == RagdollState::Active || (state() == RagdollState::Animated && settings.ActiveSecondsAfterImpulse > 0)) {
		mPush += worldImpulse;
	}
}
float RagdollComponent::trackingError() const {
	return mActive && mInstance ? mInstance->trackingError() : 0.f;
}
void RagdollComponent::applyImpulse(std::size_t segment, MATH::Vector3f impulse, MATH::Vector3f point) {
	if (!PHYSICS_COMMON::finite(impulse) || !PHYSICS_COMMON::finite(point)) {
		throw std::invalid_argument("Invalid ragdoll impulse");
	}
	mImpulses.push_back({ segment, impulse, point });
}
bool RagdollComponent::ownsBody(PHYSICS::Id body) const {
	return segmentForBody(body).has_value();
}
const SKELETON::RagdollInstance* RagdollComponent::simulation() const {
	return mInstance.get();
}
std::optional<std::size_t> RagdollComponent::segmentForBody(PHYSICS::Id body) const {
	if (mInstance) {
		const auto& bodies = mInstance->bodies();
		const auto found = std::ranges::find(bodies, body);
		if (found != bodies.end()) {
			return static_cast<std::size_t>(found - bodies.begin());
		}
	}
	return std::nullopt;
}
const SKELETON::RagdollSegment& RagdollComponent::segment(std::size_t index) const {
	if (!mDefinition) {
		throw std::logic_error("Ragdoll has no definition");
	}
	return mDefinition->segments.at(index);
}
RagdollState RagdollComponent::state() const {
	if (!mInstance || !mInstance->simulated()) {
		return RagdollState::Animated;
	}
	return mActive ? RagdollState::Active : RagdollState::Simulated;
}
const std::string& RagdollComponent::lastError() const {
	return mLastError;
}
void RagdollComponent::release(bool preservePlayback) {
	if (mInstance) {
		if (auto skeleton = obj->getComponent<SkeletalComponent>()) {
			skeleton->clearPoseOverride(mInstance.get());
		}
		if (!preservePlayback && !mActive) {
			obj->tryGetTransform()->setLocalPosition(mSavedLocalPosition);
			obj->tryGetTransform()->setLocalRotation(mSavedLocalRotation);
		}
		if (mMotor && !mActive) {
			auto& motor = static_cast<CharacterMotorComponent&>(*mMotor);
			motor.motor.reset(mSavedMotorPosition);
			motor.previous = motor.rendered = mSavedMotorPosition;
			motor.wish = {};
			motor.jump = false;
			motor.remainder = 0;
			if (auto traversal = motor.obj->getComponent<TraversalComponent>()) {
				traversal->traversing = false;
				traversal->poseOffset = {};
			}
		}
		if (!preservePlayback && !mActive) {
			if (auto graph = obj->getComponent<SkeletalStateGraphComponent>()) {
				graph->onDisable();
			}
			else if (auto animator = obj->getComponent<SkeletalAnimationComponent>(); animator && !animator->getStateGraph().empty()) {
				animator->setAnimation(animator->getStateGraph());
			}
		}
	}
	mRecovery.reset();
	mGetUp.reset();
	mInstance.reset();
	mActive = false;
	mActiveRemaining = 0.f;
	mUnbalancedTime = 0;
	mJumpGraceRemaining = 0.f;
	mPush = {};
	mMotor = nullptr;
	mTimelinePose = nullptr;
	mSamples = 0;
	mImpulses.clear();
	mActivateRequested = false;
	mResetRequested = false;
}
void RagdollComponent::onDisable() {
	release();
	mStarted = false;
}
void RagdollComponent::onDestroy() {
	onDisable();
}
}

#include "coreModule/ecs/componentCatalog.h"
namespace {
[[maybe_unused]] const bool kRegisterComponents = [] {
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::RagdollComponent>();
	return true;
}();
}

#endif
