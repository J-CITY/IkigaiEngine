#pragma once
#include "component.h"
#include "mathModule/math.h"
#include "utilsModule/serialization/jsonAdapters.h"

namespace IKIGAI::ECS {
// The projector is a unit box in local space. Its +Z axis faces the receiver's normal.
class DecalComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = {};
		bool Enabled = true;
		MATH::Vector4f Color = { 1.f, 1.f, 1.f, 1.f };
		MATH::Vector4f AtlasRect = { 0.f, 0.f, 1.f, 1.f };
		float Roughness = -1.f;
		float Metallic = -1.f;
		float NormalStrength = 0.f;
		float Emission = 0.f;
		float MaxAngle = 75.f;
		float FadeDistance = 50.f;
		int Priority = 0;
		int Channels = 7;

		template <class C> static void serde(C& context, Descriptor& value) {
			using namespace serde::attribute;
			serde::serde_struct(context, value)
				.field(&Descriptor::Type, "DecalComponentType")
				.field(&Descriptor::Enabled, "Enabled", default_ { true })
				.field(&Descriptor::Color, "Color", default_ { MATH::Vector4f { 1.f, 1.f, 1.f, 1.f } })
				.field(&Descriptor::AtlasRect, "AtlasRect", default_ { MATH::Vector4f { 0.f, 0.f, 1.f, 1.f } })
				.field(&Descriptor::Roughness, "Roughness", default_ { -1.f })
				.field(&Descriptor::Metallic, "Metallic", default_ { -1.f })
				.field(&Descriptor::NormalStrength, "NormalStrength", default_ { 0.f })
				.field(&Descriptor::Emission, "Emission", default_ { 0.f })
				.field(&Descriptor::MaxAngle, "MaxAngle", default_ { 75.f })
				.field(&Descriptor::FadeDistance, "FadeDistance", default_ { 50.f })
				.field(&Descriptor::Priority, "Priority", default_ { 0 })
				.field(&Descriptor::Channels, "Channels", default_ { 7 });
		}
	};
	explicit DecalComponent(UTILS::Ref<Object> object);
	DecalComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	Descriptor getDescriptor() const;
	void setDescriptor(const Descriptor& descriptor);
	const Descriptor& settings() const {
		return mSettings;
	}
	static auto GetMembers() {
		return std::tuple {};
	}

private:
	Descriptor mSettings {};
};
template <> inline std::string GetType<DecalComponent>() {
	return "class IKIGAI::ECS::DecalComponent";
}
template <> inline std::string GetComponentName<DecalComponent>() {
	return "DecalComponent";
}
}
