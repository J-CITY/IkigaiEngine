#include "audioEvents.h"
#include "audioManager.h"
#include "speech.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::AUDIO {
AudioEvents& AudioEvents::instance() {
	static AudioEvents events;
	return events;
}
AudioEvents::Id AudioEvents::start(std::shared_ptr<SoundResource> voice, Follow follow, bool music) {
	auto& manager = AudioManagerAL::GetInstance();
	std::erase_if(mEvents, [&](const Event& event) { return !manager.isPlayingVoice(*event.voice); });
	const auto now = Clock::now();
	const auto& config = voice->data;
	if (!music) {
		constexpr size_t maxEffects = 64;
		size_t active = 0;
		unsigned duplicates = 0;
		auto victim = mEvents.end();
		for (auto it = mEvents.begin(); it != mEvents.end(); ++it) {
			if (it->music) {
				continue;
			}
			++active;
			if (it->voice->path == voice->path) {
				++duplicates;
			}
			if (victim == mEvents.end() || it->voice->data.priority < victim->voice->data.priority) {
				victim = it;
			}
		}
		const auto last = mCooldowns.find(voice->path);
		if (duplicates >= config.maxInstances || (last != mCooldowns.end() && now < last->second)
			|| (active >= maxEffects && config.priority <= victim->voice->data.priority)) {
			++mRejected;
			return 0;
		}
		if (active >= maxEffects) {
			manager.stop(*victim->voice);
			mEvents.erase(victim);
			++mStolen;
		}
	}
	manager.play(*voice);
	if (!manager.isPlayingVoice(*voice)) {
		++mRejected;
		return 0;
	}
	if (!music && config.cooldown > 0.f) {
		mCooldowns[voice->path] = now + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(config.cooldown));
	}
	if (mNext == 0) {
		++mNext;
	}
	mEvents.push_back({ mNext++, std::move(voice), std::move(follow), music });
	return mEvents.back().id;
}
AudioEvents::Id AudioEvents::playOneShot(const SoundResource& clip, std::optional<MATH::Vector3f> position, Follow follow) {
	auto voice = std::make_shared<SoundResource>(clip.path, clip.data);
	voice->clip = clip.clip;
	voice->data.isLooped = false;
	if (follow) {
		position = follow();
		if (!position) {
			return 0;
		}
	}
	voice->data.is3D = position.has_value();
	if (position && voice->data.type == SoundType::BACKGROUND) {
		voice->data.type = SoundType::MUSIC;
	}
	if (position) {
		voice->position = *position;
	}
	return start(std::move(voice), std::move(follow), false);
}
AudioEvents::Id AudioEvents::speak(const std::string& text) {
	SoundConfig config;
	config.bus = AudioBus::Dialogue;
	config.priority = 10;
	auto voice = std::make_shared<SoundResource>("Speech", config);
	voice->clip = SpeechClip(text).source();
	return start(std::move(voice), {}, false);
}
AudioEvents::Id AudioEvents::music(const SoundResource& clip, double fadeSeconds) {
	if (!std::isfinite(fadeSeconds) || fadeSeconds < 0.) {
		throw std::invalid_argument("Invalid music fade time");
	}
	auto voice = std::make_shared<SoundResource>(clip.path, clip.data);
	voice->clip = clip.clip;
	voice->data.bus = AudioBus::Music;
	voice->data.is3D = false;
	const float level = voice->effectiveVolume();
	if (fadeSeconds > 0.) {
		voice->data.volume = 0.f;
	}
	const auto id = start(voice, {}, true);
	if (!id) {
		return 0;
	}
	auto& manager = AudioManagerAL::GetInstance();
	bool previous = false;
	for (auto it = mEvents.rbegin(); it != mEvents.rend(); ++it) {
		if (!it->music || it->id == id) {
			continue;
		}
		manager.fadeOut(*it->voice, previous ? 0. : fadeSeconds);
		previous = true;
	}
	voice->data.volume = level;
	if (fadeSeconds > 0.) {
		manager.setFade(*voice, level, std::chrono::duration<double>(fadeSeconds));
	}
	return id;
}
bool AudioEvents::stop(Id id) {
	const auto found = std::find_if(mEvents.begin(), mEvents.end(), [id](const auto& e) { return e.id == id; });
	if (found == mEvents.end()) {
		return false;
	}
	AudioManagerAL::GetInstance().stop(*found->voice);
	mEvents.erase(found);
	return true;
}
void AudioEvents::clear() {
	mEvents.clear();
	mCooldowns.clear();
}
void AudioEvents::update() {
	auto& manager = AudioManagerAL::GetInstance();
	const auto now = Clock::now();
	std::erase_if(mCooldowns, [now](const auto& item) { return item.second <= now; });
	std::erase_if(mEvents, [&](const Event& e) {
		if (!manager.isPlayingVoice(*e.voice)) {
			return true;
		}
		if (e.follow) {
			auto position = e.follow();
			if (!position) {
				return true;
			}
			e.voice->previousPosition = e.voice->position;
			e.voice->position = *position;
			manager.setSourcePos(*e.voice, *position);
		}
		return false;
	});
}
}
