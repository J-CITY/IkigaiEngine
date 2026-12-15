#pragma once
#include <cstdint>

namespace IKIGAI::WINDOW {
enum class HapticDevice { Gamepad, LeftHand, RightHand, BothHands };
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
