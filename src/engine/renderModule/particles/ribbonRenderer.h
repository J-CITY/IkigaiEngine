#pragma once
#include "mathModule/math.h"

namespace IKIGAI::PARTICLES {
template <int D> class Runtime;
}
namespace IKIGAI::RESOURCES {
struct ParticleAsset;
}
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::RENDER {
class Renderer;
class RibbonRenderer {
public:
	static void drawPreview(const PARTICLES::Runtime<3>& runtime, const RESOURCES::ParticleAsset& asset, Renderer& renderer,
		const MATH::Matrix4f& transform, const MATH::Matrix4f& view, const MATH::Matrix4f& projection);
	static void drawWorld(SCENE_SYSTEM::Scene& scene, Renderer& renderer, const MATH::Matrix4f& view, const MATH::Matrix4f& projection);
};
}
