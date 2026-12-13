#pragma once

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}

namespace IKIGAI::ECS {
struct SpineStateGraphSystem {
	static void update(SCENE_SYSTEM::Scene& scene, float dt);
};
}
