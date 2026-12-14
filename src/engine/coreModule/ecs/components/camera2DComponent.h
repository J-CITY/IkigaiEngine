#pragma once
#include "component.h"
#include "render2dModule/geometry2d.h"

namespace IKIGAI::ECS {
class Camera2DComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "Camera2DComponent";
		float Zoom = 1.f;
		float ReferenceHeight = 0.f;
		bool PixelPerfect = false;
		MATH::Vector4f Bounds = MATH::Vector4f {};
		MATH::Vector3f Ambient = MATH::Vector3f { .3f, .3f, .3f };
		int Priority = 0;

		template <class C> static void serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "Camera2DComponentType")
				.field(&Descriptor::Zoom, "Zoom", default_ { 1.f })
				.field(&Descriptor::ReferenceHeight, "ReferenceHeight", default_ { 0.f })
				.field(&Descriptor::PixelPerfect, "PixelPerfect", default_ { false })
				.field(&Descriptor::Bounds, "Bounds", default_ { MATH::Vector4f {} })
				.field(&Descriptor::Ambient, "Ambient", default_ { MATH::Vector3f { .3f, .3f, .3f } })
				.field(&Descriptor::Priority, "Priority", default_ { 0 });
		}
	};
	explicit Camera2DComponent(UTILS::Ref<Object> owner);
	Camera2DComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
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
template <> inline std::string GetType<Camera2DComponent>() {
	return "class IKIGAI::ECS::Camera2DComponent";
}
template <> inline std::string GetComponentName<Camera2DComponent>() {
	return "Camera2DComponent";
}
}
