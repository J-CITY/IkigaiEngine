#pragma once
#include "coreModule/ecs/components/component.h"
#include "guiModule/flexLayout.h"
#include <unordered_map>

namespace IKIGAI::ECS {
struct FlexBreakpoint {
	float MinWidth = 0;
	GUI::FlexStyle Style {};
	template <class Context> static auto serde(Context& context, FlexBreakpoint& value) {
		serde::serde_struct(context, value).field(&FlexBreakpoint::MinWidth, "MinWidth").field(&FlexBreakpoint::Style, "Style");
	}
};

class FlexLayoutComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		MATH::Vector2f Size { -1, -1 };
		bool FillHeight = false;
		MATH::Vector4f Insets { 0, 0, 0, 0 };
		GUI::FlexStyle Style {};
		std::vector<FlexBreakpoint> Breakpoints {};
		template <class Context> static auto serde(Context& context, Descriptor& value) {
			using serde::attribute::default_;
			serde::serde_struct(context, value)
				.field(&Descriptor::Type, "FlexLayoutComponentType")
				.field(&Descriptor::Size, "Size", default_ { MATH::Vector2f(-1, -1) })
				.field(&Descriptor::FillHeight, "FillHeight", default_ { false })
				.field(&Descriptor::Insets, "Insets", default_ { MATH::Vector4f(0, 0, 0, 0) })
				.field(&Descriptor::Style, "Style", default_ { GUI::FlexStyle {} })
				.field(&Descriptor::Breakpoints, "Breakpoints", default_ { std::vector<FlexBreakpoint> {} });
		}
	};
	explicit FlexLayoutComponent(UTILS::Ref<Object> object);
	FlexLayoutComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	[[nodiscard]] Descriptor getDescriptor() const;
	[[nodiscard]] const Descriptor& settings() const;
	void configure(Descriptor settings);
	[[nodiscard]] const GUI::FlexStyle& styleFor(float width) const;
	static auto GetMembers() {
		return std::tuple {};
	}

	// Results belong to the container, never to the serialized transforms of its children.
	std::unordered_map<Entity, GUI::FlexBox> boxes {};
	MATH::Vector2f contentSize {};
	MATH::Vector2f viewportSize {};
	bool arranged = false;
	bool grid = false;
	struct TextMetrics {
		uint64_t signature = 0;
		uint64_t revision = 0;
		MATH::Vector2f natural {};
		float width = -1;
		float height = 0;
	};
	std::unordered_map<Entity, TextMetrics> textMetrics {};
	float measuredWidth = -1;
	float measuredHeight = 0;

private:
	Descriptor mSettings {};
};

template <> inline std::string GetType<FlexLayoutComponent>() {
	return "class IKIGAI::ECS::FlexLayoutComponent";
}
template <> inline std::string GetComponentName<FlexLayoutComponent>() {
	return "FlexLayoutComponent";
}
}
