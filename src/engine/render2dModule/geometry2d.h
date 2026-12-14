#pragma once
#include "mathModule/math.h"
#include <vector>
namespace IKIGAI::DRAW2D {
using Vec = MATH::Vector2f;
using Rect = MATH::Vector4f;
enum class Fill { Stretch, Tile };
enum class Blend { Alpha, Additive, Multiply };
struct Patch {
	Rect box {};
	Rect uv {};
};
// Rectangles are x,y,width,height. UV height may be negative for bottom-up textures.
std::vector<Patch> slice(Vec size, Rect uv, Vec pixels, Rect margins, Fill fill);
struct View {
	Vec size {};
	Vec center {};
	float scale = 1.f;
	bool snap = false;
	Vec project(Vec world, Vec factor = { 1.f, 1.f }) const;
	bool visible(Vec low, Vec high) const;
};
struct Repeats {
	int first = 0;
	int last = 0;
};
Repeats repeats(float origin, float extent, float viewport, bool enabled);
}
