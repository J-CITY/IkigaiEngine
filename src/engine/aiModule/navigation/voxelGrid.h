#pragma once
#include "navMesh.h"

namespace IKIGAI::AI {
class VoxelGrid final : public PathQuery {
public:
	VoxelGrid(Bounds bounds, float cellSize, float radius);
	void setObstacles(std::span<const Bounds> obstacles);
	Route findPath(Point from, Point to) const override;
	uint64_t revision() const override {
		return mRevision;
	}
	bool volumetric() const override {
		return true;
	}

private:
	Bounds mBounds {};
	float mCellSize = 1;
	float mRadius = 0;
	int mWidth = 0;
	int mHeight = 0;
	int mDepth = 0;
	uint64_t mRevision = 1;
	std::vector<Bounds> mObstacles {};
};
}
