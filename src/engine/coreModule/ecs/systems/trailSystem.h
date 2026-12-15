#pragma once

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::ECS {
class TrailSystem {
public:
	static void update(SCENE_SYSTEM::Scene& scene, double dt);
};
}
