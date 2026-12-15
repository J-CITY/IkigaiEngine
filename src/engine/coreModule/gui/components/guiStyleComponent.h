#pragma once
#include "guiThemeComponent.h"
namespace IKIGAI::ECS {
class GuiStyleComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		std::string Style {};
		template <class C> static auto serde(C& c, Descriptor& v) {
			serde::serde_struct(c, v).field(&Descriptor::Type, "GuiStyleComponentType").field(&Descriptor::Style, "Style");
		}
	};
	explicit GuiStyleComponent(UTILS::Ref<Object> object);
	GuiStyleComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	[[nodiscard]] Descriptor getDescriptor() const;
	static auto GetMembers() {
		return std::tuple {};
	}
	void resolve();
	const GuiStyleRule* rule() const;
	MATH::Vector4f color(MATH::Vector4f original) const;
	static float textSize(const Object& object, float fallback);

private:
	Descriptor mSettings {};
	UTILS::WeakPtr<GuiThemeComponent> mTheme {};
	size_t mIndex = 0;
};
template <> inline std::string GetType<GuiStyleComponent>() {
	return "class IKIGAI::ECS::GuiStyleComponent";
}
template <> inline std::string GetComponentName<GuiStyleComponent>() {
	return "GuiStyleComponent";
}

}
