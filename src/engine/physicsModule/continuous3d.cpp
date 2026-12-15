#include "characterMotor.h"
#include "collisionModule/compoundCollider.h"
#include "physicWorld.h"
#include "physicsCommon/continuous.inl"

namespace IKIGAI::PHYSICS {
namespace {
	using View = COLLISION::ShapeView3D;
	using Gap = PHYSICS_COMMON::AxisGap<Vec3>;
	struct Motion {
		Body& body;
		bool moving() const {
			return body.type == BodyType::Dynamic && body.getAwake();
		}
		Vec3 velocity() const {
			return moving() ? body.getVelocity() : Vec3 {};
		}
		float angularSpeed() const {
			if (!moving() || body.getRotation().squareMagnitude() == 0 || (body.shape.kind == Shape::Kind::Sphere && body.centerOfMass == Vec3 {})) {
				return 0;
			}
			const auto box = COLLISION::bounds(geometry(body));
			Vec3 extent {};
			const auto position = body.getPosition();
			for (int i = 0; i < 3; ++i) {
				extent[i] = std::max(std::abs(box.max[i] - position[i]), std::abs(box.min[i] - position[i]));
			}
			return body.getRotation().magnitude() * extent.magnitude();
		}
		bool active(float dt) const {
			return moving() && (velocity().magnitude() + angularSpeed()) * dt >= body.ccdMotionThreshold;
		}
		auto bounds(float dt) const {
			auto box = COLLISION::bounds(geometry(body));
			const auto delta = velocity() * dt;
			const float pad = angularSpeed() * dt;
			for (int i = 0; i < 3; ++i) {
				box.min[i] += std::min(0.f, delta[i]) - pad;
				box.max[i] += std::max(0.f, delta[i]) + pad;
			}
			return box;
		}
		MATH::QuaternionF orientation(float time) const {
			auto q = body.getOrientation();
			if (!moving()) {
				return q;
			}
			// Preserve the existing integrator for bodies that did not opt in.
			if (!body.continuous) {
				q.addScaledVector(body.getRotation(), time);
				return MATH::QuaternionF::Normalize(q);
			}
			const auto omega = body.getRotation();
			const float speed = omega.magnitude();
			if (speed == 0) {
				return q;
			}
			const float angle = speed * time * .5f;
			const Vec3 axis = omega * (std::sin(angle) / speed);
			return MATH::QuaternionF::Normalize(MATH::QuaternionF(axis.x, axis.y, axis.z, std::cos(angle)) * q);
		}
		View at(float time) const {
			if (!moving() || time == 0) {
				return geometry(body);
			}
			const auto q = orientation(time);
			return { body.shape, body.getPosition() + velocity() * time - q * body.centerOfMass,
				{ q * Vec3 { 1, 0, 0 }, q * Vec3 { 0, 1, 0 }, q * Vec3 { 0, 0, 1 } } };
		}
		void advance(float time) const {
			if (!moving()) {
				return;
			}
			body.setPosition(body.getPosition() + velocity() * time);
			body.setOrientation(orientation(time));
			body.calculateDerivedData();
		}
	};
	float support(const View& view, Vec3 n) {
		if (view.shape.kind == Shape::Kind::Box) {
			float extent = 0;
			for (int i = 0; i < 3; ++i) {
				extent += std::abs(n.dot(view.axes[i])) * view.shape.halfSize[i];
			}
			return extent;
		}
		float projection = -std::numeric_limits<float>::infinity();
		for (auto vertex : view.shape.polyhedron->vertices) {
			projection = std::max(projection, n.dot(view.world(vertex) - view.position));
		}
		return projection;
	}
	template <class Visit> void axes(const View& shape, bool edges, Visit visit) {
		if (shape.shape.kind == Shape::Kind::Box) {
			for (auto axis : shape.axes) {
				visit(axis);
			}
		}
		else if (edges) {
			const auto& hull = *shape.shape.polyhedron;
			for (auto edge : hull.edges) {
				visit(shape.world(hull.vertices[edge[1]]) - shape.world(hull.vertices[edge[0]]));
			}
		}
		else {
			for (auto& face : shape.shape.polyhedron->faces) {
				visit(shape.world(face.normal) - shape.position);
			}
		}
	}
	Gap separation(const View& a, const View& b) {
		if (a.shape.kind == Shape::Kind::Sphere || b.shape.kind == Shape::Kind::Sphere) {
			const bool first = a.shape.kind == Shape::Kind::Sphere;
			const auto& sphere = first ? a : b;
			const float r = sphere.shape.radius;
			const auto result = CHARACTER::leafSeparation({ sphere.position - Vec3 { 0, r, 0 }, r, 2 * r }, first ? b : a);
			return { result.gap, first ? -result.normal : result.normal };
		}
		Gap gap;
		auto project = [&](Vec3 axis) {
			const float length = axis.magnitude();
			if (length < 1e-8f) {
				return;
			}
			const Vec3 n = axis * (1.f / length);
			const float offset = (b.position - a.position).dot(n);
			gap.consider(offset - support(a, n) - support(b, -n), n);
			gap.consider(-offset - support(a, -n) - support(b, n), -n);
		};
		axes(a, false, project);
		axes(b, false, project);
		axes(a, true, [&](Vec3 u) { axes(b, true, [&](Vec3 v) { project(u.cross(v)); }); });
		return gap;
	}
	float sweepPair(Body& a, Body& b, float limit, bool skipInitial) {
		Motion first { a };
		Motion second { b };
		float best = std::numeric_limits<float>::infinity();
		const auto relative = first.velocity() - second.velocity();
		const float angular = first.angularSpeed() + second.angularSpeed();
		const auto countA = COLLISION::compoundLeafCount(geometry(a));
		const auto countB = COLLISION::compoundLeafCount(geometry(b));
		for (size_t i = 0; i < countA; ++i) {
			for (size_t j = 0; j < countB; ++j) {
				auto gap
					= [&](float t) { return separation(COLLISION::compoundLeafView(first.at(t), i), COLLISION::compoundLeafView(second.at(t), j)); };
				const float time = PHYSICS_COMMON::firstImpact(std::min(limit, best), relative, angular, a.isTrigger || b.isTrigger, gap);
				if (!skipInitial || time > 0) {
					best = std::min(best, time);
				}
			}
		}
		return best;
	}
}
void PhysicWorld::advanceContinuous(float dt) {
	PHYSICS_COMMON::advanceToImpacts<3>(
		mBodies, dt, settings.cellSize, mTriggers, [](Body& b) { return Motion { b }; }, sweepPair,
		[this](const Body& a, const Body& b) { return collisionEnabled(a.id, b.id); }, [this, dt] { solveRigid(dt); });
}
}
