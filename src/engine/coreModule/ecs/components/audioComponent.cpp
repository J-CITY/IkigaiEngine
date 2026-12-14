#include "audioComponent.h"

#include "../object.h"
#include "resourceModule/serviceManager.h"
#include "transform.h"
#include <algorithm>
#include <cmath>

#include "resourceModule/audioSourceManager.h"

using namespace IKIGAI;
using namespace IKIGAI::ECS;

AudioComponent::AudioComponent(UTILS::Ref<ECS::Object> owner, std::string& path)
	: AudioComponent(owner) {
	setSourcePath(path);
}

AudioComponent::AudioComponent(UTILS::Ref<ECS::Object> owner, const Descriptor& descriptor)
	: AudioComponent(owner) {
	setSourcePath(descriptor.AudioPath);
}

AudioComponent::AudioComponent(UTILS::Ref<ECS::Object> owner)
	: ComponentBase(owner) {
	__NAME__ = "AudioComponent";
}

std::string AudioComponent::getSourcePath() const {
	return res ? res->path : std::string {};
}
void AudioComponent::setSourcePath(std::string path) {
	if (path.empty()) {
		res.reset();
		mPrepared.reset();
		return;
	}
	auto prepared = RESOURCES::ServiceManager::Get<RESOURCES::AudioSourceLoader>().loadClip(path);
	if (!prepared) {
		return;
	}
	auto voice = std::make_shared<AUDIO::SoundResource>(path, prepared->data);
	voice->clip = prepared->clip;
	voice->gain = prepared->data.initialGain;
	mPrepared = std::move(prepared);
	res = std::move(voice);
	syncPlayback();
}
void AudioComponent::syncPlayback() {
	if (!mStarted || !res) {
		return;
	}
	auto& manager = AUDIO::AudioManagerAL::GetInstance();
	if (res->data.state == AUDIO::SoundStatus::STOP) {
		manager.stop(*res);
		return;
	}
	if (!mEnabled) {
		const auto state = getState();
		manager.pause(*res);
		res->data.state = state;
		return;
	}
	if (auto* transform = obj->tryGetTransform()) {
		res->position = transform->getWorldPosition();
	}
	manager.addSource(*res);
}
void AudioComponent::onStart() {
	mStarted = true;
	syncPlayback();
}
void AudioComponent::onEnable() {
	mEnabled = true;
	syncPlayback();
}
void AudioComponent::onDisable() {
	mEnabled = false;
	syncPlayback();
}
void AudioComponent::onUpdate(std::chrono::duration<double>) {
	if (!res) {
		return;
	}
	auto& manager = AUDIO::AudioManagerAL::GetInstance();
	if (res->id && !manager.isPlayingVoice(*res)) {
		res->id.reset();
		res->data.state = AUDIO::SoundStatus::STOP;
	}
	if (mPrepared && mPrepared->clip != res->clip) {
		const auto state = res->data.state;
		manager.stop(*res);
		res->clip = mPrepared->clip;
		res->mixer.reset();
		res->data = mPrepared->data;
		res->data.state = state;
		res->obstruction = 0.f;
		res->blocked = false;
		syncPlayback();
	}
}
void AudioComponent::onDestroy() {
	mStarted = false;
	if (res && res->id) {
		AUDIO::AudioManagerAL::GetInstance().stop(*res);
	}
}
std::string AudioComponent::getSoundPath() const {
	return res ? res->data.pathSoundSource : std::string {};
}
void AudioComponent::setSoundPath(std::string path) {
	if (path != getSoundPath()) {
		setSourcePath(std::move(path));
	}
}
bool AudioComponent::getIs3D() const {
	return res && res->data.is3D;
}
void AudioComponent::setIs3D(bool val) {
	if (!res || res->data.is3D == val) {
		return;
	}
	const auto state = getState();
	AUDIO::AudioManagerAL::GetInstance().stop(*res);
	res->data.state = state;
	res->data.is3D = val;
	res->obstruction = 0.f;
	res->blocked = false;
	syncPlayback();
}
bool AudioComponent::getIsLooped() const {
	return res && res->data.isLooped;
}
void AudioComponent::setIsLooped(bool val) {
	if (!res) {
		return;
	}
	res->data.isLooped = val;
	AUDIO::AudioManagerAL::GetInstance().setLoop(*res, val);
}
float AudioComponent::getVolume() const {
	return res ? (res->data.volume < 0.f ? 1.f : res->data.volume) : 0.f;
}
void AudioComponent::setVolume(float val) {
	if (!res || !std::isfinite(val)) {
		return;
	}
	res->data.volume = std::max(val, 0.f);
	AUDIO::AudioManagerAL::GetInstance().setVolume(*res, res->data.volume);
}
float AudioComponent::getPan() const {
	return res ? res->data.pan : 0.f;
}
void AudioComponent::setPan(float val) {
	if (!res || !std::isfinite(val)) {
		return;
	}
	res->data.pan = std::clamp(val, -1.f, 1.f);
	AUDIO::AudioManagerAL::GetInstance().setPan(*res, res->data.pan);
}
AUDIO::SoundStatus AudioComponent::getState() const {
	if (!res || (res->id && !AUDIO::AudioManagerAL::GetInstance().isPlayingVoice(*res))) {
		return AUDIO::SoundStatus::STOP;
	}
	return res->data.state;
}
void AudioComponent::setState(AUDIO::SoundStatus val) {
	if (!res) {
		return;
	}
	res->data.state = val;
	syncPlayback();
}

AudioComponent::Descriptor AudioComponent::getDescriptor() const {
	Descriptor descriptor;
	descriptor.Type = GetType<AudioComponent>();
	descriptor.AudioPath = getSourcePath();
	return descriptor;
}

AudioListenerComponent::AudioListenerComponent(UTILS::Ref<ECS::Object> obj)
	: ComponentBase(obj) {
	__NAME__ = "AudioListenerComponent";
}

AudioListenerComponent::Descriptor AudioListenerComponent::getDescriptor() const {
	Descriptor descriptor;
	descriptor.Type = GetType<AudioListenerComponent>();
	return descriptor;
}

#include "coreModule/ecs/componentCatalog.h"
namespace {
[[maybe_unused]] const bool kRegisterComponents = [] {
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::AudioComponent>();
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::AudioListenerComponent>();
	return true;
}();
}
