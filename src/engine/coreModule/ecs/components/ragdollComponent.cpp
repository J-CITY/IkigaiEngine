#include "ragdollComponent.h"
#if USE_PHYSICS_3D
#include "characterMotorComponent.h"
#include "coreModule/ecs/object.h"
#include "skeletalAnimationComponent.h"
#include "skeletalComponent.h"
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
	mActivateRequested = true;
	mResetRequested = false;
	mRecovery.reset();
}
void RagdollComponent::recoverAt(MATH::Vector3f feet, float headingDegrees, float durationSeconds) {
	if (state() != RagdollState::Simulated || !PHYSICS_COMMON::finite(feet) || !std::isfinite(headingDegrees) || !std::isfinite(durationSeconds)
		|| durationSeconds <= 0) {
		throw std::invalid_argument("Recovery requires a simulated ragdoll and a valid landing frame and duration");
	}
	mRecovery = Recovery { feet, headingDegrees, durationSeconds };
	mResetRequested = false;
}
SKELETON::RagdollFrame RagdollComponent::presentationRoot(SKELETON::RagdollFrame simulated) const {
	if (!mRecovery) {
		return simulated;
	}
	const auto& recovery = *mRecovery;
	const float weight = SKELETON::CHARACTER::smooth(0, 1, recovery.elapsed / recovery.duration);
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
void RagdollComponent::applyImpulse(std::size_t segment, MATH::Vector3f impulse, MATH::Vector3f point) {
	if (!PHYSICS_COMMON::finite(impulse) || !PHYSICS_COMMON::finite(point)) {
		throw std::invalid_argument("Invalid ragdoll impulse");
	}
	mImpulses.push_back({ segment, impulse, point });
}
bool RagdollComponent::ownsBody(PHYSICS::Id body) const {
	return mInstance && std::ranges::find(mInstance->bodies(), body) != mInstance->bodies().end();
}
RagdollState RagdollComponent::state() const {
	return mInstance && mInstance->simulated() ? RagdollState::Simulated : RagdollState::Animated;
}
const std::string& RagdollComponent::lastError() const {
	return mLastError;
}
void RagdollComponent::release(bool preservePlayback) {
	if (mInstance) {
		if (auto skeleton = obj->getComponent<SkeletalComponent>()) {
			skeleton->clearPoseOverride(mInstance.get());
		}
		if (!preservePlayback) {
			obj->tryGetTransform()->setLocalPosition(mSavedLocalPosition);
			obj->tryGetTransform()->setLocalRotation(mSavedLocalRotation);
		}
		if (mMotor) {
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
		if (!preservePlayback) {
			if (auto graph = obj->getComponent<SkeletalStateGraphComponent>()) {
				graph->onDisable();
			}
			else if (auto animator = obj->getComponent<SkeletalAnimationComponent>(); animator && !animator->getStateGraph().empty()) {
				animator->setAnimation(animator->getStateGraph());
			}
		}
	}
	mRecovery.reset();
	mInstance.reset();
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
