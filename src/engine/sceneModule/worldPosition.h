#pragma once
#include "mathModule/math.h"

namespace IKIGAI::SCENE_SYSTEM {
struct StreamingGrid;

// Integer XZ address and displacement in metres. Y is local throughout the grid.
struct WorldPosition {
	int cellX = 0;
	int cellZ = 0;
	MATH::Vector3f offset = {};

	[[nodiscard]] static WorldPosition fromScene(const MATH::Vector3f& position, const StreamingGrid& grid);
	[[nodiscard]] MATH::Vector3f inScene(const StreamingGrid& grid) const;
	[[nodiscard]] MATH::Vector3f relativeTo(const WorldPosition& reference, float cellSize) const;
};
}
