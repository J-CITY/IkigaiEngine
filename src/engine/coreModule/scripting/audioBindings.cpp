#include "audioBindings.h"
#include "audioModule/audioEvents.h"
#include "audioModule/audioManager.h"
#include "coreModule/ecs/components/audioBlendComponent.h"
#include "coreModule/ecs/components/speechComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "coreModule/ecs/object.h"
#include "resourceModule/audioSourceManager.h"
#include "resourceModule/serviceManager.h"
#include <magic_enum.hpp>

namespace IKIGAI::SCRIPTING::Audio {
namespace {
	std::shared_ptr<AUDIO::SoundResource> load(const std::string& path) {
		return RESOURCES::ServiceManager::Get<RESOURCES::AudioSourceLoader>().loadClip(path);
	}
}
uint32_t play(const std::string& path) {
	auto clip = load(path);
	return clip ? AUDIO::AudioEvents::instance().playOneShot(*clip) : 0;
}
uint32_t playAt(const std::string& path, float x, float y, float z) {
	auto clip = load(path);
	return clip ? AUDIO::AudioEvents::instance().playOneShot(*clip, MATH::Vector3f { x, y, z }) : 0;
}
uint32_t playAttached(ECS::Object& owner, const std::string& path) {
	auto clip = load(path);
	if (!clip) {
		return 0;
	}
	return AUDIO::AudioEvents::instance().playOneShot(*clip, {},
		[weak = owner.weak_from_this(), handle = owner.getWorld().getComponentManager()->getComponentHandle<ECS::TransformComponent>(owner.getID())]()
			-> std::optional<MATH::Vector3f> {
			if (auto target = weak.lock(); target && target->getIsActive()) {
				if (const auto* transform = std::as_const(*target->getWorld().getComponentManager()).resolveComponent(handle)) {
					return transform->getWorldPosition();
				}
			}
			return {};
		});
}
uint32_t music(const std::string& path, float fadeSeconds) {
	if (!path.ends_with(".sound")) {
		AUDIO::SoundConfig config;
		config.type = AUDIO::SoundType::MUSIC;
		config.pathSoundSource = path;
		return AUDIO::AudioEvents::instance().music(AUDIO::SoundResource(path, config), fadeSeconds);
	}
	auto clip = load(path);
	return clip ? AUDIO::AudioEvents::instance().music(*clip, fadeSeconds) : 0;
}
uint32_t speak(const std::string& text) {
	return AUDIO::AudioEvents::instance().speak(text);
}
bool speakOn(ECS::Object& owner, const std::string& text) {
	auto speaker = owner.getComponent<ECS::SpeechComponent>();
	return speaker && speaker->speak(text);
}
bool stopSpeech(ECS::Object& owner) {
	auto speaker = owner.getComponent<ECS::SpeechComponent>();
	if (!speaker || !speaker->playing()) {
		return false;
	}
	speaker->stop();
	return true;
}
bool setBusVolume(const std::string& name, float volume) {
	const auto bus = magic_enum::enum_cast<AUDIO::AudioBus>(name);
	if (!bus || *bus == AUDIO::AudioBus::Auto || !std::isfinite(volume) || volume < 0.f) {
		return false;
	}
	AUDIO::AudioManagerAL::GetInstance().setBusVolume(*bus, volume);
	return true;
}
bool muteBus(const std::string& name, bool muted) {
	const auto bus = magic_enum::enum_cast<AUDIO::AudioBus>(name);
	if (!bus || *bus == AUDIO::AudioBus::Auto) {
		return false;
	}
	AUDIO::AudioManagerAL::GetInstance().muteBus(*bus, muted);
	return true;
}
void pauseGame(bool paused) {
	AUDIO::AudioManagerAL::GetInstance().pauseGame(paused);
}
bool stop(uint32_t id) {
	return AUDIO::AudioEvents::instance().stop(id);
}
bool setParameter(ECS::Object& owner, const std::string& name, float value) {
	if (auto component = owner.getComponent<ECS::AudioBlendComponent>()) {
		auto& blend = component->parameters();
		if (auto id = blend.resolve(name)) {
			blend.set(*id, value);
			return true;
		}
	}
	return false;
}
}
