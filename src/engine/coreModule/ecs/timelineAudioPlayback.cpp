#include "timelineAudioPlayback.h"

#include "audioModule/audioManager.h"
#include "resourceModule/audioSourceManager.h"
#include "utilsModule/animation.h"
#include "utilsModule/log/logger.h"
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/serviceManager.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace IKIGAI::ECS {
namespace {
	constexpr double ClockCheckInterval = 0.25;
	constexpr double MaxDriftSeconds = 0.08;
}

struct TimelineAudioPlayback::Clip {
	double startSeconds = 0.0;
	double endSeconds = 0.0;
	std::shared_ptr<AUDIO::SoundResource> prepared {};
	std::unique_ptr<AUDIO::SoundResource> voice {};
};

TimelineAudioPlayback::TimelineAudioPlayback(const ANIMATION::Animation& animation) {
	if (animation.audioClips.empty() || !UTILS::ServiceManager::Check<RESOURCES::AudioSourceLoader>()) {
		return;
	}
	auto& loader = UTILS::ServiceManager::Get<RESOURCES::AudioSourceLoader>();
	mClips.reserve(animation.audioClips.size());
	for (const auto& descriptor : animation.audioClips) {
		// Preserve authored indices even if an individual sound cannot be opened.
		auto& clip = mClips.emplace_back();
		try {
			clip.prepared = loader.loadClip(descriptor.soundPath);
			if (!clip.prepared || !clip.prepared->clip) {
				throw std::invalid_argument("Sound unavailable");
			}
			const auto wav = dynamic_cast<SoLoud::Wav*>(clip.prepared->clip.get());
			if (clip.prepared->data.type != AUDIO::SoundType::SOUND || !wav) {
				throw std::invalid_argument("Timeline seeking requires a preloaded sound (Type=SOUND)");
			}
			clip.startSeconds = animation.frameToTime(descriptor.startFrame);
			clip.endSeconds = std::min(animation.frameToTime(descriptor.endFrame), clip.startSeconds + wav->getLength());
			clip.voice = std::make_unique<AUDIO::SoundResource>(descriptor.soundPath, clip.prepared->data);
			clip.voice->clip = clip.prepared->clip;
			clip.voice->data.state = AUDIO::SoundStatus::STOP;
			clip.voice->data.isLooped = false;
			clip.voice->data.is3D = false;
			clip.voice->gain = clip.voice->data.initialGain * descriptor.volume;
		} catch (const std::exception& error) {
			LOG_WARNING << "Skipping timeline audio " << descriptor.soundPath << ": " << error.what();
		}
	}
}

TimelineAudioPlayback::~TimelineAudioPlayback() {
	release();
}

void TimelineAudioPlayback::setVolume(std::size_t clipIndex, float volume) {
	if (clipIndex >= mClips.size() || !mClips[clipIndex].voice || !std::isfinite(volume) || volume < 0.f) {
		return;
	}
	auto& voice = *mClips[clipIndex].voice;
	voice.gain = voice.data.initialGain * volume;
	if (voice.id && UTILS::ServiceManager::Check<AUDIO::AudioManagerAL>()) {
		UTILS::ServiceManager::Get<AUDIO::AudioManagerAL>().setVolume(voice, voice.data.volume);
	}
}

void TimelineAudioPlayback::sample(double seconds, bool playing, bool seek) {
	const auto clip = std::find_if(mClips.begin(), mClips.end(),
		[seconds](const Clip& candidate) { return candidate.voice && candidate.startSeconds <= seconds && seconds < candidate.endSeconds; });
	if (clip == mClips.end() || !UTILS::ServiceManager::Check<AUDIO::AudioManagerAL>()) {
		release();
		return;
	}
	if (mActive != &*clip) {
		release();
	}
	auto& audio = UTILS::ServiceManager::Get<AUDIO::AudioManagerAL>();
	auto& voice = *clip->voice;
	if (!playing) {
		// Scrubbing a paused timeline must not allocate or repeatedly seek a voice.
		if (voice.data.state == AUDIO::SoundStatus::PLAY) {
			audio.pause(voice);
		}
		return;
	}
	if (!audio.isReady()) {
		return;
	}

	const double localSeconds = seconds - clip->startSeconds;
	const bool resume = voice.data.state == AUDIO::SoundStatus::PAUSE;
	const bool reposition = seek || seconds < mPreviousSeconds || (resume && seconds != mPreviousSeconds);
	mPreviousSeconds = seconds;
	try {
		if (!mActive || (reposition && !audio.isPlayingVoice(voice))) {
			mActive = &*clip;
			// Start paused so a seek never leaks the beginning of the sound.
			voice.data.state = AUDIO::SoundStatus::PAUSE;
			audio.addSource(voice);
			seek = localSeconds > 0.0;
			mNextClockCheck = seconds + ClockCheckInterval;
		}
		else if (reposition) {
			seek = true;
		}
		else if (resume || seconds >= mNextClockCheck) {
			mNextClockCheck = seconds + ClockCheckInterval;
			const auto position = audio.playbackPosition(voice);
			seek = position && std::abs(*position - localSeconds) > MaxDriftSeconds;
		}
		if (seek && !audio.seekSound(voice, localSeconds)) {
			audio.stop(voice);
			return;
		}
		if (voice.data.state == AUDIO::SoundStatus::PAUSE) {
			audio.unpause(voice);
		}
	} catch (const std::exception& error) {
		// Do not retry every frame if the audio device cannot allocate this voice.
		audio.stop(voice);
		LOG_WARNING << "Cannot play timeline audio " << voice.path << ": " << error.what();
	}
}

void TimelineAudioPlayback::release() {
	if (mActive) {
		auto& voice = *mActive->voice;
		if (UTILS::ServiceManager::Check<AUDIO::AudioManagerAL>()) {
			UTILS::ServiceManager::Get<AUDIO::AudioManagerAL>().stop(voice);
		}
		voice.id.reset();
		mActive = nullptr;
	}
	mPreviousSeconds = 0.0;
	mNextClockCheck = 0.0;
}
} // namespace IKIGAI::ECS
