#pragma once
#if USE_AI
#include "aiModule/navigation/navMesh.h"
#include "component.h"
namespace IKIGAI::ECS {

class NavObstacleComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "NavObstacleComponent";
		MATH::Vector3f Size = MATH::Vector3f { 1, 2, 1 };
		MATH::Vector3f Offset = MATH::Vector3f { 0, 1, 0 };
		bool BlocksPath = true;
		bool BlocksSight = true;
		template <class C> static void serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "NavObstacleComponentType")
				.field(&Descriptor::Size, "Size", default_ { MATH::Vector3f { 1, 2, 1 } })
				.field(&Descriptor::Offset, "Offset", default_ { MATH::Vector3f { 0, 1, 0 } })
				.field(&Descriptor::BlocksPath, "BlocksPath", default_ { true })
				.field(&Descriptor::BlocksSight, "BlocksSight", default_ { true });
		}
	};
	explicit NavObstacleComponent(UTILS::Ref<Object> owner);
	NavObstacleComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	static auto GetMembers() {
		return std::tuple {};
	}
	Descriptor getDescriptor() const {
		return mSettings;
	}
	const Descriptor& settings() const {
		return mSettings;
	}
	AI::Bounds bounds(const MATH::Matrix4f& transform) const;

private:
	Descriptor mSettings {};
};
template <> inline std::string GetType<NavObstacleComponent>() {
	return "class IKIGAI::ECS::NavObstacleComponent";
}
template <> inline std::string GetComponentName<NavObstacleComponent>() {
	return "NavObstacleComponent";
}
}
#endif
