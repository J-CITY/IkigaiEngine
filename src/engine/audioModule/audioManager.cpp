#include "audioManager.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <soloud_biquadresonantfilter.h>
#include <soloud_freeverbfilter.h>
#include <stdexcept>
#ifdef __EMSCRIPTEN__
#include <iostream>
#endif

IKIGAI::AUDIO::AudioManagerAL::AudioManagerAL() {
	audioEngine = std::make_unique<SoLoud::Soloud>();
	const auto res = audioEngine->init();
	mReady = (res == SoLoud::SO_NO_ERROR);
	if (mReady) {
		// Allow space for the transient pool as well as buses, music and scene loops.
		audioEngine->setMaxActiveVoiceCount(80);
	}
#ifdef __EMSCRIPTEN__
	std::cout << "[web] SoLoud init result=" << res << " ready=" << mReady << std::endl;
	std::cout.flush();
#endif
}

IKIGAI::AUDIO::AudioManagerAL::~AudioManagerAL() {
	if (mReady && audioEngine) {
		audioEngine->deinit();
	}
}

namespace IKIGAI::AUDIO {
namespace {
	constexpr std::size_t MaxCachedClipsPerType = 256;

	std::string makeClipKey(const ClipByteSource& source, const SoundConfig& config, uint64_t generation) {
		return std::to_string(generation) + (config.occlusion ? ":filtered:" : ":") + source.normalizePath(config.pathSoundSource);
	}

	std::shared_ptr<SoLoud::AudioSource> loadClip(const ClipByteSource& source, const SoundConfig& config) {
		// Each voice gets a separate filter instance at play time. Keep the shared clip immutable afterwards.
		static SoLoud::BiquadResonantFilter lowPass;
		auto prepare = [&](auto clip) {
			if (config.occlusion) {
				clip->setFilter(0, &lowPass);
			}
			return clip;
		};
		if (config.type != SoundType::SOUND) {
			return prepare(OpenAudioStream(source, config.pathSoundSource));
		}
		auto bytes = source.read(config.pathSoundSource);
		if (bytes.empty() || bytes.size() > std::numeric_limits<unsigned int>::max()) {
			throw std::runtime_error("Missing, empty or oversized audio source: " + config.pathSoundSource);
		}
		const auto size = static_cast<unsigned int>(bytes.size());
		auto clip = std::make_shared<SoLoud::Wav>();
		if (clip->loadMem(bytes.data(), size, false, false) == SoLoud::SO_NO_ERROR) {
			return prepare(clip);
		}
		throw std::runtime_error("Cannot decode audio source: " + config.pathSoundSource);
	}
}

unsigned AudioManagerAL::playBus(SoLoud::Bus& bus) {
	if (!isReady()) {
		return 0;
	}
	std::lock_guard lock(mVoiceMutex);
	// SoLoud resolves a bus lazily on Bus::play. Voices routed by handle bypass that call.
	const auto handle = audioEngine->playBackground(bus, 1.f, true);
	if (handle) {
		bus.findBusHandle();
		audioEngine->setPause(handle, false);
	}
	return handle;
}

AudioManagerAL::ClipCache& AudioManagerAL::clipCache(SoundType type) {
	return type == SoundType::SOUND ? mSounds : mStreams;
}

AudioManagerAL::ClipCache::iterator AudioManagerAL::reserveClipCacheEntry(ClipCache& cache, const std::string& key) {
	if (const auto existing = cache.find(key); existing != cache.end()) {
		return existing;
	}
	if (cache.size() >= MaxCachedClipsPerType) {
		std::erase_if(cache, [](const auto& entry) { return entry.second.expired(); });
	}
	// The resource owns the decoded clip even if all cache entries are in use.
	return cache.size() < MaxCachedClipsPerType ? cache.try_emplace(key).first : cache.end();
}

std::shared_ptr<SoLoud::AudioSource> AudioManagerAL::getClip(const SoundConfig& config) {
	const auto& source = UTILS::ServiceManager::Get<const ClipByteSource>();
	const auto key = makeClipKey(source, config, source.generation());
	auto& cache = clipCache(config.type);
	{
		std::lock_guard lock(mClipMutex);
		if (const auto existing = cache.find(key); existing != cache.end()) {
			if (auto clip = existing->second.lock()) {
				return clip;
			}
		}
	}
	auto clip = loadClip(source, config);
	std::lock_guard lock(mClipMutex);
	if (const auto entry = reserveClipCacheEntry(cache, key); entry != cache.end()) {
		if (auto existing = entry->second.lock()) {
			return existing;
		}
		entry->second = clip;
	}
	return clip;
}

std::shared_ptr<AudioMixerSource> AudioManagerAL::channel(AudioBus bus) {
	if (!isReady() || bus == AudioBus::Master || bus == AudioBus::Auto) {
		return {};
	}
	auto& slot = mChannels.at(static_cast<size_t>(bus));
	if (!slot.mixer || !audioEngine->isValidVoiceHandle(slot.mixer->bushandle)) {
		slot.mixer = std::make_shared<AudioMixerSource>(*this);
		if (!audioEngine->isValidVoiceHandle(slot.mixer->bushandle)) {
			slot.mixer.reset();
			throw std::runtime_error("Cannot start audio bus");
		}
		audioEngine->setProtectVoice(slot.mixer->bushandle, true);
		if (bus == AudioBus::Ambience && mReverb) {
			slot.mixer->setFilter(0, mReverb.get());
			audioEngine->setFilterParameter(slot.mixer->bushandle, 0, SoLoud::FreeverbFilter::WET, mWet);
		}
		applyChannel(bus);
	}
	return slot.mixer;
}
void AudioManagerAL::applyChannel(AudioBus bus) {
	if (!isReady()) {
		return;
	}
	auto& slot = mChannels.at(static_cast<size_t>(bus));
	const float level = slot.muted ? 0.f : slot.volume;
	if (bus == AudioBus::Master) {
		audioEngine->setGlobalVolume(level);
	}
	else if (slot.mixer) {
		setVolume(*slot.mixer, level);
		audioEngine->setPause(slot.mixer->bushandle, mGamePaused && bus != AudioBus::UI);
	}
}
void AudioManagerAL::setBusVolume(AudioBus bus, float volume) {
	if (!std::isfinite(volume) || volume < 0 || bus == AudioBus::Auto) {
		throw std::invalid_argument("Invalid audio bus volume");
	}
	mChannels.at(static_cast<size_t>(bus)).volume = volume;
	applyChannel(bus);
}
float AudioManagerAL::busVolume(AudioBus bus) const {
	return mChannels.at(static_cast<size_t>(bus)).volume;
}
bool AudioManagerAL::busMuted(AudioBus bus) const {
	return mChannels.at(static_cast<size_t>(bus)).muted;
}
void AudioManagerAL::muteBus(AudioBus bus, bool muted) {
	mChannels.at(static_cast<size_t>(bus)).muted = muted;
	applyChannel(bus);
}
void AudioManagerAL::pauseGame(bool paused) {
	mGamePaused = paused;
	for (auto bus : { AudioBus::Music, AudioBus::SFX, AudioBus::Dialogue, AudioBus::Ambience }) {
		applyChannel(bus);
	}
}
unsigned AudioManagerAL::voiceCount() const {
	return isReady() ? audioEngine->getVoiceCount() : 0;
}
unsigned AudioManagerAL::activeVoiceCount() const {
	return isReady() ? audioEngine->getActiveVoiceCount() : 0;
}
void AudioManagerAL::fadeOut(SoundResource& source, double seconds) {
	if (!isPlayingVoice(source)) {
		return;
	}
	if (seconds <= 0.) {
		stop(source);
		return;
	}
	audioEngine->fadeVolume(*source.id, 0, seconds);
	audioEngine->scheduleStop(*source.id, seconds);
}
void AudioManagerAL::setReverb(float wet) {
	if (!isReady() || !std::isfinite(wet)) {
		return;
	}
	wet = std::clamp(wet, 0.f, 1.f);
	if (wet == mWet) {
		return;
	}
	auto mixer = channel(AudioBus::Ambience);
	if (!mReverb) {
		mReverb = std::make_unique<SoLoud::FreeverbFilter>();
		mixer->setFilter(0, mReverb.get());
	}
	audioEngine->setFilterParameter(mixer->bushandle, 0, SoLoud::FreeverbFilter::WET, wet);
	mWet = wet;
}
bool AudioManagerAL::isPlayingVoice(const SoundResource& source) const {
	return isReady() && source.id && audioEngine->isValidVoiceHandle(*source.id);
}
void AudioManagerAL::prepareClip(SoundResource& source) {
	source.data.validate();
	if (!source.clip) {
		source.clip = getClip(source.data);
	}
}
void AudioManagerAL::setModulation(SoundResource& source, float gain, float pitch) {
	if (!std::isfinite(gain) || gain < 0 || !std::isfinite(pitch) || pitch <= 0) {
		return;
	}
	source.gain = gain;
	source.pitch = pitch;
	if (isPlayingVoice(source)) {
		audioEngine->setVolume(*source.id, source.effectiveVolume());
		setPlaybackSpeed(source, pitch);
	}
}
void AudioManagerAL::setObstruction(SoundResource& source, float obstruction) {
	if (!source.data.occlusion || !isPlayingVoice(source)) {
		return;
	}
	source.obstruction = std::clamp(obstruction, 0.f, 1.f);
	audioEngine->setVolume(*source.id, source.effectiveVolume());
	audioEngine->setFilterParameter(*source.id, 0, SoLoud::BiquadResonantFilter::FREQUENCY, 1200.f);
	audioEngine->setFilterParameter(*source.id, 0, SoLoud::BiquadResonantFilter::WET, source.obstruction);
}

void AudioManagerAL::startVoice(SoundResource& source, bool paused, bool reserveForReload) {
	if (!isReady()) {
		return;
	}
	if (!source.mixer || !audioEngine->isValidVoiceHandle(source.mixer->bushandle)) {
		source.mixer = channel(source.data.route());
	}
	std::lock_guard lock(mVoiceMutex);
	if (reserveForReload && audioEngine->getVoiceCount() >= VOICE_COUNT) {
		throw std::runtime_error("No spare audio voice for reload: " + source.path);
	}
	auto& clip = *source.clip;
	const auto& config = source.data;
	const auto bus = source.getBusId();
	SoLoud::handle handle = 0;
	if (config.type == SoundType::BACKGROUND) {
		handle = audioEngine->playBackground(clip, source.effectiveVolume(), true, bus);
	}
	else if (config.is3D) {
		handle = audioEngine->play3d(
			clip, source.position.x, source.position.y, source.position.z, 0.0f, 0.0f, 0.0f, source.effectiveVolume(), true, bus);
	}
	else {
		handle = audioEngine->play(clip, source.effectiveVolume(), config.pan, true, bus);
	}
	if (!audioEngine->isValidVoiceHandle(handle)) {
		throw std::runtime_error("Cannot create audio voice: " + source.path);
	}
	source.id = handle;
	source.hasPosition = false;
	audioEngine->setLooping(handle, config.isLooped);
	if (reserveForReload) {
		audioEngine->setProtectVoice(handle, true);
	}
	audioEngine->setRelativePlaySpeed(handle, source.pitch);
	if (config.occlusion) {
		setObstruction(source, source.obstruction);
	}
	if (config.is3D && config.type != SoundType::BACKGROUND) {
		const bool legacy = config.attenuation == DistanceModel::Default && config.type == SoundType::MUSIC;
		const auto model = legacy ? DistanceModel::Linear : config.attenuation;
		unsigned nativeModel = SoLoud::AudioSource::NO_ATTENUATION;
		switch (model) {
		case DistanceModel::Linear:
			nativeModel = SoLoud::AudioSource::LINEAR_DISTANCE;
			break;
		case DistanceModel::Inverse:
			nativeModel = SoLoud::AudioSource::INVERSE_DISTANCE;
			break;
		case DistanceModel::Exponential:
			nativeModel = SoLoud::AudioSource::EXPONENTIAL_DISTANCE;
			break;
		default:
			break;
		}
		audioEngine->set3dSourceMinMaxDistance(handle, legacy ? 0.f : config.minDistance, config.maxDistance);
		audioEngine->set3dSourceAttenuation(handle, nativeModel, config.rolloff);
		audioEngine->set3dSourceDopplerFactor(handle, config.doppler);
	}
	audioEngine->setPause(handle, paused);
}

void AudioManagerAL::addSource(SoundResource& source) {
	if (source.data.state == SoundStatus::STOP) {
		stop(source);
		return;
	}
	if (!isReady()) {
		return;
	}
	if (isPlayingVoice(source)) {
		audioEngine->setPause(*source.id, source.data.state == SoundStatus::PAUSE);
		return;
	}
	prepareClip(source);
	startVoice(source, source.data.state == SoundStatus::PAUSE, false);
}

void AudioManagerAL::removeSource(SoundResource& source) {
	stop(source);
	source.id.reset();
	source.clip.reset();
}

AudioManagerAL::PreparedReload AudioManagerAL::prepareReload(const SoundResource& current, const SoundConfig& config, uint64_t generation) {
	const auto& source = UTILS::ServiceManager::Get<const ClipByteSource>();
	PreparedReload result { SoundResource(config.pathSoundSource, config), makeClipKey(source, config, generation) };
	config.validate();
	result.source.position = current.position;
	result.source.gain = current.gain;
	result.source.pitch = current.pitch;
	result.source.clip = loadClip(source, config);
	{
		std::lock_guard lock(mClipMutex);
		reserveClipCacheEntry(clipCache(config.type), result.clipKey);
	}
	if (isPlayingVoice(current) && config.state != SoundStatus::STOP) {
		startVoice(result.source, true, true);
	}
	return result;
}

void AudioManagerAL::finishReload(SoundResource& live, PreparedReload& prepared, bool committed) {
	removeSource(prepared.source);
	if (!committed) {
		return;
	}
	{
		std::lock_guard lock(mClipMutex);
		auto& cache = clipCache(live.data.type);
		// The cache may have been full or reclaimed this entry while the reload was prepared.
		if (const auto entry = cache.find(prepared.clipKey); entry != cache.end()) {
			entry->second = live.clip;
		}
	}
	if (live.id) {
		audioEngine->setProtectVoice(*live.id, false);
		if (live.data.state == SoundStatus::PLAY) {
			audioEngine->setPause(*live.id, false);
		}
	}
}
}

void IKIGAI::AUDIO::AudioManagerAL::updateSpatialAudio() {
	if (isReady()) {
		audioEngine->update3dAudio();
	}
}
void IKIGAI::AUDIO::AudioManagerAL::set3dSoundSpeedSpeed(float speed) {
	if (isReady()) {
		audioEngine->set3dSoundSpeed(speed);
	}
}

void IKIGAI::AUDIO::AudioManagerAL::setListenerPos(MATH::Vector3f pos, MATH::Vector3f dir) {
	if (!isReady()) {
		return;
	}
	audioEngine->set3dListenerPosition(pos.x, pos.y, pos.z);
	audioEngine->set3dListenerAt(dir.x, dir.y, dir.z);
}

void IKIGAI::AUDIO::AudioManagerAL::setSourcePos(const SoundResource& source, MATH::Vector3f pos) {
	if (!isReady() || !source.id) {
		return;
	}
	audioEngine->set3dSourcePosition(source.id.value(), pos.x, pos.y, pos.z);
}

void IKIGAI::AUDIO::AudioManagerAL::setListenerVelocity(MATH::Vector3f vel) {
	if (isReady()) {
		audioEngine->set3dListenerVelocity(vel.x, vel.y, vel.z);
	}
}
void IKIGAI::AUDIO::AudioManagerAL::setListenerUp(MATH::Vector3f up) {
	if (isReady()) {
		audioEngine->set3dListenerUp(up.x, up.y, up.z);
	}
}

void IKIGAI::AUDIO::AudioManagerAL::setSourceVelocity(SoundResource& source, MATH::Vector3f vel) {
	if (!isPlayingVoice(source)) {
		return;
	}
	audioEngine->set3dSourceVelocity(source.id.value(), vel.x, vel.y, vel.z);
}
void IKIGAI::AUDIO::AudioManagerAL::setSourceMinMaxDistance(SoundResource& source, float minDistance, float maxDistance) {
	if (!isPlayingVoice(source)) {
		return;
	}
	audioEngine->set3dSourceMinMaxDistance(source.id.value(), minDistance, maxDistance);
}
void IKIGAI::AUDIO::AudioManagerAL::setSourceAttenuation(SoundResource& source, unsigned int model, float factor) {
	if (!isPlayingVoice(source)) {
		return;
	}
	audioEngine->set3dSourceAttenuation(source.id.value(), model, factor);
}
void IKIGAI::AUDIO::AudioManagerAL::setSourceDopplerFactor(SoundResource& source, float factor) {
	if (!isPlayingVoice(source)) {
		return;
	}
	audioEngine->set3dSourceDopplerFactor(source.id.value(), factor);
}

void IKIGAI::AUDIO::AudioManagerAL::pauseAll() {
	if (isReady()) {
		audioEngine->setPauseAll(true);
	}
}

void IKIGAI::AUDIO::AudioManagerAL::unpauseAll() {
	if (isReady()) {
		audioEngine->setPauseAll(false);
	}
}

void IKIGAI::AUDIO::AudioManagerAL::stopAll() {
	if (isReady()) {
		audioEngine->stopAll();
	}
}

void IKIGAI::AUDIO::AudioManagerAL::stop(SoundResource& source) {
	source.data.state = SoundStatus::STOP;
	if (isReady() && source.id) {
		audioEngine->stop(*source.id);
		source.id.reset();
	}
}

void IKIGAI::AUDIO::AudioManagerAL::pause(SoundResource& source) {
	if (!isPlayingVoice(source)) {
		return;
	}
	source.data.state = SoundStatus::PAUSE;
	audioEngine->setPause(source.id.value(), true);
}

void IKIGAI::AUDIO::AudioManagerAL::unpause(SoundResource& source) {
	if (!isPlayingVoice(source)) {
		return;
	}
	source.data.state = SoundStatus::PLAY;
	audioEngine->setPause(source.id.value(), false);
}

void IKIGAI::AUDIO::AudioManagerAL::setPlaybackSpeed(const SoundResource& source, float speed) {
	if (isReady() && source.id && speed > 0.f) {
		audioEngine->setRelativePlaySpeed(*source.id, speed);
	}
}
void IKIGAI::AUDIO::AudioManagerAL::setVolume(SoundResource& source, float vol) {
	if (!isPlayingVoice(source)) {
		return;
	}
	audioEngine->setVolume(source.id.value(), (vol < 0.f ? 1.f : vol) * source.gain * (1.f - .72f * source.obstruction));
}
void IKIGAI::AUDIO::AudioManagerAL::setVolume(AudioMixerSource& source, float vol) {
	if (isReady()) {
		audioEngine->setVolume(source.bushandle, vol);
	}
}
void IKIGAI::AUDIO::AudioManagerAL::setGlobalVolume(float vol) {
	setBusVolume(AudioBus::Master, vol);
}

void IKIGAI::AUDIO::AudioManagerAL::setPan(SoundResource& source, float vol) {
	if (!isPlayingVoice(source)) {
		return;
	}
	audioEngine->setPan(source.id.value(), vol);
}

void IKIGAI::AUDIO::AudioManagerAL::setPan(AudioMixerSource& source, float vol) {
	if (isReady()) {
		audioEngine->setPan(source.bushandle, vol);
	}
}

void IKIGAI::AUDIO::AudioManagerAL::setFadePan(SoundResource& source, float val, std::chrono::duration<double> time) {
	if (!isPlayingVoice(source)) {
		return;
	}
	audioEngine->fadePan(source.id.value(), val, time.count());
}

void IKIGAI::AUDIO::AudioManagerAL::setFade(SoundResource& source, float val, std::chrono::duration<double> time) {
	if (!isPlayingVoice(source)) {
		return;
	}
	audioEngine->fadeVolume(source.id.value(), val, time.count());
}

void IKIGAI::AUDIO::AudioManagerAL::setLoop(SoundResource& source, bool isLooped) {
	if (!isPlayingVoice(source)) {
		return;
	}
	audioEngine->setLooping(source.id.value(), isLooped);
}

void IKIGAI::AUDIO::AudioManagerAL::play(SoundResource& source) {
	source.data.state = SoundStatus::PLAY;
	addSource(source);
}

bool IKIGAI::AUDIO::AudioManagerAL::seekSound(const SoundResource& source, double seconds) {
	if (!std::isfinite(seconds) || seconds < 0. || !isPlayingVoice(source) || source.data.type != SoundType::SOUND) {
		return false;
	}
	const auto wav = dynamic_cast<SoLoud::Wav*>(source.clip.get());
	if (!wav || seconds >= wav->getLength() || seconds * wav->mBaseSamplerate > std::numeric_limits<int>::max()) {
		return false;
	}
	return audioEngine->seek(*source.id, seconds) == SoLoud::SO_NO_ERROR && isPlayingVoice(source);
}

std::optional<double> IKIGAI::AUDIO::AudioManagerAL::playbackPosition(const SoundResource& source) const {
	if (!isReady() || !source.id || !audioEngine->isValidVoiceHandle(*source.id)) {
		return std::nullopt;
	}
	return audioEngine->getStreamPosition(*source.id);
}
