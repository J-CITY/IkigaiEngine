#pragma once
#ifdef USE_EDITOR
#include <memory>
#include <string>
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::ECS {
class Object;
}
namespace IKIGAI::EDITOR {
void drawSpineBones(SCENE_SYSTEM::Scene& scene, ECS::Object& actor, bool names, bool bounds);
class SpineInspector {
public:
	void menu();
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
}
#endif
