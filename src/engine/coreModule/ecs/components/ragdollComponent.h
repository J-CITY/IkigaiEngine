#pragma once
#if USE_PHYSICS_3D
#include "component.h"
#include "coreModule/ecs/componentReference.h"
#include "ragdollModule/ragdollInstance.h"
#include "resourceModule/ragdollManager.h"
#include <optional>

namespace IKIGAI::ECS {
enum class RagdollState { Animated, Simulated, Active };
class RagdollComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		std::string Definition {};
		ComponentReference Motor {};
		std::vector<std::string> GetUpClips {};
		// Zero preserves each clip's authored duration.
		float GetUpDuration = 0.f;
		float RecoveryBlend = .22f;
		bool StartSimulated = false;
		float DriveFrequencyHz = 0.f;
		float DampingRatio = 1.f;
		float MaxTorque = 100.f;
		float PhysicsBlend = 1.f;
		SKELETON::ActiveRagdollSettings Active {};
		// Zero keeps tracking continuous, positive values wake it on impulses.
		float ActiveSecondsAfterImpulse = 0.f;
		// Positive values suspend tracking-error falls during a jump and for this many seconds after landing.
		float JumpLandingGrace = 0.f;
		template <class C> static auto serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "RagdollComponentType")
				.field(&Descriptor::Definition, "Definition", default_ { std::string {} })
				.field(&Descriptor::Motor, "Motor", default_ { ComponentReference {} })
				.field(&Descriptor::GetUpClips, "GetUpClips", default_ { std::vector<std::string> {} })
				.field(&Descriptor::GetUpDuration, "GetUpDuration", default_ { 0.f })
				.field(&Descriptor::RecoveryBlend, "RecoveryBlend", default_ { .22f })
				.field(&Descriptor::StartSimulated, "StartSimulated", default_ { false })
				.field(&Descriptor::DriveFrequencyHz, "DriveFrequencyHz", default_ { 0.f })
				.field(&Descriptor::DampingRatio, "DampingRatio", default_ { 1.f })
				.field(&Descriptor::MaxTorque, "MaxTorque", default_ { 100.f })
				.field(&Descriptor::PhysicsBlend, "PhysicsBlend", default_ { 1.f })
				.field(&Descriptor::ActiveSecondsAfterImpulse, "ActiveSecondsAfterImpulse", default_ { 0.f })
				.field(&Descriptor::JumpLandingGrace, "JumpLandingGrace", default_ { 0.f })
				.field(&Descriptor::Active, "Active", default_ { SKELETON::ActiveRagdollSettings {} });
		}
	};
	explicit RagdollComponent(UTILS::Ref<Object>);
	RagdollComponent(UTILS::Ref<Object>, const ComponentBase::Descriptor&);
	~RagdollComponent() override;
	Descriptor getDescriptor() const;
	static auto GetMembers() {
		return std::tuple {};
	}
	void activate();
	void recoverAt(MATH::Vector3f feet, float headingDegrees, float durationSeconds);
	bool tryGetUp();
	MATH::Vector3f pelvisPosition() const;
	bool recovering() const {
		return mRecovery.has_value();
	}
	void reset();
	void relocate(MATH::Vector3f position, MATH::QuaternionF rotation);
	void push(MATH::Vector3f worldImpulse);
	float trackingError() const;
	void applyImpulse(std::size_t segment, MATH::Vector3f impulse, MATH::Vector3f worldPoint);
	RagdollState state() const;
	const SKELETON::RagdollInstance* simulation() const;
	bool ownsBody(PHYSICS::Id body) const;
	std::optional<std::size_t> segmentForBody(PHYSICS::Id body) const;
	const SKELETON::RagdollSegment& segment(std::size_t index) const;
	const std::string& lastError() const;
	void onDisable() override;
	void onDestroy() override;
	Descriptor settings {};

private:
	friend class RagdollSystem;
	friend class TimelineSkeletalPlayback;
	void recordTimelinePose(SKELETON::IAnimationPlayable& pose, double seconds);
	void clearTimelinePose(const SKELETON::IAnimationPlayable* owner);
	const SKELETON::IAnimationPlayable* mTimelinePose = nullptr;
	double mTimelineTime = 0.0;
	float mTimelineSampleDt = 0.f;
	struct PendingImpulse {
		std::size_t segment = 0;
		MATH::Vector3f impulse {};
		MATH::Vector3f point {};
	};
	struct Recovery {
		MATH::Vector3f feet {};
		float heading = 0.f;
		float duration = 0.f;
		float elapsed = 0.f;
	};
	std::optional<Recovery> mRecovery {};
	std::vector<std::shared_ptr<SKELETON::IAnimationPlayable>> mGetUpClips {};
	std::shared_ptr<SKELETON::IAnimationPlayable> mGetUp {};

	SKELETON::RagdollFrame presentationRoot(SKELETON::RagdollFrame simulated) const;
	void release(bool preservePlayback = false);
	std::shared_ptr<RESOURCES::RagdollResource> mResource {};
	std::shared_ptr<const SKELETON::RagdollDefinition> mDefinition {};
	std::string mLastError {};
	std::shared_ptr<SKELETON::RagdollInstance> mInstance {};
	std::string mLoadedPath {};
	std::uint64_t mRevision = 0;
	bool mActivateRequested = false;
	bool mResetRequested = false;
	bool mStarted = false;
	bool mActive = false;
	float mActiveRemaining = 0.f;
	float mUnbalancedTime = 0.f;
	float mJumpGraceRemaining = 0.f;
	MATH::Vector3f mPush {};
	std::vector<PendingImpulse> mImpulses {};
	SKELETON::Pose mPreviousPose {};
	SKELETON::Pose mCurrentPose {};
	SKELETON::RagdollFrame mPreviousRoot {};
	SKELETON::RagdollFrame mCurrentRoot {};
	std::uint32_t mSamples = 0;
	MATH::Vector3f mSavedLocalPosition {};
	MATH::QuaternionF mSavedLocalRotation {};
	UTILS::WeakPtr<ComponentBase> mMotor {};
	MATH::Vector3f mSavedMotorPosition {};
	float mFixedDt = 1.f / 60;
	float mRemainder = 0;
};
template <> inline std::string GetType<RagdollComponent>() {
	return "class IKIGAI::ECS::RagdollComponent";
}
template <> inline std::string GetComponentName<RagdollComponent>() {
	return "RagdollComponent";
}
}
#endif
