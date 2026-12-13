#pragma once
#if defined(USE_EDITOR) && USE_PHYSICS_3D
#include "mathModule/math.h"
#include <memory>
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::EDITOR {
class DestructionCity {
public:
	DestructionCity();
	~DestructionCity();
	void releaseExpired();
	void draw(SCENE_SYSTEM::Scene& scene, MATH::Vector2f origin, MATH::Vector2f extent, bool allowInput);

private:
	struct State;
	std::unique_ptr<State> mState;
};
}
#endif
