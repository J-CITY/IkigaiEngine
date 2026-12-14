#pragma once
#include "aiModule/behaviorTree/behaviorTree.h"
#include <span>

namespace IKIGAI::AI {
using Point = MATH::Vector3f;
using Route = std::optional<std::vector<Point>>;
struct Bounds {
	Point low {};
	Point high {};
	bool operator==(const Bounds&) const = default;
	bool intersects(Point start, Point end) const;
};
struct AgentShape {
	float radius = .3f;
	float height = 1.8f;
	float maxSlope = 45.f;
	float projection = .6f;
};
bool finitePoint(Point p);
float distance3D(Point a, Point b);
class NavMesh final : public PathQuery {
public:
	NavMesh(std::span<const Point> vertices, std::span<const int> indices, AgentShape shape = {});
	~NavMesh() override;
	void setObstacles(std::span<const Bounds> obstacles);
	Route findPath(Point from, Point to) const override;
	uint64_t revision() const override;
	size_t polygonCount() const;

private:
	struct Data;
	std::unique_ptr<Data> mData;
};
}
