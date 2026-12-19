#pragma once
#if USE_AI && USE_PHYSICS_3D
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::ECS {
class ArenaCombatSystem {
public:
	static void prepare(SCENE_SYSTEM::Scene&, float);
	static void resolve(SCENE_SYSTEM::Scene&);
};
}
#endif
