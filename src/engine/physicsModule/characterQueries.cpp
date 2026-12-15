#include "characterMotor.h"
#include "collisionModule/compoundCollider.h"
#include "collisionModule/convexCollision.h"
#include <limits>

namespace IKIGAI::PHYSICS::CHARACTER {
Separation leafSeparation(const Capsule& c, const COLLISION::ShapeView3D& g) {
	const Vec3 a = g.local(c.feet + Vec3 { 0, c.radius, 0 });
	const Vec3 b = g.local(c.feet + Vec3 { 0, c.height - c.radius, 0 });
	const Vec3 d = b - a;
	if (g.shape.kind == Shape::Kind::Convex) {
		const auto result = COLLISION::convexSegmentSeparation(*g.shape.polyhedron, a, b, c.radius);
		return { result.gap, g.axes[0] * result.normal.x + g.axes[1] * result.normal.y + g.axes[2] * result.normal.z, g.world(result.point) };
	}
	Vec3 p {}, q {};
	if (g.shape.kind == Shape::Kind::Sphere) {
		const float dd = d.dot(d);
		p = a + d * (dd > 1e-12f ? std::clamp(-a.dot(d) / dd, 0.f, 1.f) : 0.f);
		const Vec3 n = unit(p);
		return { length(p) - g.shape.radius - c.radius, g.axes[0] * n.x + g.axes[1] * n.y + g.axes[2] * n.z, g.world(n * g.shape.radius) };
	}
	// Squared segment/AABB distance is piecewise quadratic. Its breakpoints
	// are the six slab crossings; minimise on each interval without sampling.
	const Vec3 h = g.shape.halfSize;
	float cuts[8] = { 0, 1 };
	int count = 2;
	for (int axis = 0; axis < 3; ++axis) {
		if (std::abs(d[axis]) > 1e-9f) {
			for (float side : { -1.f, 1.f }) {
				const float t = (side * h[axis] - a[axis]) / d[axis];
				if (t > 0 && t < 1) {
					cuts[count++] = t;
				}
			}
		}
	}
	std::sort(cuts, cuts + count);
	float best = std::numeric_limits<float>::max();
	auto consider = [&](float t) {
		const auto x = a + d * t, y = clamp(x, h), diff = x - y;
		const float sq = diff.dot(diff);
		if (sq < best) {
			best = sq;
			p = x;
			q = y;
		}
	};
	for (int i = 0; i < count - 1; ++i) {
		const float lo = cuts[i], hi = cuts[i + 1], mid = (lo + hi) * .5f;
		float numerator = 0, denominator = 0;
		for (int axis = 0; axis < 3; ++axis) {
			const float x = a[axis] + d[axis] * mid;
			if (x < -h[axis] || x > h[axis]) {
				const float target = x < 0 ? -h[axis] : h[axis];
				numerator += d[axis] * (a[axis] - target);
				denominator += d[axis] * d[axis];
			}
		}
		consider(lo);
		consider(hi);
		if (denominator > 1e-12f) {
			consider(std::clamp(-numerator / denominator, lo, hi));
		}
	}
	if (best > 1e-12f) {
		// A valid small separation can be below Vector3's generic division epsilon.
		const auto n = (p - q) * (1.0f / std::sqrt(best));
		return { std::sqrt(best) - c.radius, g.axes[0] * n.x + g.axes[1] * n.y + g.axes[2] * n.z, g.world(q) };
	}
	float depth = std::numeric_limits<float>::max();
	Vec3 n {};
	for (int axis = 0; axis < 3; ++axis) {
		for (float side : { -1.f, 1.f }) {
			const float extent = side > 0 ? std::min(a[axis], b[axis]) : -std::max(a[axis], b[axis]);
			const float travel = h[axis] + c.radius - extent;
			if (travel < depth) {
				depth = travel;
				n = { 0, 0, 0 };
				n[axis] = side;
			}
		}
	}
	return { -depth, g.axes[0] * n.x + g.axes[1] * n.y + g.axes[2] * n.z, g.world(q) };
}

namespace {
	void sweepLeaf(const COLLISION::ShapeView3D& leaf, Id body, Capsule capsule, Vec3 displacement, float travel, float skin, Vec3 normalAxis,
		float minAlignment, Hit& closest) {
		// A long picking ray can overlap a whole block's swept AABB. Clip it
		// against each convex leaf before running closest-feature queries.
		if (leaf.shape.kind == Shape::Kind::Convex && capsule.radius == 0 && capsule.height == 0) {
			const auto bounds = COLLISION::bounds(leaf);
			const float padding = std::max(0.f, skin) + 1e-4f;
			float enter = 0;
			float exit = closest.fraction;
			for (unsigned axis = 0; axis < 3; ++axis) {
				const float low = bounds.min[axis] - padding - capsule.feet[axis];
				const float high = bounds.max[axis] + padding - capsule.feet[axis];
				if (displacement[axis] == 0.f) {
					if (low > 0 || high < 0) {
						return;
					}
					continue;
				}
				const float first = low / displacement[axis];
				const float last = high / displacement[axis];
				enter = std::max(enter, std::min(first, last));
				exit = std::min(exit, std::max(first, last));
				if (enter > exit) {
					return;
				}
			}
		}
		// Conservative advancement uses a separating normal from this convex leaf.
		float fraction = 0;
		for (int iteration = 0; iteration < 48 && fraction <= closest.fraction; ++iteration) {
			Capsule moved = capsule;
			moved.feet += displacement * fraction;
			const auto contact = leafSeparation(moved, leaf);
			const float closing = -displacement.dot(contact.normal);
			if (contact.gap <= skin + 1e-5f) {
				const bool nearer = fraction < closest.fraction || closest.body != body;
				if (nearer && contact.normal.dot(normalAxis) >= minAlignment && (contact.gap < -skin || closing > 1e-7f)) {
					closest = { body, fraction, travel * fraction, contact.point, contact.normal };
				}
				break;
			}
			if (closing <= 1e-8f) {
				break;
			}
			fraction += (contact.gap - skin) / closing;
		}
	}
}

bool crosses(const Body& body, Capsule start, Vec3 displacement) {
	const auto view = geometry(body);
	Hit hit;
	for (size_t i = 0; i < COLLISION::compoundLeafCount(view); ++i) {
		sweepLeaf(COLLISION::compoundLeafView(view, i), body.id, start, displacement, length(displacement), 0, { 0, 1, 0 }, -2, hit);
		if (hit) {
			return true;
		}
	}
	return false;
}
Separation separation(const Capsule& capsule, const Body& body) {
	const auto shape = geometry(body);
	auto nearest = leafSeparation(capsule, COLLISION::compoundLeafView(shape, 0));
	const auto leafCount = COLLISION::compoundLeafCount(shape);
	for (std::size_t child = 1; child < leafCount; ++child) {
		const auto candidate = leafSeparation(capsule, COLLISION::compoundLeafView(shape, child));
		if (candidate.gap < nearest.gap) {
			nearest = candidate;
		}
	}
	return nearest;
}

static Hit sweepAlongAxis(const World& world, Capsule capsule, Vec3 displacement, Filter filter, float skin, Vec3 normalAxis, float minAlignment) {
	Hit closest;
	const float travel = length(displacement);
	// Enclose both end spheres and their paths, including the contact tolerance.
	MATH::GEOMETRY::Aabb<3> sweptBounds;
	const float padding = capsule.radius + std::max(0.f, skin) + 1e-4f;
	for (int axis = 0; axis < 3; ++axis) {
		const float first = capsule.feet[axis] + (axis == 1 ? capsule.radius : 0.f);
		const float last = capsule.feet[axis] + (axis == 1 ? capsule.height - capsule.radius : 0.f);
		sweptBounds.min[axis] = std::min(first, last) + std::min(0.f, displacement[axis]) - padding;
		sweptBounds.max[axis] = std::max(first, last) + std::max(0.f, displacement[axis]) + padding;
	}
	for (const auto& [id, body] : world.bodies()) {
		if (!filter.accepts(body)) {
			continue;
		}
		const auto shape = geometry(body);
		if (shape.shape.kind == Shape::Kind::Compound && !sweptBounds.overlaps(COLLISION::bounds(shape))) {
			continue;
		}
		const auto leafCount = COLLISION::compoundLeafCount(shape);
		// A leaf behind or beside the motion can be closest initially. Advance
		// against each leaf independently to find the first impact along the path.
		for (std::size_t child = 0; child < leafCount; ++child) {
			sweepLeaf(COLLISION::compoundLeafView(shape, child), id, capsule, displacement, travel, skin, normalAxis, minAlignment, closest);
		}
	}
	return closest;
}

Hit sweep(const World& world, Capsule capsule, Vec3 displacement, Filter filter, float skin, float minNormalY) {
	return sweepAlongAxis(world, capsule, displacement, filter, skin, { 0, 1, 0 }, minNormalY);
}
bool overlaps(const World& world, Capsule c, Filter filter, float tolerance) {
	for (const auto& [id, b] : world.bodies()) {
		if (filter.accepts(b) && separation(c, b).gap < -tolerance) {
			return true;
		}
	}
	return false;
}
}

namespace IKIGAI::PHYSICS::QUERY {
Hit sphereSweep(const World& world, Vec3 centre, float radius, Vec3 delta, Filter filter, float minSupportDot) {
	// A capsule of height 2r has coincident segment endpoints: an exact sphere.
	return CHARACTER::sweepAlongAxis(
		world, { centre - Vec3 { 0, radius, 0 }, radius, 2.f * radius }, delta, filter, 0, CHARACTER::unit(-delta), minSupportDot);
}
Hit raycast(const World& world, Vec3 origin, Vec3 delta, Filter filter) {
	return CHARACTER::sweep(world, { origin, 0, 0 }, delta, filter, 0);
}
}
