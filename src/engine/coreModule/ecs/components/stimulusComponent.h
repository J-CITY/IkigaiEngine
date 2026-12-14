#pragma once
#if USE_AI
#include "aiModule/perception.h"
#include "component.h"
namespace IKIGAI::ECS {

class StimulusComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "StimulusComponent";
		int Team = 0;
		bool Visible = true;
		float Height = 1.f;
		float NoiseRadius = 0.f;
		template <class C> static void serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "StimulusComponentType")
				.field(&Descriptor::Team, "Team", default_ { 0 })
				.field(&Descriptor::Visible, "Visible", default_ { true })
				.field(&Descriptor::Height, "Height", default_ { 1.f })
				.field(&Descriptor::NoiseRadius, "NoiseRadius", default_ { 0.f });
		}
	};
	explicit StimulusComponent(UTILS::Ref<Object> owner);
	StimulusComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	static auto GetMembers() {
		return std::tuple {};
	}
	Descriptor getDescriptor() const {
		return mSettings;
	}
	const Descriptor& settings() const {
		return mSettings;
	}

	void emit(float radius, float duration);
	float sample(float dt);
	void onDisable() override {
		mRemaining = 0;
	}

private:
	float mRemaining = 0;
	float mRadius = 0;

private:
	Descriptor mSettings {};
};
template <> inline std::string GetType<StimulusComponent>() {
	return "class IKIGAI::ECS::StimulusComponent";
}
template <> inline std::string GetComponentName<StimulusComponent>() {
	return "StimulusComponent";
}
}
#endif
