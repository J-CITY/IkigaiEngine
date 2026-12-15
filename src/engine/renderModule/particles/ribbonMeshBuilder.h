#pragma once
#include "mathModule/math.h"
#include "particleModule/ribbonSettings.h"
#include <span>
#include <vector>

namespace IKIGAI::RENDER {
struct RibbonPoint {
	MATH::Vector3f position = {};
	MATH::Vector4f color = { 1, 1, 1, 1 };
	float width = 1.f;
};
struct RibbonVertex {
	MATH::Vector3f position = {};
	MATH::Vector4f color = {};
	MATH::Vector2f uv = {};
};
struct RibbonGeometry {
	std::vector<RibbonVertex> vertices = {};
	std::vector<uint32_t> indices = {};
};
RibbonGeometry buildRibbonMesh(std::span<const RibbonPoint> points, const PARTICLES::RibbonSettings& settings, MATH::Vector3f cameraForward);
}
