#include "hapticPattern.h"
#include <limits>

namespace IKIGAI::HAPTICS {
std::uint32_t HapticPattern::durationMs() const {
	std::uint32_t duration = 0;
	bool hasPulse = false;
	for (const auto& step : steps) {
		if (!(step.strength >= 0.f && step.strength <= 1.f) || !step.durationMs
			|| step.durationMs > std::numeric_limits<std::uint32_t>::max() - duration) {
			return 0;
		}
		duration += step.durationMs;
		hasPulse |= step.strength > 0.f;
	}
	return hasPulse ? duration : 0;
}
}
