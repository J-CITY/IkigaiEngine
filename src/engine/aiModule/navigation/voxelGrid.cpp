#include "voxelGrid.h"
#include "astar.h"
#include <cmath>
namespace IKIGAI::AI {
VoxelGrid::VoxelGrid(Bounds bounds, float cellSize, float radius)
	: mBounds(bounds)
	, mCellSize(cellSize)
	, mRadius(radius) {
	if (!finitePoint(bounds.low) || !finitePoint(bounds.high) || !std::isfinite(cellSize) || cellSize <= 0 || !std::isfinite(radius) || radius < 0) {
		throw std::invalid_argument("Invalid voxel grid parameters");
	}
	Point size = bounds.high - bounds.low;
	auto dimension = [&](float extent) {
		float cells = std::ceil(extent / cellSize);
		if (!(extent > 2 * radius && cells >= 1 && cells <= 2097152)) {
			throw std::invalid_argument("Invalid voxel grid extent");
		}
		return int(cells);
	};
	mWidth = dimension(size.x);
	mHeight = dimension(size.y);
	mDepth = dimension(size.z);
	if (int64_t(mWidth) * mHeight * mDepth > 2097152) {
		throw std::invalid_argument("Voxel grid exceeds 2M cells");
	}
}
void VoxelGrid::setObstacles(std::span<const Bounds> obstacles) {
	std::vector<Bounds> next;
	Point pad { mRadius, mRadius, mRadius };
	for (const auto& box : obstacles) {
		next.push_back({ box.low - pad, box.high + pad });
	}
	if (next != mObstacles) {
		mObstacles = std::move(next);
		++mRevision;
	}
}
Route VoxelGrid::findPath(Point from, Point to) const {
	const auto low = mBounds.low;
	const auto high = mBounds.high;
	auto inside = [&](Point v) {
		return finitePoint(v) && v.x >= low.x + mRadius && v.y >= low.y + mRadius && v.z >= low.z + mRadius && v.x <= high.x - mRadius
			&& v.y <= high.y - mRadius && v.z <= high.z - mRadius;
	};
	if (!inside(from) || !inside(to)) {
		return std::nullopt;
	}
	auto clear = [&](Point a, Point b) {
		return std::none_of(mObstacles.begin(), mObstacles.end(), [&](const Bounds& obstacle) { return obstacle.intersects(a, b); });
	};
	if (clear(from, to)) {
		return std::vector<Point> { from, to };
	}
	if (!clear(from, from) || !clear(to, to)) {
		return std::nullopt;
	}
	int plane = mWidth * mHeight;
	auto id = [&](Point point) {
		auto v = (point - low) / mCellSize;
		return std::min(int(v.x), mWidth - 1) + std::min(int(v.y), mHeight - 1) * mWidth + std::min(int(v.z), mDepth - 1) * plane;
	};
	const int start = id(from);
	const int goal = id(to);
	if (start == goal) {
		return std::nullopt;
	}
	auto center = [&](int i) {
		if (i == start) {
			return from;
		}
		if (i == goal) {
			return to;
		}
		auto axis = [&](int n, float lo, float hi) { return std::clamp(lo + (float(n) + .5f) * mCellSize, lo + mRadius, hi - mRadius); };
		return Point { axis(i % mWidth, low.x, high.x), axis(i / mWidth % mHeight, low.y, high.y), axis(i / plane, low.z, high.z) };
	};
	auto expand = [&](int i, auto visit) {
		auto a = center(i);
		auto step = [&](int next) {
			auto b = center(next);
			if (clear(a, b)) {
				visit(next, distance3D(a, b));
			}
		};
		if (i % mWidth > 0) {
			step(i - 1);
		}
		if (i % mWidth + 1 < mWidth) {
			step(i + 1);
		}
		if (i / mWidth % mHeight > 0) {
			step(i - mWidth);
		}
		if (i / mWidth % mHeight + 1 < mHeight) {
			step(i + mWidth);
		}
		if (i / plane > 0) {
			step(i - plane);
		}
		if (i / plane + 1 < mDepth) {
			step(i + plane);
		}
	};
	const auto path = DETAIL::astar(plane * mDepth, start, goal, expand, [&](int i) { return distance3D(center(i), to); });
	if (path.empty()) {
		return std::nullopt;
	}
	std::vector<Point> result { from };
	for (size_t i = 1; i + 1 < path.size(); ++i) {
		if (!clear(result.back(), center(path[i + 1]))) {
			result.push_back(center(path[i]));
		}
	}
	result.push_back(to);
	return result;
}
}
