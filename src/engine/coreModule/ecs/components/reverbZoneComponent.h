#pragma once
#include "component.h"
namespace IKIGAI::ECS {
class ReverbZoneComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "ReverbZoneComponent";
		float Radius = 10.f;
		float BlendDistance = 2.f;
		float Wet = .25f;
		int Priority = 0;
		template <class C> static void serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "ReverbZoneComponentType")
				.field(&Descriptor::Radius, "Radius", default_ { 10.f })
				.field(&Descriptor::BlendDistance, "BlendDistance", default_ { 2.f })
				.field(&Descriptor::Wet, "Wet", default_ { .25f })
				.field(&Descriptor::Priority, "Priority", default_ { 0 });
		}
	};
	explicit ReverbZoneComponent(UTILS::Ref<Object> owner);
	ReverbZoneComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	const Descriptor& getDescriptor() const {
		return mSettings;
	}
	static auto GetMembers() {
		return std::tuple {};
	}
	float wetAt(float distance) const;

private:
	Descriptor mSettings {};
};
template <> inline std::string GetType<ReverbZoneComponent>() {
	return "class IKIGAI::ECS::ReverbZoneComponent";
}
template <> inline std::string GetComponentName<ReverbZoneComponent>() {
	return "ReverbZoneComponent";
}
}
