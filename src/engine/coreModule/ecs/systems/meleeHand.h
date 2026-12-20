#pragma once
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/meleeComponent.h"
namespace IKIGAI::ECS {
struct MeleePose {
	MATH::Vector3f palm {};
	MATH::Vector3f angles {};
	float softness = 0.f;
	float reach = 0.f;
};
// The pose is a target for the physics spring. Collision resolution owns the actual weapon.
MeleePose meleePose(
	MeleeComponent&, MeleeComponent::Hand&, const MeleeComponent::Input&, float yaw, float mass, float dt, bool left, bool blocking, bool braced);
}
#endif
