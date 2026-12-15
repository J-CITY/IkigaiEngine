#include "worldPosition.h"
#include "sceneStreamingConfig.h"
#include <cmath>
#include <limits>
#include <stdexcept>

namespace IKIGAI::SCENE_SYSTEM {
namespace {
	void splitAxis(float position, int origin, float size, int& index, float& offset) {
		const double delta = std::floor(double(position) / size);
		const double coordinate = origin + delta;
		if (!std::isfinite(coordinate) || coordinate < std::numeric_limits<int>::min() || coordinate > std::numeric_limits<int>::max()) {
			throw std::out_of_range("World coordinate outside the streaming grid");
		}
		index = static_cast<int>(coordinate);
		offset = static_cast<float>(position - delta * size);
		if (offset >= size) {
			offset = std::nextafter(size, 0.f);
		}
	}
}

WorldPosition WorldPosition::fromScene(const MATH::Vector3f& position, const StreamingGrid& grid) {
	if (!(grid.CellSize > 0.f) || !std::isfinite(grid.CellSize) || !std::isfinite(position.y)) {
		throw std::invalid_argument("Invalid world position or cell size");
	}
	WorldPosition result;
	splitAxis(position.x, grid.OriginX, grid.CellSize, result.cellX, result.offset.x);
	splitAxis(position.z, grid.OriginZ, grid.CellSize, result.cellZ, result.offset.z);
	result.offset.y = position.y;
	return result;
}

MATH::Vector3f WorldPosition::inScene(const StreamingGrid& grid) const {
	return relativeTo({ grid.OriginX, grid.OriginZ, {} }, grid.CellSize);
}

MATH::Vector3f WorldPosition::relativeTo(const WorldPosition& reference, float cellSize) const {
	const auto x = (double(cellX) - reference.cellX) * cellSize + (double(offset.x) - reference.offset.x);
	const auto z = (double(cellZ) - reference.cellZ) * cellSize + (double(offset.z) - reference.offset.z);
	const auto y = double(offset.y) - reference.offset.y;
	constexpr double limit = std::numeric_limits<float>::max();
	if (!(cellSize > 0.f) || !std::isfinite(cellSize) || !(std::abs(x) <= limit && std::abs(y) <= limit && std::abs(z) <= limit)) {
		throw std::out_of_range("Invalid world position displacement");
	}
	return { static_cast<float>(x), static_cast<float>(y), static_cast<float>(z) };
}
}
