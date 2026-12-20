#pragma once
#include "haptics.h"

namespace IKIGAI::WINDOW::PhoneHaptics {
bool available();
HapticResult playPulse(float amplitude, std::uint32_t durationMs);
HapticResult playEffect(HapticEffect effect, float strength);
HapticResult stop();
}
