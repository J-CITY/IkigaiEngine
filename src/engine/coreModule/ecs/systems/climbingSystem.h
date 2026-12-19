#pragma once
#if USE_PHYSICS_3D
namespace IKIGAI::PHYSICS {
class PhysicWorld;
}
namespace IKIGAI::ECS {
class CharacterMotorComponent;
class ClimbingComponent;
class ClimbingSystem {
public:
	static void registerProperties();
	static bool update(const PHYSICS::PhysicWorld&, CharacterMotorComponent&, ClimbingComponent&, float dt);
};
}
#endif
