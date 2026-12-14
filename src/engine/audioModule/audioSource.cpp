#include "audioSource.h"

#include "audioManager.h"
#include "audioMixerSource.h"
#include <cmath>
#include <stdexcept>
#include <utility>

using namespace IKIGAI;
using namespace IKIGAI::AUDIO;

AudioBus SoundConfig::route() const {
	if (bus != AudioBus::Auto) {
		return bus;
	}
	return type == SoundType::SOUND ? AudioBus::SFX : AudioBus::Music;
}

void SoundConfig::validate() const {
	const bool linear = attenuation == DistanceModel::Linear || (attenuation == DistanceModel::Default && type == SoundType::MUSIC);
	if (!((!linear || rolloff <= 1.f) && std::isfinite(volume) && (volume == -1.f || volume >= 0.f) && pan >= -1.f && pan <= 1.f && minDistance > 0.f
			&& maxDistance > minDistance && std::isfinite(maxDistance) && rolloff >= 0.f && std::isfinite(rolloff) && doppler >= 0.f && doppler <= 1.f
			&& initialGain >= 0.f && std::isfinite(initialGain) && cooldown >= 0.f && std::isfinite(cooldown) && maxInstances > 0
			&& bus >= AudioBus::Auto && bus <= AudioBus::Ambience && attenuation >= DistanceModel::Default
			&& attenuation <= DistanceModel::Exponential)) {
		throw std::invalid_argument("Invalid audio settings for " + pathSoundSource);
	}
}

float SoundResource::effectiveVolume() const {
	return (data.volume < 0.f ? 1.f : data.volume) * gain * (1.f - .72f * obstruction);
}

SoundResource::SoundResource(SoundResource&& other) noexcept
	: id(std::exchange(other.id, std::nullopt))
	, path(std::move(other.path))
	, data(std::move(other.data))
	, mixer(std::move(other.mixer))
	, clip(std::move(other.clip))
	, position(other.position)
	, previousPosition(other.previousPosition)
	, gain(other.gain)
	, pitch(other.pitch)
	, obstruction(other.obstruction)
	, blocked(other.blocked)
	, hasPosition(other.hasPosition) { }

SoundResource::~SoundResource() {
	if (id) {
		AudioManagerAL::GetInstance().stop(*this);
	}
}

unsigned SoundResource::getBusId() {
	return mixer ? mixer->getIdBus() : 0;
}

void SoundResource::swapReloadedSource(SoundResource& replacement) noexcept {
	using std::swap;
	swap(data, replacement.data);
	swap(path, replacement.path);
	swap(id, replacement.id);
	clip.swap(replacement.clip);
	mixer.swap(replacement.mixer);
}
