#include "view.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <numbers>

namespace Riviera {
namespace {
	constexpr int rate = 48000;
	constexpr float tau = std::numbers::pi_v<float> * 2;
	SDL_AudioStream* stream = nullptr;
	float tone(int note, float t) {
		return sin(tau * 220 * exp2((note - 57) / 12.f) * t);
	}
	// A syncopated electric piano, plucked lead and offbeat bass at 120 BPM.
	float music(int sample, float noise) {
		int beat = sample / 24000;
		int eighth = beat * 2 + sample % 24000 / 12000;
		float t = (sample % 24000) / 48000.f;
		float u = (sample % 12000) / 48000.f;
		constexpr int roots[] = { 50, 46, 53, 48, 50, 46, 53, 45 };
		constexpr int melody[]
			= { 74, -1, 77, 81, -1, 79, 77, -1, 74, 77, -1, 81, 82, -1, 81, 77, 72, -1, 76, 77, 81, -1, 79, -1, 76, 74, -1, 72, 67, -1, 72, 76 };
		int root = roots[(beat / 4) % 8];
		int third = (root == 50 ? 3 : 4);
		float chord = (tone(root + 12, t) + tone(root + third + 12, t) + tone(root + 19, t) + tone(root + 26, t)) * .028f * exp(-t * 6);
		float bass = tone(root - 12 + (beat % 4 == 3 ? 7 : 0), t) * .1f * exp(-t * 3.5f);
		int note = melody[eighth % 32] + ((eighth / 32) % 2 ? 0 : 12);
		float lead = note > 20 ? (.064f * tone(note, u) + .014f * tone(note + 12, u)) * exp(-u * 12) : 0;
		float drums = .17f * sin(tau * (51 * t - 2.5f * exp(-t * 35))) * exp(-t * 14)
			+ noise * (.041f * exp(-u * 55) + (beat % 2 ? .087f : 0) * exp(-t * 21));
		return drums + (bass + chord) * std::min(1.f, t * 210) + lead * std::min(1.f, u * 300);
	}
}
void sound(const Race& race, const View& view, float throttle) {
	static bool opened = false;
	if (!opened) {
		opened = true;
		SDL_AudioSpec spec { SDL_AUDIO_F32, 1, rate };
		stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
		if (stream) {
			SDL_ResumeAudioStreamDevice(stream);
		}
	}
	if (!stream) {
		return;
	}
	static int sample = 0;
	static float phase = 0;
	static float motor = 38;
	static uint32_t seed = 412;
	static float filtered = 0;
	static float volume = 0;
	static float musicLevel = 0;
	float gear = floor(race.speed / 8.5f);
	float rpm = race.done() ? 34.f : 36 + race.speed * 4.6f - gear * 19.f + throttle * 7;
	float tire = std::min(1.f, std::abs(race.player.slip) * 2);
	float chime = race.current.time() - race.checkpointTime;
	static int lastGate = 0;
	static int ring = 0;
	if (lastGate != race.passed) {
		lastGate = race.passed;
		ring = 0;
	}
	for (int i = 0; i < 10 && SDL_GetAudioStreamQueued(stream) < 12000; i++) {
		float block[480] {};
		for (auto& v : block) {
			seed = seed * 1664525u + 1013904223u;
			float noise = (seed >> 8) / 8388608.f - 1;
			motor += .002f * (rpm - motor);
			phase += motor / rate;
			phase -= floor(phase);
			filtered += .21f * (noise - filtered);
			float engine = (sin(tau * phase) + .45f * sin(2 * tau * phase) + .22f * sin(3 * tau * phase)) * (.036f + .052f * throttle);
			engine += filtered * (.04f * race.speed / 36 + race.impact * .98f) + tire * (.067f * noise + .035f * sin(12 * tau * phase));
			if (lastGate && chime < 1 && ring < 24000) {
				float t = ring++ / 48000.f;
				engine += tone(t < .11f ? 81 : 88, t) * .112f * exp(-t * 5);
			}
			volume += .002f * ((view.paused ? 0.f : 1.f) - volume);
			musicLevel += .001f * ((view.music ? .88f : 0.f) - musicLevel);
			v = volume * (engine + musicLevel * music(sample, noise));
			sample = (sample + 1) % (32 * 24000);
		}
		if (!SDL_PutAudioStreamData(stream, block, sizeof(block))) {
			break;
		}
	}
}
void closeSound() {
	if (stream) {
		SDL_DestroyAudioStream(stream);
	}
}
}
