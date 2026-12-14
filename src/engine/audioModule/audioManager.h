
#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
// #include <irrKlang.h>

#include <unordered_set>
#include <vector>

#include "audioMixerSource.h"
#include "audioSource.h"
#include "mathModule/math.h"
#include "soloud.h"
#include "soloud_wav.h"
#include "soloud_wavstream.h"
#include "utilsModule/singletonService.h"

namespace IKIGAI {
namespace AUDIO {
	struct ClipByteSource {
		std::uint64_t (*generation)();
		std::string (*normalizePath)(std::string);
		std::vector<std::uint8_t> (*read)(const std::string&);
	};

	struct Sound2d {
		std::string path;
	};

	struct Sound3d : public Sound2d {
		MATH::Vector3f pos;
	};

	class AudioManager {
		// irrklang::ISoundEngine* soundEngine;
	public:
		AudioManager() {
			// soundEngine = irrklang::createIrrKlangDevice();
		}

		~AudioManager() {
			// soundEngine->drop();
		}

		void play2d(Sound2d sound, bool isLooped) {
			// auto soundTracker = soundEngine->play2D(sound.path.c_str(), isLooped);
		}

		void play3d(Sound3d sound, bool isLooped) {
			// auto soundTracker = soundEngine->play3D(sound.path.c_str(), irrklang::vec3df(sound.pos.x, sound.pos.y, sound.pos.z), isLooped);
		}

		void setListenerPos(MATH::Vector3f pos, MATH::Vector3f dir) {
			// soundEngine->setListenerPosition(irrklang::vec3df(pos.x, pos.y, pos.z), irrklang::vec3df(dir.x, dir.y, dir.z));
		}

		void pauseAll() { }

		void unpauseAll() { }

		void pause() { }

		void unpause() { }
	};

	// TODO:
	// Add component whitch call audio system

	class AudioManagerAL : public UTILS::SingletonService<AudioManagerAL> {
		FRIEND_SINGLETON_SERVICE(AudioManagerAL)

		std::unique_ptr<SoLoud::Soloud> audioEngine;
		bool mReady = false;

		using ClipCache = std::unordered_map<std::string, std::weak_ptr<SoLoud::AudioSource>>;
		ClipCache mSounds;
		ClipCache mStreams;
		std::mutex mClipMutex;
		std::mutex mVoiceMutex;
		ClipCache& clipCache(SoundType type);
		static ClipCache::iterator reserveClipCacheEntry(ClipCache& cache, const std::string& key);
		std::shared_ptr<SoLoud::AudioSource> getClip(const SoundConfig& config);
		void startVoice(SoundResource& source, bool paused, bool reserveForReload);
		std::unique_ptr<SoLoud::Filter> mReverb {};
		float mWet = 0.f;
		struct Channel {
			std::shared_ptr<AudioMixerSource> mixer {};
			float volume = 1.f;
			bool muted = false;
		};
		std::array<Channel, static_cast<size_t>(AudioBus::Ambience) + 1> mChannels {};
		std::shared_ptr<AudioMixerSource> channel(AudioBus bus);
		void applyChannel(AudioBus bus);
		bool mGamePaused = false;
		AudioManagerAL();

	public:
		bool isReady() const {
			return mReady && audioEngine;
		}

		struct PreparedReload {
			SoundResource source;
			std::string clipKey;
		};

		~AudioManagerAL() override;

		unsigned int playBus(SoLoud::Bus& bus);

		// Clip preparation is safe during scene loading. Playback is owned by the game thread.
		void prepareClip(SoundResource& source);
		bool isPlayingVoice(const SoundResource& source) const;
		void setBusVolume(AudioBus bus, float volume);
		void muteBus(AudioBus bus, bool muted);
		float busVolume(AudioBus bus) const;
		bool busMuted(AudioBus bus) const;
		bool gamePaused() const {
			return mGamePaused;
		}
		void pauseGame(bool paused);
		void setReverb(float wet);
		unsigned voiceCount() const;
		unsigned activeVoiceCount() const;
		void fadeOut(SoundResource& source, double seconds);
		void updateSpatialAudio();
		void setModulation(SoundResource& source, float gain, float pitch);
		void setObstruction(SoundResource& source, float obstruction);
		void addSource(SoundResource& source);
		void removeSource(SoundResource& source);
		PreparedReload prepareReload(const SoundResource& current, const SoundConfig& config, uint64_t generation);
		void finishReload(SoundResource& live, PreparedReload& prepared, bool committed);

		void set3dSoundSpeedSpeed(float speed);
		void setListenerPos(MATH::Vector3f pos, MATH::Vector3f dir);

		void setListenerVelocity(MATH::Vector3f vel);
		void setListenerUp(MATH::Vector3f up);
		void setSourcePos(const SoundResource& source, MATH::Vector3f pos);
		void setSourceVelocity(SoundResource& source, MATH::Vector3f vel);
		void setSourceMinMaxDistance(SoundResource& source, float minDistance, float maxDistance);
		void setSourceAttenuation(SoundResource& source, unsigned int model, float factor);
		void setSourceDopplerFactor(SoundResource& source, float factor);

		void pauseAll();
		void unpauseAll();

		void stopAll();
		void stop(SoundResource& source);
		void pause(SoundResource& source);
		void play(SoundResource& source);
		std::optional<double> playbackPosition(const SoundResource& source) const;
		void unpause(SoundResource& source);
		void setVolume(SoundResource& source, float vol);
		void setPlaybackSpeed(const SoundResource& source, float speed);
		void setVolume(AudioMixerSource& source, float vol);
		void setGlobalVolume(float vol);
		void setPan(SoundResource& source, float vol);
		void setPan(AudioMixerSource& source, float vol);
		void setFadePan(SoundResource& source, float val, std::chrono::duration<double> time);
		void setFade(SoundResource& source, float val, std::chrono::duration<double> time);
		void setLoop(SoundResource& source, bool isLooped);
	};
}
};
