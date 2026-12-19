#pragma once
#if USE_PHYSICS_3D
#include "ragdollBalance.h"
#include "ragdollDefinition.h"
#include "skeletalModule/iAnimationPlayable.h"
#include <optional>

namespace IKIGAI::SKELETON {
// A zero frequency keeps ordinary passive ragdolls unchanged.
struct ActiveRagdollSettings {
	float FrequencyHz = 0.f;
	float DampingRatio = 1.f;
	float MaxAcceleration = 85.f;
	float MaxTorque = 80.f;
	float PhysicsBlend = .5f;
	float FallDistance = .32f;
	float FallDelay = .08f;
	BalanceSettings Balance {};
	template <class C> static auto serde(C& c, ActiveRagdollSettings& value) {
		using Self = ActiveRagdollSettings;
		using serde::attribute::default_;
		serde::serde_struct(c, value)
			.field(&Self::FrequencyHz, "FrequencyHz", default_ { 0.f })
			.field(&Self::DampingRatio, "DampingRatio", default_ { 1.f })
			.field(&Self::MaxAcceleration, "MaxAcceleration", default_ { 85.f })
			.field(&Self::MaxTorque, "MaxTorque", default_ { 80.f })
			.field(&Self::PhysicsBlend, "PhysicsBlend", default_ { .5f })
			.field(&Self::FallDistance, "FallDistance", default_ { .32f })
			.field(&Self::FallDelay, "FallDelay", default_ { .08f })
			.field(&Self::Balance, "Balance", default_ { BalanceSettings {} });
	}
	void validate() const;
};
struct RagdollFrame {
	MATH::Vector3f position {};
	MATH::QuaternionF rotation {};
};
// Per-character state; definitions are shared, simulation handles never are.
class RagdollInstance final : public IAnimationPlayable {
public:
	explicit RagdollInstance(std::shared_ptr<const RagdollDefinition>);
	~RagdollInstance() override;
	RagdollInstance(const RagdollInstance&) = delete;
	RagdollInstance& operator=(const RagdollInstance&) = delete;
	void activate(std::shared_ptr<PHYSICS::World>, const Pose&, RagdollFrame root, const Pose* previous = nullptr,
		const RagdollFrame* previousRoot = nullptr, float sampleDt = 0);
	void reset();
	bool simulated() const;
	void capture(float fixedDt = 0);
	void relocate(RagdollFrame root);
	void interpolate(float alpha);
	void drive(const Pose& target, float dt, float frequencyHz, float dampingRatio, float maxTorque, float physicsBlend);
	void follow(const Pose& target, RagdollFrame root, float dt, const ActiveRagdollSettings& settings);
	void stopFollowing();
	void push(MATH::Vector3f impulse);
	float trackingError() const;
	RagdollBalance& balance() {
		return mBalance;
	}
	void applyImpulse(std::size_t segment, MATH::Vector3f impulse, MATH::Vector3f worldPoint);
	void update(float) override;
	Pose* getPose() override;
	std::unique_ptr<IAnimationPlayable> clone() const override;
	RagdollFrame root() const;
	RagdollFrame simulationRoot() const;
	float boundsRadius() const;
	const std::vector<PHYSICS::Id>& bodies() const;
	const RagdollDefinition& definition() const;
	static std::vector<RagdollFrame> modelFrames(const Skeleton&, const Pose&, float unitsToMeters);

private:
	void resume();
	void releaseBodies();
	void updateRest(const PHYSICS::World& world, float dt);
	RagdollBalance mBalance {};
	bool mFrozen = false;
	bool mDriven = false;
	float mRestTime = 0.f;
	std::shared_ptr<const RagdollDefinition> mDefinition {};
	std::weak_ptr<PHYSICS::World> mWorld {};
	std::vector<PHYSICS::Id> mBodies {};
	std::vector<PHYSICS::Id> mJoints {};
	std::vector<RagdollFrame> mPrevious {};
	std::vector<RagdollFrame> mCurrent {};
	std::optional<RagdollFrame> mAnchor {};
	std::vector<RagdollFrame> mTargets {};
	Pose mReference {};
	Pose mOutput {};
	RagdollFrame mRoot {};
	RagdollFrame mSimulationRoot {};
	MATH::Vector3f mPelvisOffset {};
	float mBoundsRadius = 0;
	float mPhysicsBlend = 1.f;
};
}
#endif
