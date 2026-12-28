#pragma once
#if USE_IMGUI
#include <memory>
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::ECS {
class Object;
}
namespace IKIGAI::UI {
void drawSpineBones(SCENE_SYSTEM::Scene& scene, ECS::Object& actor, bool names, bool bounds);
#if USE_CHEATS
class SpineInspector {
public:
	[[nodiscard]] static bool available(SCENE_SYSTEM::Scene& scene);
	void draw(SCENE_SYSTEM::Scene& scene);
	bool open = false;

private:
	bool mBones = true;
	bool mNames = false;
	bool mBounds = false;
	bool mAtlas = true;
	bool mSlots = false;
	int mPage = 0;
	std::weak_ptr<ECS::Object> mActor;
};
#endif
}
#endif
