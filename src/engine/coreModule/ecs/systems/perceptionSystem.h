#pragma once
#if USE_AI
#include "navigationSystem.h"
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::ECS {
class PerceptionSystem {
public:
	static void update(SCENE_SYSTEM::Scene& scene, const NavigationFrame& frame, float dt);
};
}
#endif
