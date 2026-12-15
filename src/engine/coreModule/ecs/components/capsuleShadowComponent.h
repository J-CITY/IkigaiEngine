#pragma once
#include "component.h"
#include "mathModule/math.h"
#include "utilsModule/serialization/jsonAdapters.h"
#include <memory>
#include <serdepp/attribute/default.hpp>
#include <vector>

namespace IKIGAI::ECS {
struct ShadowCapsule {
	MATH::Vector3f Start {};
	MATH::Vector3f End {};
	float Radius = .1f;
	float Strength = .7f;
	int Joint = -1;
	template <class Context> static void serde(Context& context, ShadowCapsule& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&ShadowCapsule::Start, "Start")
			.field(&ShadowCapsule::End, "End")
			.field(&ShadowCapsule::Radius, "Radius")
			.field(&ShadowCapsule::Strength, "Strength", default_ { .7f })
			.field(&ShadowCapsule::Joint, "Joint", default_ { -1 });
	}
};
class CapsuleShadowComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		std::vector<ShadowCapsule> Capsules {};
		template <class Context> static void serde(Context& context, Descriptor& value) {
			using namespace serde::attribute;
			serde::serde_struct(context, value).field(&Descriptor::Type, "CapsuleShadowComponentType").field(&Descriptor::Capsules, "Capsules");
		}
	};
	explicit CapsuleShadowComponent(UTILS::Ref<Object> object);
	CapsuleShadowComponent(UTILS::Ref<Object> object, const Descriptor& descriptor);
	CapsuleShadowComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	const Descriptor& getDescriptor() const {
		return mSettings;
	}

	static auto GetMembers() {
		return std::tuple {};
	}

private:
	Descriptor mSettings {};
};
template <> inline std::string GetType<CapsuleShadowComponent>() {
	return "class IKIGAI::ECS::CapsuleShadowComponent";
}
template <> inline std::string GetComponentName<CapsuleShadowComponent>() {
	return "CapsuleShadowComponent";
}
}
