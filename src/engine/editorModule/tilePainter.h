#pragma once
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::EDITOR {
class TilePainter {
public:
	bool open = false;
	void draw(SCENE_SYSTEM::Scene& scene);

private:
	int mObject = -1;
	int mBrush = 1;
	int mScale = 14;
	bool mFill = false;
};
}
