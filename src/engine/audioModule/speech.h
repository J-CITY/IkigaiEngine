#pragma once
#include "audioSource.h"
#include <vector>

namespace IKIGAI::AUDIO {
enum class SpeechWave { Saw, Triangle, Sine, Square, Pulse, Noise, Warble };
struct SpeechSettings {
	int frequency = 1280;
	float frameMilliseconds = 9.f;
	float declination = .45f;
	SpeechWave waveform = SpeechWave::Triangle;
	float transitionSeconds = .035f;
	void validate() const;
	template <class C> static void serde(C& context, SpeechSettings& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&SpeechSettings::frequency, "Frequency", default_ { 1280 })
			.field(&SpeechSettings::frameMilliseconds, "FrameMilliseconds", default_ { 9.f })
			.field(&SpeechSettings::declination, "Declination", default_ { .45f })
			.field(&SpeechSettings::waveform, "Waveform", default_ { SpeechWave::Triangle })
			.field(&SpeechSettings::transitionSeconds, "TransitionSeconds", default_ { .035f });
	}
};
struct MouthPose {
	float jaw = 0.f;
	float round = 0.f;
};

// The synthesis and cue timeline can be prepared without opening an audio device.
class SpeechClip {
public:
	explicit SpeechClip(const std::string& text, const SpeechSettings& settings = {});
	MouthPose sample(double seconds) const;
	double duration() const;
	std::shared_ptr<SoLoud::AudioSource> source() const;

private:
	struct Cue {
		double time = 0.;
		MouthPose pose {};
	};
	std::vector<Cue> mCues {};
	float mTransition = 0.f;
	std::shared_ptr<SoLoud::AudioSource> mSource {};
};

class SpeechPlayer {
public:
	explicit SpeechPlayer(const std::string& text, const SpeechSettings& settings = {});
	std::optional<MouthPose> sample() const;
	void pause(bool paused);
	void stop();

private:
	SpeechClip mClip;
	SoundResource mVoice { "Speech", {} };
};
}
