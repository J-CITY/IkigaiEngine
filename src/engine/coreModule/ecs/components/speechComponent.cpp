#include "speechComponent.h"
#include "audioModule/audioManager.h"
#include "coreModule/ecs/componentCatalog.h"
#include "facialAnimationComponent.h"

namespace IKIGAI::ECS {
namespace {
	const bool registered = ComponentCatalog::enroll<SpeechComponent>();
}
SpeechComponent::SpeechComponent(UTILS::Ref<Object> owner)
	: SpeechComponent(owner, Descriptor {}) { }
SpeechComponent::SpeechComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<SpeechComponent>();
	mSettings.Voice.validate();
}
void SpeechComponent::onStart() {
	if (mSettings.AutoPlay && !mSettings.Text.empty()) {
		speak(mSettings.Text);
	}
}
bool SpeechComponent::speak(const std::string& phrase) {
	return speak(phrase, mSettings.Voice);
}
bool SpeechComponent::speak(const std::string& phrase, const AUDIO::SpeechSettings& voice) {
	if (!obj->getIsActive() || !AUDIO::AudioManagerAL::GetInstance().isReady()) {
		return false;
	}
	mPlayer = std::make_unique<AUDIO::SpeechPlayer>(phrase, voice);
	syncMouth();
	return true;
}
void SpeechComponent::onDisable() {
	stop();
}
void SpeechComponent::onDestroy() {
	stop();
}
void SpeechComponent::onLateUpdate(std::chrono::duration<double>) {
	syncMouth();
}
void SpeechComponent::syncMouth() {
	if (!mPlayer) {
		return;
	}
	auto pose = mPlayer->sample();
	applyPose(pose);
	if (!pose) {
		mPlayer.reset();
	}
}
void SpeechComponent::stop() {
	if (!mPlayer) {
		return;
	}
	mPlayer.reset();
	applyPose({});
}
void SpeechComponent::applyPose(std::optional<AUDIO::MouthPose> pose) {
	if (auto face = obj->getComponent<FacialAnimationComponent>()) {
		if (face->hasTarget(mSettings.JawTarget)) {
			face->setWeightOverride(mSettings.JawTarget, pose ? std::optional { pose->jaw } : std::nullopt);
		}
		if (face->hasTarget(mSettings.RoundTarget)) {
			face->setWeightOverride(mSettings.RoundTarget, pose ? std::optional { pose->round } : std::nullopt);
		}
	}
}
}
