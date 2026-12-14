#pragma once
#include <cstdint>
#include <string>
namespace IKIGAI::ECS {
class Object;
}
namespace IKIGAI::SCRIPTING::Audio {
uint32_t play(const std::string& path);
uint32_t playAt(const std::string& path, float x, float y, float z);
uint32_t playAttached(ECS::Object& owner, const std::string& path);
uint32_t music(const std::string& path, float fadeSeconds);
uint32_t speak(const std::string& text);
bool speakOn(ECS::Object& owner, const std::string& text);
bool stopSpeech(ECS::Object& owner);
bool setBusVolume(const std::string& name, float volume);
bool muteBus(const std::string& name, bool muted);
void pauseGame(bool paused);
bool stop(uint32_t id);
bool setParameter(ECS::Object& owner, const std::string& name, float value);
}
