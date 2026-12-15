#pragma once
#include "collisionPipeline.h"
#include "trigger.h"
#include <limits>

namespace IKIGAI::PHYSICS_COMMON {
template <class Vector> struct AxisGap {
	float distance = -std::numeric_limits<float>::infinity();
	Vector normal {};
	void consider(float gap, Vector axis) {
		if (gap > distance) {
			distance = gap;
			normal = axis;
		}
	}
};

// Advance along a separating axis. The angular term bounds the speed of
// any support point around the centre of mass, including compound offsets.
template <class Vector, class Separation> float firstImpact(float limit, Vector relative, float angular, bool sensor, Separation separation) {
	constexpr float miss = std::numeric_limits<float>::infinity();
	float time = 0;
	for (int iteration = 0; iteration < 96; ++iteration) {
		const auto gap = separation(time);
		const float closing = PHYSICS_COMMON::dot(relative, gap.normal) + angular;
		if (gap.distance <= 0) {
			return time;
		}
		if (closing <= 0) {
			return miss;
		}
		// Advance slightly into contact at float precision so that the ordinary
		// narrow phase can generate the contact manifold at the chosen instant.
		const float delta = std::max(gap.distance, 2e-6f) / closing;
		time = std::nextafter(time + delta, miss);
		if (time > limit) {
			return miss;
		}
	}
	// A solid can retry from the last safe instant. A sensor needs a
	// confirmed intersection, otherwise near-tangent rotations cause false events.
	return sensor ? miss : time;
}

template <std::size_t N, class Bodies, class Motion, class Sweep, class Enabled, class Solve>
void advanceToImpacts(
	Bodies& bodies, float duration, float cellSize, TriggerState& triggers, Motion motion, Sweep sweep, Enabled enabled, Solve solve) {
	using Index = UTILS::SPATIAL::GridIndex<N>;
	Index index;
	std::vector<Id> candidates;
	std::vector<std::pair<Id, Id>> pairs;
	std::vector<std::pair<float, std::pair<Id, Id>>> crossings;
	float remaining = duration;
	// Re-query after each impulse: both the next target and velocity can change.
	for (int pass = 0; pass < 32 && remaining > 0; ++pass) {
		// A threshold below which no body requests CCD should avoid building the grid.
		if (std::ranges::none_of(bodies, [&](auto& entry) { return entry.second.continuous && motion(entry.second).active(duration); })) {
			for (auto& [id, body] : bodies) {
				motion(body).advance(remaining);
			}
			return;
		}
		index.reset(cellSize);
		pairs.clear();
		crossings.clear();
		for (auto& [id, body] : bodies) {
			index.upsert(id, motion(body).bounds(remaining));
		}
		for (auto& [id, body] : bodies) {
			if (!body.continuous || !motion(body).active(duration)) {
				continue;
			}
			candidates.clear();
			index.query(motion(body).bounds(remaining), candidates);
			for (auto other : candidates) {
				pairs.emplace_back(id, other);
			}
		}
		canonicalPairs(pairs);
		float first = remaining;
		bool impact = false;
		for (auto [aid, bid] : pairs) {
			auto& a = bodies.at(aid);
			auto& b = bodies.at(bid);
			if (!(a.layer & b.mask) || !(b.layer & a.mask) || !enabled(a, b)) {
				continue;
			}
			const bool sensor = a.isTrigger || b.isTrigger;
			const float time = sweep(a, b, first, pass != 0 && !sensor);
			if (time > first) {
				continue;
			}
			if (sensor) {
				crossings.push_back({ time, { aid, bid } });
			}
			else {
				first = time;
				impact = true;
			}
		}
		for (auto& [time, pair] : crossings) {
			if (time <= first) {
				triggers.touched.insert(pair);
			}
		}
		if (first > 0) {
			for (auto& [id, b] : bodies) {
				motion(b).advance(first);
			}
		}
		if (!impact || first >= remaining) {
			return;
		}
		remaining -= first;
		solve();
	}
	// Cap pathological bounce loops without freezing unrelated discrete bodies.
	if (remaining > 0) {
		for (auto& [id, b] : bodies) {
			if (!b.continuous) {
				motion(b).advance(remaining);
			}
		}
	}
}
}
