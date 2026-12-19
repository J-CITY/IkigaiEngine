#pragma once
#include "poseIK.h"
#include <memory>
#include <serdepp/attribute/default.hpp>
#include <serdepp/serde.hpp>

namespace IKIGAI::SKELETON::IK {
struct BodyMass {
	std::string Joint {};
	float Mass = 1.f;
	template <class C> static auto serde(C& context, BodyMass& value) {
		serde::serde_struct(context, value).field(&BodyMass::Joint, "Joint").field(&BodyMass::Mass, "Mass", serde::attribute::default_ { 1.f });
	}
};
struct BodyLimb {
	std::string Start {};
	std::string Tip {};
	int ContactBit = -1;
	float MaxStretch = 1.f;
	float MaxBend = 175.f;
	float MinBend = 0.f;
	float Lag = 0.f;
	float MaxLag = .12f;
	float StretchFrequency = 8.f;
	bool PreserveRotation = true;
	template <class C> static auto serde(C& context, BodyLimb& value) {
		serde::serde_struct(context, value)
			.field(&BodyLimb::Start, "Start")
			.field(&BodyLimb::Tip, "Tip")
			.field(&BodyLimb::ContactBit, "ContactBit", serde::attribute::default_ { -1 })
			.field(&BodyLimb::MaxStretch, "MaxStretch", serde::attribute::default_ { 1.f })
			.field(&BodyLimb::MaxBend, "MaxBend", serde::attribute::default_ { 175.f })
			.field(&BodyLimb::MinBend, "MinBend", serde::attribute::default_ { 0.f })
			.field(&BodyLimb::Lag, "Lag", serde::attribute::default_ { 0.f })
			.field(&BodyLimb::MaxLag, "MaxLag", serde::attribute::default_ { .12f })
			.field(&BodyLimb::StretchFrequency, "StretchFrequency", serde::attribute::default_ { 8.f })
			.field(&BodyLimb::PreserveRotation, "PreserveRotation", serde::attribute::default_ { true });
	}
};
struct BodySettings {
	std::string Pelvis {};
	std::string Chest {};
	std::vector<BodyMass> Masses {};
	std::vector<BodyLimb> Limbs {};
	float Frequency = 3.f;
	float Damping = .8f;
	float MaxShift = .12f;
	float MaxLean = 14.f;
	float SupportRadius = .09f;
	float Balance = .6f;
	float Inertia = .5f;
	float Landing = .35f;
	float Gravity = 9.81f;
	float MaxAcceleration = 30.f;
	float TeleportDistance = 1.5f;
	int Iterations = 5;
	template <class C> static auto serde(C& context, BodySettings& value) {
		serde::serde_struct(context, value)
			.field(&BodySettings::Pelvis, "Pelvis")
			.field(&BodySettings::Chest, "Chest")
			.field(&BodySettings::Masses, "Masses")
			.field(&BodySettings::Limbs, "Limbs")
			.field(&BodySettings::Frequency, "Frequency", serde::attribute::default_ { 3.f })
			.field(&BodySettings::Damping, "Damping", serde::attribute::default_ { .8f })
			.field(&BodySettings::MaxShift, "MaxShift", serde::attribute::default_ { .12f })
			.field(&BodySettings::MaxLean, "MaxLean", serde::attribute::default_ { 14.f })
			.field(&BodySettings::SupportRadius, "SupportRadius", serde::attribute::default_ { .09f })
			.field(&BodySettings::Balance, "Balance", serde::attribute::default_ { .6f })
			.field(&BodySettings::Inertia, "Inertia", serde::attribute::default_ { .5f })
			.field(&BodySettings::Landing, "Landing", serde::attribute::default_ { .35f })
			.field(&BodySettings::Gravity, "Gravity", serde::attribute::default_ { 9.81f })
			.field(&BodySettings::MaxAcceleration, "MaxAcceleration", serde::attribute::default_ { 30.f })
			.field(&BodySettings::TeleportDistance, "TeleportDistance", serde::attribute::default_ { 1.5f })
			.field(&BodySettings::Iterations, "Iterations", serde::attribute::default_ { 5 });
	}
};

// Positions in model space (rig units). Velocities and impulses in local axes,
// metres per second and newton seconds. The caller owns the unmodified pose.
struct BodyInput {
	MATH::Vector3f velocity {};
	float yawDeltaDegrees = 0;
	float landingSpeed = 0;
	bool grounded = true;
	std::optional<uint8_t> contacts {};
};
struct BodyPin {
	MATH::Vector3f target {};
	std::optional<MATH::Vector3f> pole {};
	float weight = 1;
	bool support = false;
};
struct LimbResult {
	int tip = -1;
	MATH::Vector3f position {};
	float lengthRatio = 1;
	float errorMeters = 0;
	bool supporting = false;
};
struct BodyResult {
	MATH::Vector3f center {};
	MATH::Vector3f support {};
	MATH::Vector3f shiftMeters {};
	float leanDegrees = 0;
	float imbalanceMeters = 0;
	size_t supportCount = 0;
	std::vector<LimbResult> limbs {};
};
class BodyDynamics {
public:
	BodyDynamics(std::shared_ptr<Skeleton> skeleton, const BodySettings& settings, float unitsToMeters);
	~BodyDynamics();
	BodyDynamics(const BodyDynamics&) = delete;
	BodyDynamics& operator=(const BodyDynamics&) = delete;
	void reset();
	void impulse(MATH::Vector3f newtonSeconds);
	void pin(size_t limb, std::optional<BodyPin> target);
	void update(Pose& pose, const BodyInput& input, float dt);
	const BodyResult& result() const {
		return mResult;
	}

private:
	struct State;
	std::unique_ptr<State> mState {};
	BodyResult mResult {};
};
}
