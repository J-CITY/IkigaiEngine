#pragma once

#include <cstdint>
#include <initializer_list>
#include <vector>

namespace IKIGAI::HAPTICS {
struct HapticStep {
	float strength = 0.f;
	std::uint32_t durationMs = 0;
};

struct HapticPattern {
	HapticPattern() = default;
	HapticPattern(std::initializer_list<HapticStep> sequence)
		: steps(sequence) { }

	std::vector<HapticStep> steps;
	bool loop = false;
	bool triggers = false;

	// Zero denotes an invalid pattern. A cycle must contain at least one nonzero pulse.
	[[nodiscard]] std::uint32_t durationMs() const;
};
}
