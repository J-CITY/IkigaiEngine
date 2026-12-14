#pragma once
#include "component.h"
#include "render2dModule/geometry2d.h"

namespace IKIGAI::ECS {
class ParallaxLayerComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "ParallaxLayerComponent";
		MATH::Vector2f Factor = MATH::Vector2f { 1, 1 };
		MATH::Vector2f Speed = MATH::Vector2f {};
		bool RepeatX = false;
		bool RepeatY = false;

		template <class C> static void serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "ParallaxLayerComponentType")
				.field(&Descriptor::Factor, "Factor", default_ { MATH::Vector2f { 1, 1 } })
				.field(&Descriptor::Speed, "Speed", default_ { MATH::Vector2f {} })
				.field(&Descriptor::RepeatX, "RepeatX", default_ { false })
				.field(&Descriptor::RepeatY, "RepeatY", default_ { false });
		}
	};
	explicit ParallaxLayerComponent(UTILS::Ref<Object> owner);
	ParallaxLayerComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	static auto GetMembers() {
		return std::tuple {};
	}
	const Descriptor& settings() const {
		return mSettings;
	}
	const Descriptor& getDescriptor() const {
		return mSettings;
	}
	MATH::Vector2f offset() const;
	void onUpdate(std::chrono::duration<double> dt) override;

private:
	Descriptor mSettings {};
	double mTime = 0.;
};
template <> inline std::string GetType<ParallaxLayerComponent>() {
	return "class IKIGAI::ECS::ParallaxLayerComponent";
}
template <> inline std::string GetComponentName<ParallaxLayerComponent>() {
	return "ParallaxLayerComponent";
}
}
