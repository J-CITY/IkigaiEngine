#pragma once
#if USE_AI && USE_PHYSICS_3D
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::ECS {
class ArenaCombatComponent;
class CharacterMotorComponent;
class ArenaInteractionSystem {
public:
	static bool drive(SCENE_SYSTEM::Scene&, CharacterMotorComponent&, float);
	static void reset(SCENE_SYSTEM::Scene&, CharacterMotorComponent&);
	static void react(CharacterMotorComponent&, int, float);
	static void tactics(SCENE_SYSTEM::Scene&, ArenaCombatComponent&, CharacterMotorComponent&, float);
};
}
#endif
