#pragma once
#ifdef USE_EDITOR
#include <memory>

namespace IKIGAI::ECS {
class Object;
class World;
}
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::EDITOR {
class SceneViewCamera {
public:
	SceneViewCamera();
	~SceneViewCamera();
	void update(SCENE_SYSTEM::Scene& scene, bool hovered, bool shortcuts, bool busy, float aspect);
	bool navigating() const;
	void drawControls(SCENE_SYSTEM::Scene& scene);

private:
	void activate(SCENE_SYSTEM::Scene& scene);
	void focus(float aspect);
	std::unique_ptr<ECS::World> mWorld {};
	std::shared_ptr<ECS::Object> mCamera {};
	std::weak_ptr<void> mScene {};
	bool mFlying = false;
	float mSpeed = 6.f;
};
}
#endif
