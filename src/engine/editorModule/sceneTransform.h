#pragma once
#include "mathModule/math.h"
namespace IKIGAI::ECS {
class Object;
}
namespace IKIGAI::EDITOR {
struct SceneLocalTransform {
	MATH::Vector3f position {};
	MATH::QuaternionF rotation {};
	MATH::Vector3f scale { 1, 1, 1 };
	bool operator==(const SceneLocalTransform&) const = default;
};

SceneLocalTransform ReadLocalTransform(const ECS::Object& object);
bool PlanarPhysics(const ECS::Object& object);
bool CanScale(ECS::Object& object);
void ApplyTransform(ECS::Object& object, const SceneLocalTransform& value);
}
