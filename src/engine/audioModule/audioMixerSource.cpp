#include "audioMixerSource.h"

#include "audioManager.h"

using namespace IKIGAI;
using namespace IKIGAI::AUDIO;

AudioMixerSource::AudioMixerSource()
	: AudioMixerSource(AudioManagerAL::GetInstance()) { }
AudioMixerSource::AudioMixerSource(AudioManagerAL& manager) {
	bushandle = manager.playBus(bus);
}
void AudioMixerSource::setFilter(unsigned slot, SoLoud::Filter* filter) {
	bus.setFilter(slot, filter);
}

void AudioMixerSource::setPreset(const std::string& preset) {
	if (current == preset) {
		return;
	}
	if (!presets.contains(preset)) {
		// problem
		return;
	}
	current = preset;
	auto& config = presets.at(current);

	auto& audioManager = AudioManagerAL::GetInstance();

	audioManager.setVolume(*this, config.volume);
	audioManager.setPan(*this, config.pan);
}

void AudioMixerSource::stop() {
	bus.stop();
}
