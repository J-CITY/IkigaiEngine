#include "steering.h"
#include <algorithm>
#include <cmath>
namespace IKIGAI::AI {
namespace {
	Point limit(Point v, float maxLength) {
		float length = Point::Length(v);
		return length > maxLength && length > 1e-6f ? v * (maxLength / length) : v;
	}
}
Point steer(const SteeringInput& input, std::span<const Point> neighbors, float dt) {
	auto offset = input.target - input.position;
	const float distance = Point::Length(offset);
	if (input.mode == SteeringMode::Pursuit || input.mode == SteeringMode::Evade) {
		const float lookAhead = std::min(1.5f, distance / std::max(input.speed, 1e-5f));
		offset += input.targetVelocity * lookAhead;
	}
	if (input.mode == SteeringMode::Flee || input.mode == SteeringMode::Evade) {
		offset = -offset;
	}
	float speed = input.speed;
	if (input.mode == SteeringMode::Arrive || input.mode == SteeringMode::FollowPath) {
		speed *= std::min(1.f, distance / std::max(input.slowRadius, 1e-5f));
		speed = std::min(speed, std::sqrt(std::max(0.f, 2 * input.acceleration * distance)));
	}
	Point desired = offset * (speed / std::max(Point::Length(offset), 1e-6f));
	if (input.separation > 0) {
		for (auto p : neighbors) {
			auto away = input.position - p;
			float gap = Point::Length(away);
			if (gap > 1e-5f && gap < input.separation) {
				desired += away * (input.speed * (1 - gap / input.separation) / gap);
			}
		}
	}
	return limit(input.velocity + limit(limit(desired, input.speed) - input.velocity, input.acceleration * std::max(dt, 0.f)), input.speed);
}
void PathFollower::reset() {
	*this = PathFollower {};
}
std::optional<Point> PathFollower::next(const PathQuery& query, Point position, Point goal, float tolerance) {
	const bool retry = mQuery && mPath.empty() && goal != mGoal;
	const bool displaced = !mPath.empty() && finished() && distance3D(position, mPath.back()) > tolerance;
	if (mQuery != &query || mVersion != query.revision() || displaced || retry || distance3D(goal, mGoal) > std::min(.25f, tolerance * .5f)) {
		auto route = query.findPath(position, goal);
		mPath = route ? std::move(*route) : std::vector<Point> {};
		mIndex = 1;
		mQuery = &query;
		mVersion = query.revision();
		mGoal = goal;
	}
	if (mPath.size() < 2) {
		return std::nullopt;
	}
	while (!finished()) {
		const auto point = mPath[mIndex];
		if (distance3D(point, position) > (finalSegment() ? tolerance : std::min(tolerance, .04f))) {
			return point;
		}
		++mIndex;
	}
	return position;
}
}
