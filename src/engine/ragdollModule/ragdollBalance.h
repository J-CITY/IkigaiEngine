#pragma once
#if USE_PHYSICS_3D
#include "physicsModule/characterMotor.h"
#include "ragdollDefinition.h"
#include <array>
#include <span>
namespace IKIGAI::SKELETON {
struct RagdollFrame;
struct BalanceSettings {
	std::vector<std::string> Feet {};
	float SupportRadius = .115f;
	float StepThreshold = .12f;
	float MaxStep = .34f;
	float Lift = .115f;
	float StepDuration = .24f;
	float SettleTime = .25f;
	float ImpactSpeed = 1.2f;
	float ImpactImpulse = 2.5f;
	float RecoveryTime = .35f;
	template <class C> static auto serde(C& c, BalanceSettings& v) {
		using Self = BalanceSettings;
		using serde::attribute::default_;
		serde::serde_struct(c, v)
			.field(&Self::Feet, "Feet", default_ { std::vector<std::string> {} })
			.field(&Self::SupportRadius, "SupportRadius", default_ { .115f })
			.field(&Self::StepThreshold, "StepThreshold", default_ { .12f })
			.field(&Self::MaxStep, "MaxStep", default_ { .34f })
			.field(&Self::Lift, "Lift", default_ { .115f })
			.field(&Self::StepDuration, "StepDuration", default_ { .24f })
			.field(&Self::SettleTime, "SettleTime", default_ { .25f })
			.field(&Self::ImpactSpeed, "ImpactSpeed", default_ { 1.2f })
			.field(&Self::ImpactImpulse, "ImpactImpulse", default_ { 2.5f })
			.field(&Self::RecoveryTime, "RecoveryTime", default_ { .35f });
	}
	void validate() const;
};
enum class BalancePhase { Standing, Catch, Gather, Settle };
struct BalanceReport {
	BalancePhase phase = BalancePhase::Standing;
	float excess = 0;
	float progress = 0;
	float stepLength = 0;
	int swingBone = -1;
	int hitBone = -1;
	float hitImpulse = 0;
	unsigned steps = 0;
	unsigned blocked = 0;
	MATH::Vector3f destination {};
};
class RagdollBalance {
public:
	void configure(const RagdollDefinition&, const BalanceSettings&);
	void clear();
	void observe(const PHYSICS::World&, std::span<const PHYSICS::Id> bodies, float dt);
	void hit(size_t segment, float impulse);
	float reaction(size_t segment) const;
	void advance(const PHYSICS::World&, PHYSICS::CHARACTER::Motor&, bool stationary, float dt);
	void apply(Pose&, const RagdollFrame&, bool presentation);
	const BalanceReport& report() const {
		return mReport;
	}

private:
	using Vec = MATH::Vector3f;
	struct Leg {
		std::array<int, 3> chain {};
		Vec ankle {};
		Vec start {};
	};
	void cancel();
	bool plan(const PHYSICS::World&, const PHYSICS::CHARACTER::Motor&);
	const RagdollDefinition* mDefinition = nullptr;
	BalanceSettings mConfig {};
	BalanceReport mReport {};
	std::array<Leg, 2> mLegs {};
	std::vector<float> mReactions {};
	Vec mCenter {};
	Vec mVelocity {};
	Vec mOffset {};
	Vec mOrigin {};
	float mReady = 0;
	float mElapsed = 0;
	float mCooldown = 0;
	int mLeading = 0;
	bool mMeasured = false;
	bool mSampled = false;
};
}
#endif
