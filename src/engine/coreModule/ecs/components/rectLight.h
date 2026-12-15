#pragma once

#include "lightComponent.h"

namespace IKIGAI::ECS {
// One-sided emitter. The transform controls position and orientation, dimensions are in world units.
class RectLight : public LightComponent {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "class IKIGAI::ECS::RectLight";
		MATH::Vector3f Color = { 1.f, 1.f, 1.f };
		float Intensity = 1.f;
		float Width = 1.f;
		float Height = 1.f;
		float Range = 20.f;
		bool CastShadows = false;

		template <class C> static void serde(C& context, Descriptor& value) {
			using namespace serde::attribute;
			serde::serde_struct(context, value)
				.field(&Descriptor::Type, "RectLightType")
				.field(&Descriptor::Color, "Color", default_ { MATH::Vector3f { 1.f, 1.f, 1.f } })
				.field(&Descriptor::Intensity, "Intensity", default_ { 1.f })
				.field(&Descriptor::Width, "Width", default_ { 1.f })
				.field(&Descriptor::Height, "Height", default_ { 1.f })
				.field(&Descriptor::Range, "Range", default_ { 20.f })
				.field(&Descriptor::CastShadows, "CastShadows", default_ { false });
		}
	};

	explicit RectLight(UTILS::Ref<Object> object);
	RectLight(UTILS::Ref<Object> object, const Descriptor& descriptor);
	RectLight(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	[[nodiscard]] Descriptor getDescriptor() const;
	[[nodiscard]] float getWidth() const;
	[[nodiscard]] float getHeight() const;
	[[nodiscard]] float getRange() const;
	void setWidth(float width);
	void setHeight(float height);
	void setRange(float range);

	static auto GetMembers() {
		const UTILS::Meta_t dimensions {
			{ UTILS::MetaParam::FLAGS, UTILS::MetaInfo::USE_IN_EDITOR_COMPONENT_INSPECTOR },
			{ UTILS::MetaParam::EDIT_RANGE, MATH::Vector2f { 0.001f, 10000.f } },
			{ UTILS::MetaParam::EDIT_STEP, 0.01f },
			{ UTILS::MetaParam::EDIT_WIDGET, UTILS::WidgetType::DRAG_FLOAT },
		};
		auto intensity = dimensions;
		intensity[UTILS::MetaParam::EDIT_RANGE] = MATH::Vector2f { 0.f, 10000.f };
		return std::tuple { UTILS::MakeMemberInfoLambda<RectLight, const MATH::Vector3f&>(
								"Color", [](RectLight& light) -> const MATH::Vector3f& { return light.getColor(); },
								[](RectLight& light, const MATH::Vector3f& value) { light.setColor(value); },
								UTILS::Meta_t { { UTILS::MetaParam::FLAGS, UTILS::MetaInfo::USE_IN_EDITOR_COMPONENT_INSPECTOR },
								{ UTILS::MetaParam::EDIT_WIDGET, UTILS::WidgetType::DRAG_COLOR_3 } }),
			UTILS::MakeMemberInfoLambda<RectLight, float>(
				"Intensity", [](RectLight& light) { return light.getIntensity(); }, [](RectLight& light, float value) { light.setIntensity(value); },
				intensity),
			UTILS::MakeMemberInfo("Width", &RectLight::getWidth, &RectLight::setWidth, dimensions),
			UTILS::MakeMemberInfo("Height", &RectLight::getHeight, &RectLight::setHeight, dimensions),
			UTILS::MakeMemberInfo("Range", &RectLight::getRange, &RectLight::setRange, dimensions),
			UTILS::MakeMemberInfoLambda<RectLight, bool>(
				"CastShadows", [](RectLight& light) { return light.getCastShadows(); },
				[](RectLight& light, bool value) { light.setCastShadows(value); },
				UTILS::Meta_t { { UTILS::MetaParam::FLAGS, UTILS::MetaInfo::USE_IN_EDITOR_COMPONENT_INSPECTOR },
				{ UTILS::MetaParam::EDIT_WIDGET, UTILS::WidgetType::BOOL } }) };
	}
};

template <> inline std::string GetType<RectLight>() {
	return "class IKIGAI::ECS::RectLight";
}
template <> inline std::string GetComponentName<RectLight>() {
	return "RectLight";
}
}
