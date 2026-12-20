#include "hapticSystem.h"
#include "windowModule/window/window.h"
#ifdef IKIGAI_PHONE_HAPTICS
#include "phoneHaptics.h"
#endif
#ifdef USE_SDL
#include <SDL3/SDL.h>
#elif defined(OCULUS)
#include "windowModule/window/oxrInput.h"
#endif
#include <algorithm>
#include <cmath>

namespace IKIGAI::HAPTICS {
HapticSystem::HapticSystem(WINDOW::Window& window)
	: mWindow(window) {
	mSuspendListener = window.inputSuspendedEvent.add([this] { stopAll(); });
	mRemoveListener = window.gamepadRemoveEvent.add([this](int id) {
		const HapticTarget target { HapticDevice::Gamepad, id };
		std::erase_if(mPlaying, [target](const Playback& track) { return track.target == target; });
	});
}

HapticSystem::~HapticSystem() {
	mWindow.inputSuspendedEvent.removeListener(mSuspendListener);
	mWindow.gamepadRemoveEvent.removeListener(mRemoveListener);
	stopAll();
}

void HapticSystem::setStrength(float strength) {
	if (!std::isfinite(strength)) {
		return;
	}
	mStrength = std::clamp(strength, 0.f, 1.f);
	if (mStrength == 0.f) {
		stopAll();
	}
}
HapticResult HapticSystem::play(HapticTarget target, HapticPulse pulse) {
	if (!pulse.durationMs || !(pulse.low >= 0 && pulse.low <= 1 && pulse.high >= 0 && pulse.high <= 1)) {
		return HapticResult::Invalid;
	}
	if (!mWindow.hasFocus()) {
		return HapticResult::Unfocused;
	}
	if (mStrength == 0.f) {
		return HapticResult::Disabled;
	}
	pulse.low *= mStrength;
	pulse.high *= mStrength;
	const auto result = send(target, pulse);
	if (result == HapticResult::Accepted) {
		cancel(target, pulse.triggers);
	}
	return result;
}

void HapticSystem::cancel(HapticTarget target, bool triggers) {
	std::erase_if(mPlaying, [target, triggers](const Playback& track) {
		if (track.pattern.triggers != triggers) {
			return false;
		}
		if (target.device == HapticDevice::BothHands) {
			return track.target.device == HapticDevice::LeftHand || track.target.device == HapticDevice::RightHand;
		}
		return track.target.device == target.device && (target.device != HapticDevice::Gamepad || track.target.gamepadId == target.gamepadId);
	});
}

HapticResult HapticSystem::playPattern(HapticTarget target, const HapticPattern& pattern) {
	const auto cycle = pattern.durationMs();
	if (!cycle) {
		return HapticResult::Invalid;
	}
	if (!pattern.loop && pattern.steps.size() == 1) {
		const auto& step = pattern.steps.front();
		return play(target, { step.strength, step.strength, step.durationMs, pattern.triggers });
	}
	if (!mWindow.hasFocus()) {
		return HapticResult::Unfocused;
	}
	if (mStrength == 0.f) {
		return HapticResult::Disabled;
	}
#ifdef IKIGAI_PHONE_HAPTICS
	if (target.device == HapticDevice::Phone) {
		return pattern.triggers ? HapticResult::Unsupported : PhoneHaptics::playPattern(pattern, mStrength);
	}
#endif
#ifdef OCULUS
	// Each hand can subsequently be interrupted independently.
	if (target.device == HapticDevice::BothHands) {
		const auto left = playPattern({ HapticDevice::LeftHand }, pattern);
		const auto right = playPattern({ HapticDevice::RightHand }, pattern);
		return left == HapticResult::Accepted ? left : right;
	}
#endif
	Playback playback { target, pattern, cycle, pattern.steps.front().durationMs };
	const auto result = startStep(playback);
	if (result == HapticResult::Accepted) {
		cancel(target, pattern.triggers);
		mPlaying.push_back(std::move(playback));
	}
	return result;
}

HapticResult HapticSystem::startStep(const Playback& playback) {
	const auto amplitude = playback.pattern.steps[playback.step].strength * mStrength;
	const auto remaining = static_cast<std::uint32_t>(std::ceil(playback.stepEndMs - playback.elapsedMs));
	return send(playback.target, { amplitude, amplitude, amplitude > 0.f ? remaining : 0u, playback.pattern.triggers });
}

void HapticSystem::update(std::chrono::duration<double> unscaledDelta) {
	if (mPlaying.empty()) {
		return;
	}
	if (!mWindow.hasFocus()) {
		stopAll();
		return;
	}
	const double deltaMs = std::chrono::duration<double, std::milli>(unscaledDelta).count();
	if (!std::isfinite(deltaMs) || deltaMs <= 0.0) {
		return;
	}
	for (auto it = mPlaying.begin(); it != mPlaying.end();) {
		auto& playback = *it;
		playback.elapsedMs += deltaMs;
		if (playback.elapsedMs < playback.stepEndMs) {
			++it;
			continue;
		}
		// Skip expired steps rather than replaying a burst after a late frame.
		if (playback.elapsedMs >= playback.cycleMs) {
			if (!playback.pattern.loop) {
				send(playback.target, { .triggers = playback.pattern.triggers });
				it = mPlaying.erase(it);
				continue;
			}
			playback.elapsedMs = std::fmod(playback.elapsedMs, playback.cycleMs);
			playback.step = 0;
			playback.stepEndMs = playback.pattern.steps.front().durationMs;
		}
		while (playback.elapsedMs >= playback.stepEndMs) {
			++playback.step;
			playback.stepEndMs += playback.pattern.steps[playback.step].durationMs;
		}
		if (startStep(playback) == HapticResult::Accepted) {
			++it;
		}
		else {
			it = mPlaying.erase(it);
		}
	}
}

HapticResult HapticSystem::playPhone(HapticEffect effect) {
#ifdef IKIGAI_PHONE_HAPTICS
	if (effect < HapticEffect::LightImpact || effect > HapticEffect::Error) {
		return HapticResult::Invalid;
	}
	if (!mWindow.hasFocus()) {
		return HapticResult::Unfocused;
	}
	if (mStrength == 0.f) {
		return HapticResult::Disabled;
	}
	return PhoneHaptics::playEffect(effect, mStrength);
#else
	(void)effect;
	return HapticResult::Unsupported;
#endif
}

#ifdef USE_SDL
static SDL_Gamepad* FindGamepad(const std::map<int, SDL_Gamepad*>& pads, HapticTarget target) {
	if (target.device != HapticDevice::Gamepad) {
		return nullptr;
	}
	auto found = pads.find(target.gamepadId);
	return found == pads.end() ? nullptr : found->second;
}

HapticCapabilities HapticSystem::capabilities(HapticTarget target) const {
#ifdef IKIGAI_PHONE_HAPTICS
	if (target.device == HapticDevice::Phone) {
		return { PhoneHaptics::available(), false };
	}
#endif
	auto* pad = FindGamepad(mWindow.getSDLGamepads(), target);
	if (!pad) {
		return {};
	}
	auto props = SDL_GetGamepadProperties(pad);
	return { SDL_GetBooleanProperty(props, SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false),
		SDL_GetBooleanProperty(props, SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN, false) };
}

HapticResult HapticSystem::send(HapticTarget target, HapticPulse pulse) {
#ifdef IKIGAI_PHONE_HAPTICS
	if (target.device == HapticDevice::Phone) {
		if (pulse.triggers) {
			return HapticResult::Unsupported;
		}
		const float amplitude = std::max(pulse.low, pulse.high);
		return amplitude > 0.f ? PhoneHaptics::playPulse(amplitude, pulse.durationMs) : PhoneHaptics::stop();
	}
#endif
	if (target.device != HapticDevice::Gamepad) {
		return HapticResult::Unsupported;
	}
	auto* pad = FindGamepad(mWindow.getSDLGamepads(), target);
	if (!pad || !SDL_GamepadConnected(pad)) {
		return HapticResult::Disconnected;
	}
	const auto caps = capabilities(target);
	if (pulse.triggers ? !caps.triggers : !caps.rumble) {
		return HapticResult::Unsupported;
	}
	const auto low = static_cast<Uint16>(std::lround(pulse.low * 65535.f));
	const auto high = static_cast<Uint16>(std::lround(pulse.high * 65535.f));
	const bool ok
		= pulse.triggers ? SDL_RumbleGamepadTriggers(pad, low, high, pulse.durationMs) : SDL_RumbleGamepad(pad, low, high, pulse.durationMs);
	return ok ? HapticResult::Accepted : HapticResult::Failed;
}

HapticResult HapticSystem::stop(HapticTarget target) {
	cancel(target, false);
	cancel(target, true);
	auto result = send(target, {});
	if (target.device == HapticDevice::Gamepad && capabilities(target).triggers) {
		auto triggers = send(target, { .triggers = true });
		if (result == HapticResult::Unsupported || triggers != HapticResult::Accepted) {
			return triggers;
		}
	}
	return result;
}

void HapticSystem::stopAll() {
	mPlaying.clear();
#ifdef IKIGAI_PHONE_HAPTICS
	PhoneHaptics::stop();
#endif
	for (auto [id, pad] : mWindow.getSDLGamepads()) {
		stop({ HapticDevice::Gamepad, id });
	}
}

#elif defined(OCULUS)
HapticCapabilities HapticSystem::capabilities(HapticTarget target) const {
	auto* input = mWindow.getXrInput();
	if (!input || target.device == HapticDevice::Gamepad || target.device == HapticDevice::Phone) {
		return {};
	}
	return { (target.device != HapticDevice::RightHand && input->supportsHaptics(false))
			|| (target.device != HapticDevice::LeftHand && input->supportsHaptics(true)),
		false };
}
HapticResult HapticSystem::send(HapticTarget target, HapticPulse pulse) {
	auto* input = mWindow.getXrInput();
	return input ? input->vibrate(target.device, pulse) : HapticResult::Disconnected;
}
HapticResult HapticSystem::stop(HapticTarget target) {
	cancel(target, false);
	return send(target, {});
}
void HapticSystem::stopAll() {
	stop({ HapticDevice::BothHands });
}

#endif
}
