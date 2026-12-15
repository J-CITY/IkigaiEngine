#include "renderScale.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::RENDER {
void RenderScaleSettings::validate() const {
	if (!std::isfinite(scale) || scale < 0.25f || scale > 1.0f || !std::isfinite(minimum) || minimum < 0.25f || minimum > 1.0f
		|| (dynamic && minimum > scale) || !std::isfinite(targetMilliseconds) || targetMilliseconds < 1.0f || targetMilliseconds > 1000.0f) {
		throw std::invalid_argument("Invalid render scale (0.25..1), dynamic range or frame budget (1..1000 ms)");
	}
}

float RenderScaleController::update(const RenderScaleSettings& settings, std::optional<double> elapsedMilliseconds, bool reset) {
	if (reset || !settings.dynamic) {
		settings.validate();
		mScale = settings.scale;
		mAverage = 0.0;
		mSamples = 0;
		mSkipSamples = 8;
		mOverBudget = 0;
		mUnderBudget = 0;
		return mScale;
	}
	if (!elapsedMilliseconds || !std::isfinite(*elapsedMilliseconds) || *elapsedMilliseconds <= 0.0) {
		return mScale;
	}
	// Discard in-flight measurements and the allocation spike after a size change.
	if (mSkipSamples > 0) {
		--mSkipSamples;
		return mScale;
	}
	mAverage = mSamples == 0 ? *elapsedMilliseconds : std::lerp(mAverage, *elapsedMilliseconds, 0.15);
	++mSamples;
	// Use asymmetric thresholds so fixed-cost passes and minor jitter do not cause oscillation.
	const double ratio = mAverage / settings.targetMilliseconds;
	mOverBudget = *elapsedMilliseconds > settings.targetMilliseconds ? mOverBudget + 1 : 0;
	mUnderBudget = *elapsedMilliseconds < settings.targetMilliseconds * 0.9 ? mUnderBudget + 1 : 0;
	float nextScale = mScale;
	if (mSamples >= 24 && mOverBudget >= 3 && ratio > 1.07) {
		nextScale = std::max(settings.minimum, mScale - (ratio > 1.4 ? 0.1f : 0.05f));
	}
	else if (mSamples >= 48 && mUnderBudget >= 8 && ratio < 0.80) {
		nextScale = std::min(settings.scale, mScale + 0.05f);
	}
	if (mScale != nextScale) {
		mScale = nextScale;
		mSamples = 0;
		mSkipSamples = 8;
	}
	return mScale;
}
}
