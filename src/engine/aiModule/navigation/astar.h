#pragma once
#include <algorithm>
#include <limits>
#include <queue>
#include <vector>

namespace IKIGAI::AI::DETAIL {
// Both surface polygons and voxels have dense IDs. A stale queue entry
// is cheaper than searching the heap for a decrease-key operation.
template <class Expand, class Estimate> std::vector<int> astar(size_t count, int start, int goal, Expand expand, Estimate estimate) {
	struct Entry {
		float score = 0;
		float cost = 0;
		int id = 0;
		bool operator<(const Entry& other) const {
			if (score != other.score) {
				return score > other.score;
			}
			return cost != other.cost ? cost < other.cost : id > other.id;
		}
	};
	std::priority_queue<Entry> queue;
	std::vector<float> costs(count, std::numeric_limits<float>::infinity());
	std::vector<int> parent(count, -1);
	costs[start] = 0;
	queue.push({ estimate(start), 0, start });
	while (!queue.empty()) {
		const auto current = queue.top();
		queue.pop();
		if (current.cost > costs[current.id]) {
			continue;
		}
		if (current.id == goal) {
			std::vector<int> result;
			for (int i = goal; i != -1; i = parent[i]) {
				result.push_back(i);
			}
			std::reverse(result.begin(), result.end());
			return result;
		}
		expand(current.id, [&](int next, float step) {
			float candidate = current.cost + step;
			if (candidate < costs[next]) {
				costs[next] = candidate;
				parent[next] = current.id;
				queue.push({ candidate + estimate(next), candidate, next });
			}
		});
	}
	return {};
}
}
