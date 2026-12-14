#pragma once
#include "component.h"
#include "render2dModule/geometry2d.h"

namespace IKIGAI::ECS {
class ShadowOccluder2DComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "ShadowOccluder2DComponent";
		std::vector<MATH::Vector2f> Points = std::vector<MATH::Vector2f> {};
		bool Closed = true;
		int LightLayer = 0;

		template <class C> static void serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "ShadowOccluder2DComponentType")
				.field(&Descriptor::Points, "Points", default_ { std::vector<MATH::Vector2f> {} })
				.field(&Descriptor::Closed, "Closed", default_ { true })
				.field(&Descriptor::LightLayer, "LightLayer", default_ { 0 });
		}
	};
	explicit ShadowOccluder2DComponent(UTILS::Ref<Object> owner);
	ShadowOccluder2DComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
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
template <> inline std::string GetType<ShadowOccluder2DComponent>() {
	return "class IKIGAI::ECS::ShadowOccluder2DComponent";
}
template <> inline std::string GetComponentName<ShadowOccluder2DComponent>() {
	return "ShadowOccluder2DComponent";
}
}
