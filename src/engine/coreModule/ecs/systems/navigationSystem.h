#pragma once
#if USE_AI
#include "aiModule/navigation/navMesh.h"
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::ECS {
struct NavigationFrame {
	std::shared_ptr<const AI::PathQuery> query {};
	std::vector<AI::Bounds> blockers {};
	std::vector<AI::Bounds> occluders {};
};
class NavigationSystem {
public:
	static NavigationFrame update(SCENE_SYSTEM::Scene& scene);
};
}
#endif
