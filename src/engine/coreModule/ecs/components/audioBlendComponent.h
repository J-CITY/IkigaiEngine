#pragma once
#include "audioModule/audioBlend.h"
#include "component.h"
namespace IKIGAI::ECS {
class AudioBlendComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "AudioBlendComponent";
		std::vector<AUDIO::AudioParameter> Parameters {};
		std::vector<AUDIO::AudioLayer> Layers {};
		template <class C> static void serde(C& c, Descriptor& v) {
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "AudioBlendComponentType")
				.field(&Descriptor::Parameters, "Parameters")
				.field(&Descriptor::Layers, "Layers");
		}
	};
	explicit AudioBlendComponent(UTILS::Ref<Object> owner);
	AudioBlendComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	const Descriptor& getDescriptor() const {
		return mSettings;
	}
	static auto GetMembers() {
		return std::tuple {};
	}
	void onStart() override;
	void onLateUpdate(std::chrono::duration<double> dt) override;
	AUDIO::AudioBlend& parameters() {
		return mBlend;
	}

private:
	Descriptor mSettings {};
	AUDIO::AudioBlend mBlend;
	std::vector<std::weak_ptr<Object>> mSources {};
};
template <> inline std::string GetType<AudioBlendComponent>() {
	return "class IKIGAI::ECS::AudioBlendComponent";
}
template <> inline std::string GetComponentName<AudioBlendComponent>() {
	return "AudioBlendComponent";
}
}
