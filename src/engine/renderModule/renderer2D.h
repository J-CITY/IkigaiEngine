#pragma once
#include "mathModule/math.h"
#include <memory>
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::VECTOR {
class VectorRenderer;
}
namespace IKIGAI::RENDER {
class Renderer;
class MaterialInterface;
void drawWorld2D(SCENE_SYSTEM::Scene& scene, Renderer& renderer, VECTOR::VectorRenderer& batch, MATH::Vector2f viewport,
	const MATH::Matrix4f& projection, MaterialInterface& plain, std::shared_ptr<MaterialInterface>& lit);
}
