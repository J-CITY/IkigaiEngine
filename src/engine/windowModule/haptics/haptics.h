#pragma once
#include <cstdint>

namespace IKIGAI::HAPTICS {
enum class HapticDevice { Gamepad, LeftHand, RightHand, BothHands, Phone };
// Stable IDs shared with the Android activity. Zero is reserved for a custom pulse.
enum class HapticEffect { LightImpact = 1, HeavyImpact = 2, Selection = 3, Success = 4, Error = 5 };
enum class HapticResult { Accepted, Unsupported, Disconnected, Disabled, Unfocused, Invalid, Failed };
struct HapticTarget {
	HapticDevice device = HapticDevice::Gamepad;
	int gamepadId = 0;
	bool operator==(const HapticTarget&) const = default;
};
struct HapticPulse {
	float low = 0.f;
	float high = 0.f;
	std::uint32_t durationMs = 0;
	bool triggers = false;
};
struct HapticCapabilities {
	bool rumble = false;
	bool triggers = false;
};
}
