#include "geometry2d.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace IKIGAI::DRAW2D {
namespace {
	struct Strip {
		float start = 0;
		float length = 0;
		float offset = 0;
		float span = 0;
	};
	std::vector<Strip> strips(float extent, float pixels, float a, float b, Fill fill) {
		if (!std::isfinite(extent) || !std::isfinite(pixels) || !(a >= 0 && b >= 0 && a + b < pixels)) {
			throw std::invalid_argument("Invalid nine-slice margins or image size");
		}
		const float shrink = a + b > extent ? extent / (a + b) : 1.f;
		const float center = pixels - a - b;
		const float width = std::max(0.f, extent - (a + b) * shrink);
		std::vector<Strip> out;
		if (a > 0) {
			out.push_back({ 0, a * shrink, 0, a / pixels });
		}
		if (width > 0) {
			if (fill == Fill::Stretch) {
				out.push_back({ a * shrink, width, a / pixels, center / pixels });
			}
			else {
				if (width / center > 4096.f) {
					throw std::length_error("Too many repeated slices");
				}
				for (int i = 0; i < std::ceil(width / center); ++i) {
					const float part = std::min(center, width - i * center);
					if (part > 0) {
						out.push_back({ a * shrink + i * center, part, a / pixels, part / pixels });
					}
				}
			}
		}
		if (b > 0) {
			out.push_back({ extent - b * shrink, b * shrink, 1.f - b / pixels, b / pixels });
		}
		return out;
	}
}
std::vector<Patch> slice(Vec size, Rect uv, Vec pixels, Rect margins, Fill fill) {
	if (size.x <= 0 || size.y <= 0) {
		return {};
	}
	auto xs = strips(size.x, pixels.x, margins.x, margins.z, fill);
	auto ys = strips(size.y, pixels.y, margins.y, margins.w, fill);
	if (xs.size() * ys.size() > 65536) {
		throw std::length_error("Too many nine-slice patches");
	}
	std::vector<Patch> out;
	out.reserve(xs.size() * ys.size());
	for (auto& y : ys) {
		for (auto& x : xs) {
			out.push_back(
				{ { x.start, y.start, x.length, y.length }, { uv.x + uv.z * x.offset, uv.y + uv.w * y.offset, uv.z * x.span, uv.w * y.span } });
		}
	}
	return out;
}
Vec View::project(Vec world, Vec factor) const {
	Vec point { size.x * .5f + (world.x - center.x * factor.x) * scale, size.y * .5f + (world.y - center.y * factor.y) * scale };
	if (snap) {
		return { std::round(point.x), std::round(point.y) };
	}
	return point;
}
bool View::visible(Vec low, Vec high) const {
	return high.x > 0 && high.y > 0 && low.x < size.x && low.y < size.y;
}
Repeats repeats(float origin, float extent, float viewport, bool enabled) {
	if (!enabled) {
		return {};
	}
	if (!(extent > 0.f && viewport > 0.f) || !std::isfinite(origin / extent) || std::abs(origin / extent) > 1.e8f || viewport / extent > 4096.f) {
		throw std::invalid_argument("Invalid parallax repetition");
	}
	return { static_cast<int>(std::floor(-origin / extent)), static_cast<int>(std::ceil((viewport - origin) / extent)) - 1 };
}
}
