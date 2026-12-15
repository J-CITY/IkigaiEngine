#pragma once
#include "mathModule/math.h"
#include <optional>

namespace IKIGAI::SKELETON {
struct WarpTarget {
	MATH::Vector3f position {};
	std::optional<float> headingDegrees {};
	MATH::Vector3f authoredDisplacement {};
	float durationSeconds = 0.f;
	float maxCorrectionMeters = 1.f;
	float maxTurnDegrees = 90.f;
};
struct WarpStep {
	MATH::Vector3f translation {};
	float headingDegrees = 0.f;
};
class MotionWarping {
public:
	void begin(const WarpTarget& target);
	void cancel();
	bool active() const;
	WarpStep advance(MATH::Vector3f position, float headingDegrees, MATH::Vector3f localDelta, float dt);

private:
	WarpTarget mTarget {};
	double mElapsed = 0.;
	float mStartHeading = 0.f;
	float mTurn = 0.f;
	MATH::Vector3f mCorrection {};
};
}
