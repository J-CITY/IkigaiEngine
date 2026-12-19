#pragma once
#include "mathModule/math.h"
#include <cstdint>
#include <optional>

namespace IKIGAI::SKELETON {
struct WarpTarget {
	MATH::Vector3f position {};
	std::optional<float> headingDegrees {};
	MATH::Vector3f authoredDisplacement {};
	float durationSeconds = 0.f;
	float maxCorrectionMeters = 1.f;
	float maxTurnDegrees = 90.f;
	float windowStart = 0.f;
	float windowEnd = 1.f;
};
struct WarpStep {
	MATH::Vector3f translation {};
	float headingDegrees = 0.f;
};
class MotionWarping {
public:
	void begin(const WarpTarget& target);
	bool retarget(MATH::Vector3f position, std::optional<float> headingDegrees);
	void cancel();
	bool active() const;
	uint64_t generation() const {
		return mGeneration;
	}
	WarpStep advance(MATH::Vector3f position, float headingDegrees, MATH::Vector3f localDelta, float dt);

private:
	uint64_t mGeneration = 0;
	WarpTarget mTarget {};
	double mElapsed = 0.;
	float mRetargetTime = 0.f;
	MATH::Vector3f mApplied {};
	float mAppliedTurn = 0.f;
	MATH::Vector3f mOrigin {};
	float mStartHeading = 0.f;
	float mTurn = 0.f;
	MATH::Vector3f mCorrection {};
};
}
