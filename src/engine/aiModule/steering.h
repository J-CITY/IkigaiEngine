#pragma once
#include "navigation/navMesh.h"
namespace IKIGAI::AI {
enum class SteeringMode { Seek, Arrive, Flee, Pursuit, Evade, FollowPath };
struct SteeringInput {
	SteeringMode mode = SteeringMode::Arrive;
	Point position {};
	Point velocity {};
	Point target {};
	Point targetVelocity {};
	float speed = 3;
	float acceleration = 12;
	float slowRadius = 2;
	float separation = 0;
};
Point steer(const SteeringInput& input, std::span<const Point> neighbors, float dt);
class PathFollower {
public:
	void reset();
	std::optional<Point> next(const PathQuery& query, Point position, Point goal, float tolerance);
	bool finished() const {
		return mIndex >= mPath.size();
	}
	bool finalSegment() const {
		return mIndex + 1 == mPath.size();
	}

private:
	const PathQuery* mQuery = nullptr;
	uint64_t mVersion = 0;
	Point mGoal {};
	std::vector<Point> mPath {};
	size_t mIndex = 0;
};
}
