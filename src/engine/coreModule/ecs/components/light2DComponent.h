#pragma once
#include "component.h"
#include "render2dModule/geometry2d.h"

namespace IKIGAI::ECS {
class Light2DComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "Light2DComponent";
		MATH::Vector3f Color = MATH::Vector3f { 1, 1, 1 };
		float Intensity = 1.f;
		float Radius = 128.f;
		float Height = 32.f;
		float ConeDegrees = 360.f;
		float DirectionDegrees = 0.f;
		bool Shadows = true;
		int LightLayer = 0;

		template <class C> static void serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "Light2DComponentType")
				.field(&Descriptor::Color, "Color", default_ { MATH::Vector3f { 1, 1, 1 } })
				.field(&Descriptor::Intensity, "Intensity", default_ { 1.f })
				.field(&Descriptor::Radius, "Radius", default_ { 128.f })
				.field(&Descriptor::Height, "Height", default_ { 32.f })
				.field(&Descriptor::ConeDegrees, "ConeDegrees", default_ { 360.f })
				.field(&Descriptor::DirectionDegrees, "DirectionDegrees", default_ { 0.f })
				.field(&Descriptor::Shadows, "Shadows", default_ { true })
				.field(&Descriptor::LightLayer, "LightLayer", default_ { 0 });
		}
	};
	explicit Light2DComponent(UTILS::Ref<Object> owner);
	Light2DComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	static auto GetMembers() {
		return std::tuple {};
	}
	const Descriptor& settings() const {
		return mSettings;
	}
	const Descriptor& getDescriptor() const {
		return mSettings;
	}

private:
	Descriptor mSettings {};
};
template <> inline std::string GetType<Light2DComponent>() {
	return "class IKIGAI::ECS::Light2DComponent";
}
template <> inline std::string GetComponentName<Light2DComponent>() {
	return "Light2DComponent";
}
}
