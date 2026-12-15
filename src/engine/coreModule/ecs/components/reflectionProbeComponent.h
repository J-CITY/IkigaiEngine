#pragma once
#include "component.h"
#include "mathModule/math.h"
#include "utilsModule/serialization/jsonAdapters.h"
#include <memory>
#include <serdepp/attribute/default.hpp>
#include <vector>

namespace IKIGAI::RENDER {
class TextureInterface;
}
namespace IKIGAI::ECS {

class ReflectionProbeComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		std::string Atlas {};
		MATH::Vector3f HalfExtent { 1, 1, 1 };
		bool Sphere = false;
		float BlendDistance = .25f;
		float Intensity = 1.f;
		int Priority = 0;
		template <class Context> static void serde(Context& context, Descriptor& value) {
			using namespace serde::attribute;
			serde::serde_struct(context, value)
				.field(&Descriptor::Type, "ReflectionProbeComponentType")
				.field(&Descriptor::Atlas, "Atlas")
				.field(&Descriptor::HalfExtent, "HalfExtent")
				.field(&Descriptor::Sphere, "Sphere", default_ { false })
				.field(&Descriptor::BlendDistance, "BlendDistance", default_ { .25f })
				.field(&Descriptor::Intensity, "Intensity", default_ { 1.f })
				.field(&Descriptor::Priority, "Priority", default_ { 0 });
		}
	};
	explicit ReflectionProbeComponent(UTILS::Ref<Object> object);
	ReflectionProbeComponent(UTILS::Ref<Object> object, const Descriptor& descriptor);
	ReflectionProbeComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	const Descriptor& getDescriptor() const {
		return mSettings;
	}
	const std::shared_ptr<RENDER::TextureInterface>& atlas() const {
		return mAtlas;
	}
	void setAtlas(const std::string& path);
	static auto GetMembers() {
		return std::tuple {};
	}

private:
	Descriptor mSettings {};
	std::shared_ptr<RENDER::TextureInterface> mAtlas {};
};
template <> inline std::string GetType<ReflectionProbeComponent>() {
	return "class IKIGAI::ECS::ReflectionProbeComponent";
}
template <> inline std::string GetComponentName<ReflectionProbeComponent>() {
	return "ReflectionProbeComponent";
}
}
