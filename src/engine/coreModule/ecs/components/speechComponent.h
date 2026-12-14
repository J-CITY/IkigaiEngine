#pragma once
#include "audioModule/speech.h"
#include "component.h"

namespace IKIGAI::ECS {
class SpeechComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "SpeechComponent";
		std::string Text {};
		bool AutoPlay = false;
		AUDIO::SpeechSettings Voice {};
		std::string JawTarget = "Jaw open";
		std::string RoundTarget = "Lip round";
		template <class C> static void serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "SpeechComponentType")
				.field(&Descriptor::Text, "Text", default_ { std::string {} })
				.field(&Descriptor::AutoPlay, "AutoPlay", default_ { false })
				.field(&Descriptor::Voice, "Voice", default_ { AUDIO::SpeechSettings {} })
				.field(&Descriptor::JawTarget, "JawTarget", default_ { std::string { "Jaw open" } })
				.field(&Descriptor::RoundTarget, "RoundTarget", default_ { std::string { "Lip round" } });
		}
	};
	explicit SpeechComponent(UTILS::Ref<Object> owner);
	SpeechComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	const Descriptor& getDescriptor() const {
		return mSettings;
	}
	static auto GetMembers() {
		return std::tuple {};
	}
	void onStart() override;
	void onDisable() override;
	void onDestroy() override;
	void onLateUpdate(std::chrono::duration<double>) override;
	bool speak(const std::string& phrase);
	bool speak(const std::string& phrase, const AUDIO::SpeechSettings& voice);
	void stop();
	bool playing() const {
		return mPlayer != nullptr;
	}
	void syncMouth();

private:
	Descriptor mSettings {};
	std::unique_ptr<AUDIO::SpeechPlayer> mPlayer {};
	void applyPose(std::optional<AUDIO::MouthPose> pose);
};
template <> inline std::string GetType<SpeechComponent>() {
	return "class IKIGAI::ECS::SpeechComponent";
}
template <> inline std::string GetComponentName<SpeechComponent>() {
	return "SpeechComponent";
}
}
