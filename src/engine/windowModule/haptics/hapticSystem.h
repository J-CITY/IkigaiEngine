#pragma once

#include "hapticPattern.h"
#include "haptics.h"
#include <chrono>
#include <concepts>
#include <utilsModule/event.h>

namespace IKIGAI::WINDOW {
class Window;
}

namespace IKIGAI::HAPTICS {
// Game thread. The window owns native devices and must outlive this service.
class HapticSystem final {
public:
	explicit HapticSystem(WINDOW::Window& window);
	~HapticSystem();
	HapticSystem(const HapticSystem&) = delete;
	HapticSystem& operator=(const HapticSystem&) = delete;

	[[nodiscard]] HapticCapabilities capabilities(HapticTarget target) const;
	HapticResult play(HapticTarget target, HapticPulse pulse);
	// Keep brace-initialized pulses (including {}) unambiguous.
	template <std::same_as<HapticPattern> Pattern> HapticResult play(HapticTarget target, const Pattern& pattern) {
		return playPattern(target, pattern);
	}
	void update(std::chrono::duration<double> unscaledDelta);
	HapticResult playPhone(HapticEffect effect);
	HapticResult stop(HapticTarget target);
	void stopAll();
	void setStrength(float strength);
	[[nodiscard]] float strength() const {
		return mStrength;
	}

private:
	struct Playback {
		HapticTarget target {};
		HapticPattern pattern {};
		std::uint32_t cycleMs = 0;
		std::uint32_t stepEndMs = 0;
		std::size_t step = 0;
		double elapsedMs = 0.0;
	};
	HapticResult playPattern(HapticTarget target, const HapticPattern& pattern);
	HapticResult startStep(const Playback& playback);
	void cancel(HapticTarget target, bool triggers);
	HapticResult send(HapticTarget target, HapticPulse pulse);
	WINDOW::Window& mWindow;
	EVENT::EventListener mSuspendListener {};
	EVENT::EventListener mRemoveListener {};
	std::vector<Playback> mPlaying;
	float mStrength = 1.f;
};
}
