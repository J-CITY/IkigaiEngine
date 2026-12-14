#pragma once
#include "component.h"
#include "render2dModule/geometry2d.h"

namespace IKIGAI::ECS {
class NineSliceComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "NineSliceComponent";
		MATH::Vector4f Margins = MATH::Vector4f {};
		DRAW2D::Fill Fill = DRAW2D::Fill::Stretch;
		MATH::Vector2f Size = MATH::Vector2f {};

		template <class C> static void serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "NineSliceComponentType")
				.field(&Descriptor::Margins, "Margins", default_ { MATH::Vector4f {} })
				.field(&Descriptor::Fill, "Fill", default_ { DRAW2D::Fill::Stretch })
				.field(&Descriptor::Size, "Size", default_ { MATH::Vector2f {} });
		}
	};
	explicit NineSliceComponent(UTILS::Ref<Object> owner);
	NineSliceComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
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
template <> inline std::string GetType<NineSliceComponent>() {
	return "class IKIGAI::ECS::NineSliceComponent";
}
template <> inline std::string GetComponentName<NineSliceComponent>() {
	return "NineSliceComponent";
}
}
