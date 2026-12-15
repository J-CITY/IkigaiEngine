#include "motionWarping.h"
#include "characterAnimation.h"
#include <stdexcept>
namespace IKIGAI::SKELETON {
namespace {
	bool finiteVector(MATH::Vector3f value) {
		return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
	}
	MATH::Vector3f rotateDelta(float heading, MATH::Vector3f delta) {
		return MATH::QuaternionF(MATH::Vector3f { 0, heading, 0 }) * delta;
	}
}
void MotionWarping::begin(const WarpTarget& target) {
	if (!(target.durationSeconds > 0.f && std::isfinite(target.durationSeconds) && target.maxCorrectionMeters >= 0.f
			&& std::isfinite(target.maxCorrectionMeters) && target.maxTurnDegrees >= 0.f && target.maxTurnDegrees <= 180.f
			&& finiteVector(target.position) && finiteVector(target.authoredDisplacement) && std::isfinite(target.headingDegrees.value_or(0.f)))) {
		throw std::invalid_argument("Invalid motion warp target or limits");
	}
	mTarget = target;
	mElapsed = 0.f;
}
void MotionWarping::cancel() {
	mElapsed = mTarget.durationSeconds;
}
bool MotionWarping::active() const {
	return mElapsed < mTarget.durationSeconds;
}
WarpStep MotionWarping::advance(MATH::Vector3f position, float heading, MATH::Vector3f delta, float dt) {
	if (!(std::isfinite(dt) && dt >= 0 && std::isfinite(heading) && finiteVector(position) && finiteVector(delta))) {
		throw std::invalid_argument("Invalid motion warp sample");
	}
	if (!active() || dt == 0) {
		return { rotateDelta(heading, delta), heading };
	}
	if (mElapsed == 0.f) {
		mStartHeading = heading;
		mCorrection = mTarget.position - position - rotateDelta(heading, mTarget.authoredDisplacement);
		const float length = mCorrection.magnitude();
		if (length > mTarget.maxCorrectionMeters) {
			mCorrection = mCorrection * (mTarget.maxCorrectionMeters / length);
		}
		mTurn = std::clamp(CHARACTER::angleDelta(heading, mTarget.headingDegrees.value_or(heading)), -mTarget.maxTurnDegrees, mTarget.maxTurnDegrees);
	}
	// Preserve the authored path in the initial frame. Integrate the correction
	// by differences of the easing curve so subdividing a tick changes no endpoint.
	const float duration = mTarget.durationSeconds;
	const float before = CHARACTER::smooth(0, 1, static_cast<float>(mElapsed / duration));
	const float fraction = std::min(1.f, static_cast<float>((duration - mElapsed) / dt));
	mElapsed += dt;
	if (mElapsed >= duration * (1. - 1.e-7)) {
		mElapsed = duration;
	}
	const float after = CHARACTER::smooth(0, 1, static_cast<float>(mElapsed / duration));
	const float yaw = mStartHeading + mTurn * after;
	const auto displacement = rotateDelta(mStartHeading, delta * fraction) + rotateDelta(yaw, delta * (1.f - fraction));
	return { displacement + mCorrection * (after - before), yaw };
}
}
