#pragma once
#include "hapticPattern.h"
#include "haptics.h"

namespace IKIGAI::HAPTICS::PhoneHaptics {
bool available();
HapticResult playPulse(float amplitude, std::uint32_t durationMs);
HapticResult playPattern(const HapticPattern& pattern, float strength);
HapticResult playEffect(HapticEffect effect, float strength);
HapticResult stop();
}
