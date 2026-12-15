#pragma once
#include "coreModule/ecs/components/component.h"
#include "guiModule/flexLayout.h"

namespace IKIGAI::ECS {
class FlexItemComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		GUI::FlexSizing Sizing {};
		template <class Context> static auto serde(Context& context, Descriptor& value) {
			serde::serde_struct(context, value)
				.field(&Descriptor::Type, "FlexItemComponentType")
				.field(&Descriptor::Sizing, "Sizing", serde::attribute::default_ { GUI::FlexSizing {} });
		}
	};
	explicit FlexItemComponent(UTILS::Ref<Object> object);
	FlexItemComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	[[nodiscard]] Descriptor getDescriptor() const;
	[[nodiscard]] const GUI::FlexSizing& sizing() const;
	void setSizing(const GUI::FlexSizing& sizing);
	static auto GetMembers() {
		return std::tuple {};
	}

private:
	GUI::FlexSizing mSizing {};
};
template <> inline std::string GetType<FlexItemComponent>() {
	return "class IKIGAI::ECS::FlexItemComponent";
}
template <> inline std::string GetComponentName<FlexItemComponent>() {
	return "FlexItemComponent";
}
}
