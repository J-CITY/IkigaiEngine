#pragma once
#if USE_AI
#include "aiModule/perception.h"
#include "component.h"
namespace IKIGAI::ECS {

class PerceptionComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "PerceptionComponent";
		int Team = 0;
		float EyeHeight = 1.6f;
		float Range = 15.f;
		float Fov = 100.f;
		float Hearing = 12.f;
		float Memory = 3.f;
		std::string TargetKey = std::string {};
		std::string PositionKey = std::string {};
		std::string SeenKey = std::string {};
		std::string HeardKey = std::string {};
		template <class C> static void serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "PerceptionComponentType")
				.field(&Descriptor::Team, "Team", default_ { 0 })
				.field(&Descriptor::EyeHeight, "EyeHeight", default_ { 1.6f })
				.field(&Descriptor::Range, "Range", default_ { 15.f })
				.field(&Descriptor::Fov, "Fov", default_ { 100.f })
				.field(&Descriptor::Hearing, "Hearing", default_ { 12.f })
				.field(&Descriptor::Memory, "Memory", default_ { 3.f })
				.field(&Descriptor::TargetKey, "TargetKey", default_ { std::string {} })
				.field(&Descriptor::PositionKey, "PositionKey", default_ { std::string {} })
				.field(&Descriptor::SeenKey, "SeenKey", default_ { std::string {} })
				.field(&Descriptor::HeardKey, "HeardKey", default_ { std::string {} });
		}
	};
	explicit PerceptionComponent(UTILS::Ref<Object> owner);
	PerceptionComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	static auto GetMembers() {
		return std::tuple {};
	}
	Descriptor getDescriptor() const {
		return mSettings;
	}
	const Descriptor& settings() const {
		return mSettings;
	}

	AI::Contact contact {};
	void onDisable() override {
		contact = {};
	}

private:
	Descriptor mSettings {};
};
template <> inline std::string GetType<PerceptionComponent>() {
	return "class IKIGAI::ECS::PerceptionComponent";
}
template <> inline std::string GetComponentName<PerceptionComponent>() {
	return "PerceptionComponent";
}
}
#endif
