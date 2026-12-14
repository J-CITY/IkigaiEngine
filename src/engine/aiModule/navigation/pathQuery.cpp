#include "pathQuery.h"
#include "utilsModule/serviceManager.h"
#include <algorithm>
#include <cmath>

namespace IKIGAI::AI {
namespace {
	struct GridCell {
		int x = 0;
		int z = 0;
		bool operator==(const GridCell&) const = default;
	};
	struct GridCellHash {
		size_t operator()(const GridCell& cell) const {
			return std::hash<int>()(cell.x) ^ (std::hash<int>()(cell.z) << 1);
		}
	};
	MATH::Vector3f snapToCell(MATH::Vector3f point, float cellSize) {
		return { std::round(point.x / cellSize) * cellSize, point.y, std::round(point.z / cellSize) * cellSize };
	}
}
std::optional<std::vector<MATH::Vector3f>> StraightLinePathQuery::findPath(MATH::Vector3f from, MATH::Vector3f to) const {
	if (!std::isfinite(from.x) || !std::isfinite(from.y) || !std::isfinite(from.z) || !std::isfinite(to.x) || !std::isfinite(to.y)
		|| !std::isfinite(to.z)) {
		return std::nullopt;
	}
	return std::vector<MATH::Vector3f> { from, to };
}
GridPathQuery::GridPathQuery(float cellSize, int searchRadius)
	: mCellSize(cellSize)
	, mSearchRadius(searchRadius) {
	if (!std::isfinite(cellSize) || cellSize <= 0 || searchRadius <= 0) {
		throw std::runtime_error("GridPathQuery requires positive cellSize and searchRadius");
	}
}
std::optional<std::vector<MATH::Vector3f>> GridPathQuery::findPath(MATH::Vector3f from, MATH::Vector3f to) const {
	if (!std::isfinite(from.x) || !std::isfinite(from.z) || !std::isfinite(from.y) || !std::isfinite(to.y) || !std::isfinite(to.x)
		|| !std::isfinite(to.z)) {
		return std::nullopt;
	}
	const auto start = snapToCell(from, mCellSize);
	const auto goal = snapToCell(to, mCellSize);
	if (!std::isfinite(start.x) || !std::isfinite(start.z) || !std::isfinite(goal.x) || !std::isfinite(goal.z)
		|| std::max({ std::abs(start.x), std::abs(start.z), std::abs(goal.x), std::abs(goal.z) }) / mCellSize > 1e8f) {
		return std::nullopt;
	}
	const GridCell origin { int(std::round(start.x / mCellSize)), int(std::round(start.z / mCellSize)) };
	const GridCell target { int(std::round(goal.x / mCellSize)), int(std::round(goal.z / mCellSize)) };
	if (origin == target) {
		return std::vector<MATH::Vector3f> { from, to };
	}
	// The compatibility query has no blockers. Use Manhattan A* and retain
	// its direct fallback only for goals beyond the legacy search radius.
	auto estimate = [&](GridCell c) { return std::abs(c.x - target.x) + std::abs(c.z - target.z); };
	if (std::abs(target.x - origin.x) > mSearchRadius || std::abs(target.z - origin.z) > mSearchRadius) {
		return StraightLinePathQuery {}.findPath(from, to);
	}
	struct Candidate {
		int score = 0;
		int cost = 0;
		GridCell cell {};
		bool operator<(const Candidate& other) const {
			return score != other.score ? score > other.score : cost < other.cost;
		}
	};
	std::priority_queue<Candidate> open {};
	std::unordered_map<GridCell, GridCell, GridCellHash> parents {};
	std::unordered_map<GridCell, int, GridCellHash> costs {};
	open.push({ estimate(origin), 0, origin });
	costs[origin] = 0;
	const auto inBounds
		= [&](const GridCell& cell) { return std::abs(cell.x - origin.x) <= mSearchRadius && std::abs(cell.z - origin.z) <= mSearchRadius; };
	while (!open.empty()) {
		const auto candidate = open.top();
		const auto current = candidate.cell;
		open.pop();
		if (costs.at(current) < candidate.cost) {
			continue;
		}
		if (current == target) {
			break;
		}
		for (const GridCell delta : { GridCell { 1, 0 }, GridCell { -1, 0 }, GridCell { 0, 1 }, GridCell { 0, -1 } }) {
			const GridCell next { current.x + delta.x, current.z + delta.z };
			if (!inBounds(next) || (costs.contains(next) && costs.at(next) <= candidate.cost + 1)) {
				continue;
			}
			costs[next] = candidate.cost + 1;
			parents[next] = current;
			open.push({ candidate.cost + 1 + estimate(next), candidate.cost + 1, next });
		}
	}
	if (!costs.contains(target)) {
		return StraightLinePathQuery {}.findPath(from, to);
	}
	std::vector<GridCell> cells {};
	for (auto cell = target; cell != origin; cell = parents.at(cell)) {
		cells.push_back(cell);
	}
	cells.push_back(origin);
	std::reverse(cells.begin(), cells.end());
	std::vector<MATH::Vector3f> path {};
	path.reserve(cells.size() + 1);
	path.push_back(from);
	for (size_t index = 1; index + 1 < cells.size(); ++index) {
		path.push_back({ cells[index].x * mCellSize, from.y, cells[index].z * mCellSize });
	}
	path.push_back(to);
	return path;
}
void registerDefaultPathQuery() {
	static StraightLinePathQuery query {};
	if (!UTILS::ServiceManager::Check<PathQuery>()) {
		UTILS::ServiceManager::Set<PathQuery>(&query);
	}
}
}
