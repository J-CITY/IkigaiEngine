#pragma once
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::ECS {
class HairComponent;
class HairSystem {
public:
	static void update(SCENE_SYSTEM::Scene& scene, float dt);

private:
	static void bind(HairComponent& hair);
};
}
