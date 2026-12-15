#pragma once
#include "mathModule/math.h"

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::RENDER {
class Renderer;
class RibbonRenderer {
public:
	static void drawWorld(SCENE_SYSTEM::Scene& scene, Renderer& renderer, const MATH::Matrix4f& view, const MATH::Matrix4f& projection);
};
}
