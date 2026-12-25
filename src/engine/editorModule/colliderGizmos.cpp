#include "componentGizmos.h"

#ifdef USE_EDITOR
#if USE_PHYSICS_2D
#include "coreModule/ecs/components/physics2dComponent.h"
#endif
#if USE_PHYSICS_3D
#include "collisionModule/compoundCollider.h"
#include "coreModule/ecs/components/capsuleColliderComponent.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/physicsComponent.h"
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace IKIGAI::EDITOR {
namespace {
#if USE_PHYSICS_2D || USE_PHYSICS_3D
	using Vec = MATH::Vector3f;
	using Rotation = MATH::QuaternionF;
	constexpr ImU32 colliderColor = IM_COL32(113, 230, 117, 235);
	constexpr ImU32 offsetColor = IM_COL32(128, 209, 255, 245);
	constexpr float minimumSize = .001f;
	const std::array<Vec, 3> axes { Vec { 1, 0, 0 }, Vec { 0, 1, 0 }, Vec { 0, 0, 1 } };
	constexpr std::array<const char*, 3> axisNames { "X", "Y", "Z" };

	struct Pose {
		Vec center {};
		std::array<Vec, 3> basis = axes;
		Vec world(Vec local) const {
			return center + basis[0] * local.x + basis[1] * local.y + basis[2] * local.z;
		}
	};
	bool finite(Vec v) {
		return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
	}
	bool positive(float v) {
		return std::isfinite(v) && v > 0.f;
	}
	Pose makePose(Vec center, const Rotation& rotation) {
		return { center, { rotation * axes[0], rotation * axes[1], rotation * axes[2] } };
	}
	bool validPose(const Pose& pose) {
		return finite(pose.center)
			&& std::all_of(pose.basis.begin(), pose.basis.end(), [](Vec axis) { return finite(axis) && std::abs(axis.dot(axis) - 1.f) < 1e-3f; });
	}
	template <class Component, class Set>
	void scalarHandle(const GizmoCanvas& canvas, std::string id, std::string label, Vec position, Vec direction, float value, Set set,
		float minimum = minimumSize, float maximum = std::numeric_limits<float>::max(), ImU32 color = colliderColor) {
		GizmoHandle handle;
		handle.id = std::move(id);
		handle.label = std::move(label);
		handle.position = position;
		handle.direction = direction;
		handle.value = value;
		handle.color = color;
		handle.apply = [set, minimum, maximum, value](const ECS::Object& object, float requested) {
			auto component = object.getComponent<Component>();
			if (!component || !std::isfinite(requested) || !(minimum <= maximum)) {
				return false;
			}
			if (requested == value) {
				return set(*component, value);
			}
			return set(*component, std::clamp(requested, minimum, maximum));
		};
		handle.restore = [set, value](const ECS::Object& object) {
			if (auto component = object.getComponent<Component>()) {
				set(*component, value);
			}
		};
		canvas.handle(std::move(handle));
	}

	void box(const GizmoCanvas& canvas, const Pose& pose, Vec half, int dimensions) {
		const int count = 1 << dimensions;
		for (int i = 0; i < count; ++i) {
			Vec local { i & 1 ? half.x : -half.x, i & 2 ? half.y : -half.y, i & 4 ? half.z : -half.z };
			for (int axis = 0; axis < dimensions; ++axis) {
				if ((i & (1 << axis)) == 0) {
					auto end = local;
					end[axis] = half[axis];
					canvas.line(pose.world(local), pose.world(end), colliderColor);
				}
			}
		}
	}
	template <class Component>
	void radiusHandles(const GizmoCanvas& canvas, const Pose& pose, float radius, int dimensions, const std::string& prefix) {
		for (int axis = 0; axis < dimensions; ++axis) {
			const auto direction = pose.basis[axis];
			scalarHandle<Component>(canvas, prefix + axisNames[axis], "Radius", pose.center + direction * radius, direction, radius,
				[](Component& component, float value) {
					if (component.settings.ShapeKind != 0 || !positive(value)) {
						return false;
					}
					component.setRadius(value);
					return true;
				});
		}
	}
	template <class Component, class Half>
	void boxHandles(const GizmoCanvas& canvas, const Pose& pose, Half half, int dimensions, const std::string& prefix) {
		for (int axis = 0; axis < dimensions; ++axis) {
			const auto direction = pose.basis[axis];
			scalarHandle<Component>(canvas, prefix + axisNames[axis], std::string("Half size ") + axisNames[axis],
				pose.center + direction * half[axis], direction, half[axis], [axis](Component& component, float value) {
					if (component.settings.ShapeKind != 1 || !positive(value)) {
						return false;
					}
					auto updated = component.getHalfSize();
					updated[axis] = value;
#if USE_PHYSICS_2D
					if constexpr (std::is_same_v<Component, ECS::Physics2DComponent>) {
						try {
							PHYSICS2D::Shape::box(updated);
						} catch (const std::invalid_argument&) {
							return false;
						}
					}
#endif
					component.setHalfSize(updated);
					return true;
				});
		}
	}
#endif

#if USE_PHYSICS_2D
	using Rigid2D = ECS::Physics2DComponent;
	void polygonHandles(const GizmoCanvas& canvas, const Pose& pose, const std::vector<MATH::Vector2f>& vertices) {
		for (int axis = 0; axis < 2; ++axis) {
			const auto extreme = *std::max_element(vertices.begin(), vertices.end(), [axis](auto a, auto b) { return a[axis] < b[axis]; });
			const float extent = extreme[axis];
			if (!positive(extent)) {
				continue;
			}
			scalarHandle<Rigid2D>(canvas, std::string("collider2d.polygon.") + axisNames[axis], std::string("Polygon extent ") + axisNames[axis],
				pose.world({ extreme.x, extreme.y, 0 }), pose.basis[axis], extent, [axis, vertices, extent](Rigid2D& component, float value) {
					if (component.settings.ShapeKind != 2 || component.settings.Vertices.size() != vertices.size() || !positive(value)) {
						return false;
					}
					auto updated = vertices;
					for (auto& vertex : updated) {
						vertex[axis] *= value / extent;
					}
					try {
						// A positive scale preserves convexity and the centre of mass;
						// the factory also rejects edges made numerically degenerate.
						PHYSICS2D::Shape::polygon(updated);
					} catch (const std::invalid_argument&) {
						return false;
					}
					component.settings.Vertices = std::move(updated);
					return true;
				});
		}
	}
	void rigid2d(const Rigid2D& component, const GizmoCanvas& canvas) {
		const auto& owner = component.obj.get();
		const auto* transform = owner.tryGetTransform();
		const auto& settings = component.settings;
		if (canvas.screen || !transform || owner.hasParent() || settings.BodyMode < 0 || settings.BodyMode > 1) {
			return;
		}
		const auto scale = transform->getLocalScale();
		const auto rotation = transform->getLocalRotation();
		if (!(std::abs(scale.x - 1.f) <= 1e-4f && std::abs(scale.y - 1.f) <= 1e-4f && std::abs(rotation.x) <= 1e-4f
				&& std::abs(rotation.y) <= 1e-4f)) {
			return;
		}
		// Use the same Z rotation as Physics2DSystem and retain the object's render plane.
		const float angle = Rotation::ToEulerAngles(rotation).z;
		const Pose pose { transform->getLocalPosition(),
			{ Vec { std::cos(angle), std::sin(angle), 0 }, Vec { -std::sin(angle), std::cos(angle), 0 }, axes[2] } };
		if (!validPose(pose)) {
			return;
		}
		try {
			switch (settings.ShapeKind) {
			case 0:
				PHYSICS2D::Shape::circle(settings.Radius);
				canvas.circle(pose.center, pose.basis[0] * settings.Radius, pose.basis[1] * settings.Radius, colliderColor);
				radiusHandles<Rigid2D>(canvas, pose, settings.Radius, 2, "collider2d.radius.");
				break;
			case 1:
				PHYSICS2D::Shape::box(settings.HalfSize);
				box(canvas, pose, { settings.HalfSize.x, settings.HalfSize.y, 0 }, 2);
				boxHandles<Rigid2D>(canvas, pose, settings.HalfSize, 2, "collider2d.half.");
				break;
			case 2: {
				const auto shape = PHYSICS2D::Shape::polygon(settings.Vertices);
				const auto& vertices = shape.vertices;
				for (size_t i = 0; i < vertices.size(); ++i) {
					const auto a = vertices[i];
					const auto b = vertices[(i + 1) % vertices.size()];
					canvas.line(pose.world({ a.x, a.y, 0 }), pose.world({ b.x, b.y, 0 }), colliderColor);
				}
				polygonHandles(canvas, pose, settings.Vertices);
				break;
			}
			default:
				break;
			}
		} catch (const std::invalid_argument&) {
			// Invalid authored shapes have no corresponding simulation geometry.
		}
	}
#endif

#if USE_PHYSICS_3D
	using Rigid3D = ECS::Physics3DComponent;
	void sphere(const GizmoCanvas& canvas, const Pose& pose, float radius) {
		for (int axis = 0; axis < 3; ++axis) {
			canvas.circle(pose.center, pose.basis[axis] * radius, pose.basis[(axis + 1) % 3] * radius, colliderColor);
		}
	}

	bool editChild(Rigid3D& component, size_t index, size_t count, MATH::Vector3f Rigid3D::ColliderBox::* member, int axis, float value) {
		auto& settings = component.settings;
		if (settings.ShapeKind != 2 || settings.BodyMode != 0 || settings.Boxes.size() != count || index >= count) {
			return false;
		}
		auto& field = (settings.Boxes[index].*member)[axis];
		const float previous = field;
		field = value;
		try {
			component.colliderShape();
		} catch (const std::invalid_argument&) {
			field = previous;
			return false;
		}
		return true;
	}

	void compound(const GizmoCanvas& canvas, const Pose& body, const Rigid3D& component, const PHYSICS::Shape& shape) {
		const auto children = shape.compoundCollider->children();
		for (size_t i = 0; i < children.size(); ++i) {
			const auto& child = children[i];
			const auto& descriptor = component.settings.Boxes[i];
			Pose pose { body.world(child.position), {} };
			for (int axis = 0; axis < 3; ++axis) {
				const auto local = child.axes[axis];
				pose.basis[axis] = body.basis[0] * local.x + body.basis[1] * local.y + body.basis[2] * local.z;
			}
			const auto half = child.shape.halfSize;
			box(canvas, pose, half, 3);
			const std::string prefix = "collider3d.compound." + std::to_string(i) + ".";
			const std::string label = "Box " + std::to_string(i + 1) + " ";
			for (int axis = 0; axis < 3; ++axis) {
				const auto direction = pose.basis[axis];
				scalarHandle<Rigid3D>(canvas, prefix + "half." + axisNames[axis], label + "half size " + axisNames[axis],
					pose.center + direction * half[axis], direction, half[axis],
					[index = i, count = children.size(), axis](
						Rigid3D& target, float value) { return editChild(target, index, count, &Rigid3D::ColliderBox::HalfSize, axis, value); });

				// Position is in the body's local frame. Put offset handles on the opposite
				// side of the box to keep them distinct from the positive size handles.
				const auto offsetDirection = body.basis[axis];
				float extent = 0;
				for (int j = 0; j < 3; ++j) {
					extent += std::abs(pose.basis[j].dot(offsetDirection)) * half[j];
				}
				scalarHandle<Rigid3D>(
					canvas, prefix + "position." + axisNames[axis], label + "offset " + axisNames[axis], pose.center - offsetDirection * extent,
					offsetDirection, descriptor.Position[axis],
					[index = i, count = children.size(), axis](
						Rigid3D& target, float value) { return editChild(target, index, count, &Rigid3D::ColliderBox::Position, axis, value); },
					std::numeric_limits<float>::lowest(), std::numeric_limits<float>::max(), offsetColor);
			}
		}
	}
	void rigid3d(const Rigid3D& component, const GizmoCanvas& canvas) {
		const auto& owner = component.obj.get();
		const auto* transform = owner.tryGetTransform();
		const auto& settings = component.settings;
		if (canvas.screen || !transform || settings.BodyMode < 0 || settings.BodyMode > 1 || (owner.hasParent() && settings.BodyMode != 0)) {
			return;
		}
		std::shared_ptr<ECS::Object> current;
		for (auto node = &owner; node;) {
			const auto* local = node->tryGetTransform();
			if (!local) {
				return;
			}
			const auto scale = local->getLocalScale();
			if (!(std::abs(scale.x - 1.f) <= 1e-4f && std::abs(scale.y - 1.f) <= 1e-4f && std::abs(scale.z - 1.f) <= 1e-4f)) {
				return;
			}
			current = node->getParent();
			node = current.get();
		}
		const auto pose = makePose(transform->getWorldPosition(), transform->getWorldRotation());
		if (!validPose(pose)) {
			return;
		}
		try {
			const auto shape = component.colliderShape();
			switch (shape.kind) {
			case PHYSICS::Shape::Kind::Sphere:
				sphere(canvas, pose, shape.radius);
				radiusHandles<Rigid3D>(canvas, pose, shape.radius, 3, "collider3d.radius.");
				break;
			case PHYSICS::Shape::Kind::Box:
				box(canvas, pose, shape.halfSize, 3);
				boxHandles<Rigid3D>(canvas, pose, shape.halfSize, 3, "collider3d.half.");
				break;
			case PHYSICS::Shape::Kind::Compound:
				if (shape.compoundCollider) {
					compound(canvas, pose, component, shape);
				}
				break;
			default:
				break;
			}
		} catch (const std::invalid_argument&) {
			// Invalid or unavailable compound data have no simulation shape.
		}
	}
	void capsule(const ECS::CapsuleColliderComponent& component, const GizmoCanvas& canvas) {
		using Capsule = ECS::CapsuleColliderComponent;
		const auto* transform = component.obj.get().tryGetTransform();
		if (canvas.screen || !transform) {
			return;
		}
		const auto radius = component.settings.Radius;
		const auto height = component.settings.Height;
		const auto feet = transform->getWorldPosition();
		if (!finite(feet) || !positive(radius) || !std::isfinite(height) || height < 2 * radius) {
			return;
		}
		// The query capsule is upright regardless of the character's orientation.
		const Vec up = axes[1];
		const auto low = feet + up * radius;
		const auto high = feet + up * (height - radius);
		canvas.circle(low, axes[0] * radius, axes[2] * radius, colliderColor);
		canvas.circle(high, axes[0] * radius, axes[2] * radius, colliderColor);
		for (const auto radial : { axes[0], axes[2], axes[0] * -1.f, axes[2] * -1.f }) {
			canvas.line(low + radial * radius, high + radial * radius, colliderColor);
			auto lastLow = low + radial * radius;
			auto lastHigh = high + radial * radius;
			for (int step = 1; step <= 12; ++step) {
				const float angle = MATH::PI * .5f * float(step) / 12.f;
				const auto horizontal = radial * (radius * std::cos(angle));
				const auto vertical = up * (radius * std::sin(angle));
				const auto nextLow = low + horizontal - vertical;
				const auto nextHigh = high + horizontal + vertical;
				canvas.line(lastLow, nextLow, colliderColor);
				canvas.line(lastHigh, nextHigh, colliderColor);
				lastLow = nextLow;
				lastHigh = nextHigh;
			}
		}
		for (int axis : { 0, 2 }) {
			scalarHandle<Capsule>(
				canvas, std::string("capsule.radius.") + axisNames[axis], "Capsule radius", feet + up * (height * .5f) + axes[axis] * radius,
				axes[axis], radius,
				[](Capsule& target, float value) {
					if (!positive(value) || value > target.settings.Height * .5f) {
						return false;
					}
					target.settings.Radius = value;
					return true;
				},
				std::min(minimumSize, height * .5f), height * .5f);
		}
		scalarHandle<Capsule>(
			canvas, "capsule.height", "Capsule height", feet + up * height, up, height,
			[](Capsule& target, float value) {
				if (!positive(value) || value < 2 * target.settings.Radius) {
					return false;
				}
				target.settings.Height = value;
				return true;
			},
			radius * 2);
	}
	void legacy(const ECS::PhysicsComponent& component, const GizmoCanvas& canvas) {
		if (canvas.screen || !component.body || !component.collider) {
			return;
		}
		const auto pose = makePose(component.body->getPosition(), component.body->getOrientation());
		if (!validPose(pose)) {
			return;
		}
		switch (component.collisionType) {
		case ECS::CollisionType::SPHERE: {
			const auto* shape = dynamic_cast<const PHYSICS::CollisionSphere*>(component.collider.get());
			if (shape && positive(shape->radius)) {
				sphere(canvas, pose, shape->radius);
			}
			break;
		}
		case ECS::CollisionType::AABB:
		case ECS::CollisionType::OBB: {
			const auto* shape = dynamic_cast<const PHYSICS::CollisionBox*>(component.collider.get());
			if (shape && positive(shape->halfSize.x) && positive(shape->halfSize.y) && positive(shape->halfSize.z)) {
				box(canvas, pose, shape->halfSize, 3);
			}
			break;
		}
		default:
			break;
		}
	}
#endif
}

void registerColliderGizmos(ComponentGizmos& gizmos) {
#if USE_PHYSICS_2D
	gizmos.add<ECS::Physics2DComponent>("2D collider", rigid2d);
#endif
#if USE_PHYSICS_3D
	gizmos.add<ECS::Physics3DComponent>("3D collider", rigid3d);
	gizmos.add<ECS::CapsuleColliderComponent>("Character capsule", capsule);
	gizmos.add<ECS::PhysicsComponent>("Legacy 3D collider", legacy);
#endif
	(void)gizmos;
}
}
#endif
