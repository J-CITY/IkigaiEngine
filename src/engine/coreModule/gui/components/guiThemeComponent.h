#pragma once
#include "coreModule/ecs/components/component.h"
#include "mathModule/math.h"
#include <optional>
#include <vector>
namespace IKIGAI::ECS {
struct GuiStyleRule {
	std::string Name {};
	MATH::Vector4f Color { 1, 1, 1, 1 };
	std::optional<MATH::Vector4f> Contrast {};
	std::optional<float> TextSize {};
	std::optional<float> Gap {};
	std::optional<MATH::Vector4f> Padding {};
	template <class C> static auto serde(C& c, GuiStyleRule& v) {
		serde::serde_struct(c, v)
			.field(&GuiStyleRule::Name, "Name")
			.field(&GuiStyleRule::Color, "Color", serde::attribute::default_ { MATH::Vector4f(1, 1, 1, 1) })
			.field(&GuiStyleRule::Contrast, "Contrast")
			.field(&GuiStyleRule::TextSize, "TextSize")
			.field(&GuiStyleRule::Gap, "Gap")
			.field(&GuiStyleRule::Padding, "Padding");
	}
};
struct GuiStateColors {
	MATH::Vector4f Hover { 0.34f, 0.54f, 0.76f, 1 };
	MATH::Vector4f Focus { 0.92f, 0.68f, 0.16f, 1 };
	MATH::Vector4f Pressed { 0.16f, 0.56f, 0.63f, 1 };
	MATH::Vector4f Selected { 0.2f, 0.44f, 0.54f, 1 };
	MATH::Vector4f Disabled { 0.22f, 0.24f, 0.28f, 1 };
	template <class C> static auto serde(C& c, GuiStateColors& v) {
		serde::serde_struct(c, v)
			.field(&GuiStateColors::Hover, "Hover", serde::attribute::default_ { GuiStateColors {}.Hover })
			.field(&GuiStateColors::Focus, "Focus", serde::attribute::default_ { GuiStateColors {}.Focus })
			.field(&GuiStateColors::Pressed, "Pressed", serde::attribute::default_ { GuiStateColors {}.Pressed })
			.field(&GuiStateColors::Selected, "Selected", serde::attribute::default_ { GuiStateColors {}.Selected })
			.field(&GuiStateColors::Disabled, "Disabled", serde::attribute::default_ { GuiStateColors {}.Disabled });
	}
};
class GuiThemeComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		std::vector<GuiStyleRule> Styles {};
		GuiStateColors States {};
		std::optional<GuiStateColors> ContrastStates {};
		bool HighContrast = false;
		template <class C> static auto serde(C& c, Descriptor& v) {
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "GuiThemeComponentType")
				.field(&Descriptor::Styles, "Styles")
				.field(&Descriptor::States, "States", serde::attribute::default_ { GuiStateColors {} })
				.field(&Descriptor::ContrastStates, "ContrastStates")
				.field(&Descriptor::HighContrast, "HighContrast", serde::attribute::default_ { false });
		}
	};
	explicit GuiThemeComponent(UTILS::Ref<Object> object);
	GuiThemeComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	[[nodiscard]] Descriptor getDescriptor() const;
	static auto GetMembers() {
		return std::tuple {};
	}

	size_t resolve(const std::string& name) const;
	const GuiStyleRule& rule(size_t index) const;
	const GuiStateColors& states() const;
	bool highContrast() const;
	void setHighContrast(bool enabled);

private:
	Descriptor mSettings {};
};
UTILS::WeakPtr<GuiThemeComponent> nearestGuiTheme(const Object& object);
template <> inline std::string GetType<GuiThemeComponent>() {
	return "class IKIGAI::ECS::GuiThemeComponent";
}
template <> inline std::string GetComponentName<GuiThemeComponent>() {
	return "GuiThemeComponent";
}

}
