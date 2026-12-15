#pragma once
#include "mathModule/math.h"
#include <array>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace IKIGAI::GUI {
using MaskTriangle = std::array<MATH::Vector2f, 3>;
// Empty for convex polygons, which stay on the single half-space clipping path.
std::vector<MaskTriangle> triangulateClipPolygon(std::span<const MATH::Vector2f> points);
struct AlphaRun {
	int begin = 0;
	int end = 0;
	float opacity = 0.f;
};
struct AlphaImage {
	int width = 0;
	std::vector<std::vector<AlphaRun>> rows {};
	float opacity(MATH::Vector2f uv) const;
};
std::shared_ptr<const AlphaImage> loadAlphaImage(const std::string& path);
}
