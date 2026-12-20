#pragma once
#if USE_PHYSICS_3D
#include "physicsModule/physicWorld.h"

namespace IKIGAI::ECS {
class MeleeComponent;

// One entry per weapon, independent of whoever currently holds it.
struct MeleeDurability {
	float remaining = 0.f;
	float respawn = 0.f;
	float cooldown = 0.f;
	MATH::Vector3f spawnPosition {};
	MATH::QuaternionF spawnRotation { 0, 0, 0, 1 };

	static void bind(MeleeComponent& game);
	static void step(MeleeComponent& game, PHYSICS::World& world, float dt);
};
}
#endif
