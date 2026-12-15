#include "physics2d.h"
#include "physicsCommon/continuous.inl"
namespace IKIGAI::PHYSICS2D {
namespace {
	using View = COLLISION::ShapeView2D;
	struct Motion {
		Body& body;
		bool moving() const {
			return body.type == BodyType::Dynamic && !body.sleeping;
		}
		Vec2 velocity() const {
			return moving() ? body.velocity : Vec2 {};
		}
		float angularSpeed() const {
			if (!moving() || body.angularVelocity == 0) {
				return 0;
			}
			float radius = 0;
			for (auto v : body.shape.vertices) {
				radius = std::max(radius, length(v));
			}
			return radius * std::abs(body.angularVelocity);
		}
		bool active(float dt) const {
			return moving() && (length(velocity()) + angularSpeed()) * dt >= body.ccdMotionThreshold;
		}
		View at(float t) const {
			return { body.shape, body.position + velocity() * t, body.angle + (moving() ? body.angularVelocity * t : 0) };
		}
		auto bounds(float dt) const {
			auto box = body.bounds();
			const Vec2 delta = velocity() * dt;
			const float pad = angularSpeed() * dt;
			box.min.x += std::min(0.f, delta.x) - pad;
			box.min.y += std::min(0.f, delta.y) - pad;
			box.max.x += std::max(0.f, delta.x) + pad;
			box.max.y += std::max(0.f, delta.y) + pad;
			return UTILS::SPATIAL::SpatialQuery<2, Vec2>::bounds(box.min, box.max);
		}
		void advance(float t) const {
			if (moving()) {
				body.position += body.velocity * t;
				body.angle += body.angularVelocity * t;
			}
		}
	};
	float support(const View& shape, Vec2 n) {
		if (shape.shape.kind == Shape::Kind::Circle) {
			return shape.shape.radius;
		}
		const Vec2 axis = rotate(n, -shape.angle);
		float extent = -std::numeric_limits<float>::infinity();
		for (auto v : shape.shape.vertices) {
			extent = std::max(extent, dot(v, axis));
		}
		return extent;
	}
	auto separation(const View& a, const View& b) {
		PHYSICS_COMMON::AxisGap<Vec2> result;
		auto test = [&](Vec2 axis) {
			const auto n = normalized(axis);
			float offset = dot(b.position - a.position, n);
			result.consider(offset - support(a, n) - support(b, -n), n);
			result.consider(-offset - support(a, -n) - support(b, n), -n);
		};
		test(a.position - b.position);
		auto faces = [&](const View& s, const View& other) {
			const auto& vertices = s.shape.vertices;
			for (size_t i = 0; i < vertices.size(); ++i) {
				test(rotate(perpendicular(vertices[i] - vertices[(i + 1) % vertices.size()]), s.angle));
				if (other.shape.kind == Shape::Kind::Circle) {
					test(s.position + rotate(vertices[i], s.angle) - other.position);
				}
			}
		};
		faces(a, b);
		faces(b, a);
		return result;
	}
	float sweepPair(Body& a, Body& b, float limit, bool skipInitial) {
		Motion first { a };
		Motion second { b };
		const float time = PHYSICS_COMMON::firstImpact(limit, first.velocity() - second.velocity(), first.angularSpeed() + second.angularSpeed(),
			a.isTrigger || b.isTrigger, [&](float t) { return separation(first.at(t), second.at(t)); });
		return skipInitial && time == 0 ? std::numeric_limits<float>::infinity() : time;
	}
}
void World::advanceContinuous(float dt) {
	PHYSICS_COMMON::TriggerPairs excluded;
	for (auto& [id, j] : mJoints) {
		if (!j.collideConnected) {
			excluded.insert(std::minmax(j.a, j.b));
		}
	}
	PHYSICS_COMMON::advanceToImpacts<2>(
		mBodies, dt, settings.cellSize, mTriggers, [](Body& b) { return Motion { b }; }, sweepPair,
		[&](const Body& a, const Body& b) { return !excluded.contains({ a.id, b.id }); },
		[this] {
			findContacts();
			for (int i = 0; i < settings.velocityIterations; ++i) {
				solveContacts();
			}
		});
}
}
