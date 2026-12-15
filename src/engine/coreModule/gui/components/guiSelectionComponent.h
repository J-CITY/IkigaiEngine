#pragma once
#include "coreModule/ecs/components/component.h"
namespace IKIGAI::ECS {
class GuiSelectionComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		std::string Selected {};
		template <class C> static auto serde(C& c, Descriptor& v) {
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "GuiSelectionComponentType")
				.field(&Descriptor::Selected, "Selected", serde::attribute::default_ { std::string {} });
		}
	};
	explicit GuiSelectionComponent(UTILS::Ref<Object> object);
	GuiSelectionComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	[[nodiscard]] Descriptor getDescriptor() const;
	static auto GetMembers() {
		return std::tuple {};
	}
	void resolve();
	void select(Object& child);
	std::shared_ptr<Object> selected() const;

private:
	Descriptor mSettings {};
	std::weak_ptr<Object> mSelected {};
};
template <> inline std::string GetType<GuiSelectionComponent>() {
	return "class IKIGAI::ECS::GuiSelectionComponent";
}
template <> inline std::string GetComponentName<GuiSelectionComponent>() {
	return "GuiSelectionComponent";
}

}
