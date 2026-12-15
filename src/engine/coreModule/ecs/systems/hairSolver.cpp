#include "hairSolver.h"
#include "physicsCommon/constraints.h"
#include <algorithm>
#include <cmath>

namespace IKIGAI::HAIR {
namespace {
	// The three Cartesian constraints have the same diagonal effective mass.
	Vec correction(Vec error, float weight, float compliance, float dt, Vec& lambda) {
		const float alpha = compliance / (dt * dt);
		const Vec delta = (error + lambda * alpha) * (-1.f / (weight + alpha));
		lambda += delta;
		return delta;
	}
	void collide(Vec& point, const Capsule& capsule, float radius, Vec fallback) {
		const Vec axis = capsule.end - capsule.start;
		const float t = std::clamp((point - capsule.start).dot(axis) / std::max(axis.squareMagnitude(), 1e-12f), 0.f, 1.f);
		const Vec center = capsule.start + axis * t;
		Vec normal = point - center;
		const float limit = capsule.radius + radius;
		if (normal.squareMagnitude() >= limit * limit) {
			return;
		}
		if (normal.squareMagnitude() < 1e-12f) {
			normal = fallback - center;
			if (axis.squareMagnitude() > 1e-12f) {
				normal -= axis * (normal.dot(axis) / axis.squareMagnitude());
			}
			if (normal.squareMagnitude() < 1e-12f) {
				normal = axis.cross(std::abs(axis.x) < std::abs(axis.y) ? Vec { 1, 0, 0 } : Vec { 0, 1, 0 });
			}
			if (normal.squareMagnitude() < 1e-12f) {
				normal = { 1, 0, 0 };
			}
		}
		point = center + normal * (limit / normal.magnitude());
	}
}

void step(Guide& guide, const Parameters& parameters, std::span<const Capsule> colliders, float dt) {
	auto& points = guide.particles;
	const auto& rest = guide.rest;
	if (rest.size() < 2) {
		return;
	}
	if (!guide.initialized || points.size() != rest.size() || !(dt > 0.f) || dt > .1f
		|| (points.front().position - rest.front()).squareMagnitude() > parameters.resetDistance * parameters.resetDistance) {
		points.resize(rest.size());
		for (size_t i = 0; i < points.size(); ++i) {
			points[i] = Particle { rest[i] };
		}
		points.front().inverseMass = 0.f;
		guide.initialized = true;
		return;
	}
	// Interpolate the moving pin so a slow frame doesn't inject a single large impulse.
	const Vec start = points.front().position;
	const unsigned steps = std::clamp(unsigned(std::ceil(dt * 120.f)), 1u, 12u);
	const float h = dt / steps;
	const float damping = std::exp(-parameters.drag * h);
	for (unsigned sub = 1; sub <= steps; ++sub) {
		points.front().position = start + (rest.front() - start) * (float(sub) / steps);
		const Vec offset = points.front().position - rest.front();
		for (size_t i = 1; i < points.size(); ++i) {
			auto& p = points[i];
			p.previous = p.position;
			p.velocity = parameters.wind + (p.velocity - parameters.wind) * damping + parameters.acceleration * h;
			p.position += p.velocity * h;
			p.lengthLambda = 0.f;
			p.shapeLambda = {};
			p.bendLambda = {};
		}
		for (unsigned iteration = 0; iteration < parameters.iterations; ++iteration) {
			for (size_t i = 1; i < points.size(); ++i) {
				auto& p = points[i];
				p.position += correction(p.position - rest[i] - offset, 1.f, parameters.shapeCompliance, h, p.shapeLambda);
				if (i < 2) {
					continue;
				}
				// Preserve signed rest curvature, including curls. A two-hop distance alone loses the bend direction.
				auto& a = points[i - 2];
				auto& b = points[i - 1];
				const Vec error = (p.position - rest[i]) - (b.position - rest[i - 1]) * 2.f + (a.position - rest[i - 2]);
				const Vec delta = correction(error, 5.f + a.inverseMass, parameters.bendCompliance, h, p.bendLambda);
				a.position += delta * a.inverseMass;
				b.position -= delta * 2.f;
				p.position += delta;
			}
			for (size_t i = 1; i < points.size(); ++i) {
				PHYSICS_COMMON::solveDistance(points, { i - 1, i, (rest[i] - rest[i - 1]).magnitude(), 0.f }, h, points[i].lengthLambda);
			}
			// A length projection moves both endpoints, including the preceding particle.
			for (size_t i = 1; i < points.size(); ++i) {
				for (const auto& collider : colliders) {
					collide(points[i].position, collider, parameters.radius, rest[i]);
				}
			}
		}
		for (size_t i = 1; i < points.size(); ++i) {
			auto& p = points[i];
			p.velocity = (p.position - p.previous) * (1.f / h);
			if (!PHYSICS_COMMON::finite(p.velocity)) {
				guide.initialized = false;
				step(guide, parameters, colliders, 0.f);
				return;
			}
		}
	}
}
}
