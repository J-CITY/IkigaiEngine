#pragma once
#include "mathModule/math.h"
namespace IKIGAI::ECS {
class HairComponent;
}
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::RENDER {
class PrimitiveRender;
class Frustum;
struct RenderChunk;
class HairRenderer {
public:
	static PrimitiveRender* prepare(SCENE_SYSTEM::Scene& scene);
	static void append(ECS::HairComponent& hair, RenderChunk& output, MATH::Vector3f camera, const Frustum* frustum);
};
}
