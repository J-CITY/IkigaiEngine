#pragma once
#if USE_PHYSICS_3D
namespace IKIGAI::ECS {
class MeleeComponent;
class MeleeSystem {
public:
	static void step(MeleeComponent&, float dt);
};
}
#endif
