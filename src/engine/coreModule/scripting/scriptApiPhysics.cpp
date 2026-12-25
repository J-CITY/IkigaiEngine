#include "scriptApiDomains.h"

#if USE_PHYSICS_2D || USE_PHYSICS_3D
#include "coreModule/ecs/object.h"
#include "sceneModule/scene.h"
#include <cmath>
#include <cstdint>
#include <stdexcept>
#endif
#if USE_PHYSICS_2D
#include "coreModule/ecs/components/physics2dComponent.h"
#endif
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/physics3dComponent.h"
#include "physicsModule/worldQueries.h"
#endif

namespace IKIGAI::SCRIPTING {
namespace {
#if USE_PHYSICS_2D || USE_PHYSICS_3D
	using ObjectPtr = std::shared_ptr<ECS::Object>;

	template <class T> T& requirePhysicsComponent(const ObjectPtr& target) {
		auto component = RequireScriptTarget(target).getComponent<T>();
		if (!component) {
			throw std::invalid_argument("Target does not have the required physics component");
		}
		return *component;
	}

	template <class T> T& requireDynamicComponent(const ObjectPtr& target) {
		auto& component = requirePhysicsComponent<T>(target);
		const auto* scene = target->getScene();
		if (!scene || scene->isAuthoring() || !target->getIsActive()) {
			throw std::invalid_argument("Target must be active in a runtime scene");
		}
		if (component.settings.BodyMode != 1) {
			throw std::invalid_argument("Operation requires a dynamic body");
		}
		return component;
	}
#endif

#if USE_PHYSICS_2D
	using Body2D = ECS::Physics2DComponent;

	MATH::Vector2f velocity2D(const ObjectPtr& target) {
		auto& component = requirePhysicsComponent<Body2D>(target);
		if (const auto* body = component.body()) {
			return { body->velocity.x, body->velocity.y };
		}
		return component.settings.Velocity;
	}

	float angularVelocity2D(const ObjectPtr& target) {
		auto& component = requirePhysicsComponent<Body2D>(target);
		const auto* body = component.body();
		return body ? body->angularVelocity : component.settings.AngularVelocity;
	}

	void applyForce2D(ObjectPtr target, float x, float y) {
		requireDynamicComponent<Body2D>(target).applyForce({ x, y });
	}

	void applyImpulse2D(ObjectPtr target, float x, float y) {
		requireDynamicComponent<Body2D>(target).applyImpulse({ x, y });
	}

	void setVelocity2D(ObjectPtr target, float x, float y) {
		auto& component = requireDynamicComponent<Body2D>(target);
		component.setVelocity({ x, y }, angularVelocity2D(target));
	}

	void setAngularVelocity2D(ObjectPtr target, float radiansPerSecond) {
		auto& component = requireDynamicComponent<Body2D>(target);
		component.setVelocity(velocity2D(target), radiansPerSecond);
	}
#endif

#if USE_PHYSICS_3D
	using Body3D = ECS::Physics3DComponent;

	MATH::Vector3f velocity3D(const ObjectPtr& target) {
		auto& component = requirePhysicsComponent<Body3D>(target);
		const auto* body = component.body();
		return body ? body->getVelocity() : component.settings.Velocity;
	}

	MATH::Vector3f angularVelocity3D(const ObjectPtr& target) {
		auto& component = requirePhysicsComponent<Body3D>(target);
		const auto* body = component.body();
		return body ? body->getRotation() : component.settings.AngularVelocity;
	}

	void applyForce3D(ObjectPtr target, float x, float y, float z) {
		requireDynamicComponent<Body3D>(target).applyForce({ x, y, z });
	}

	void applyImpulse3D(ObjectPtr target, float x, float y, float z) {
		requireDynamicComponent<Body3D>(target).applyImpulse({ x, y, z });
	}

	void setLiveVelocity3D(Body3D& component, MATH::Vector3f velocity, MATH::Vector3f angular) {
		if (const auto& lease = component.runtime) {
			if (auto world = lease->world.lock(); world && world->body(lease->id)) {
				world->setVelocity(lease->id, velocity, angular);
				return;
			}
		}
		component.settings.Velocity = velocity;
		component.settings.AngularVelocity = angular;
	}

	void setVelocity3D(ObjectPtr target, float x, float y, float z) {
		auto& component = requireDynamicComponent<Body3D>(target);
		setLiveVelocity3D(component, { x, y, z }, angularVelocity3D(target));
	}

	void setAngularVelocity3D(ObjectPtr target, float x, float y, float z) {
		auto& component = requireDynamicComponent<Body3D>(target);
		setLiveVelocity3D(component, velocity3D(target), { x, y, z });
	}

	ObjectPtr raycast3D(ObjectPtr target, float originX, float originY, float originZ, float deltaX, float deltaY, float deltaZ, int mask) {
		auto& owner = RequireScriptTarget(target);
		auto* scene = owner.getScene();
		if (!scene || scene->isAuthoring() || !scene->simulation()) {
			return {};
		}
		const PHYSICS::Vec3 origin { originX, originY, originZ };
		const PHYSICS::Vec3 delta { deltaX, deltaY, deltaZ };
		if (const auto lengthSquared = delta.squareMagnitude();
			!std::isfinite(lengthSquared) || lengthSquared <= 0 || !PHYSICS_COMMON::finite(origin + delta)) {
			throw std::invalid_argument("Ray requires a finite, nonzero displacement");
		}
		PHYSICS::QUERY::Filter filter;
		filter.staticsOnly = false;
		filter.mask = static_cast<std::uint32_t>(mask);
		if (auto component = owner.getComponent<Body3D>()) {
			filter.ignore = component->simulationId();
			filter.layer = static_cast<std::uint32_t>(component->settings.Layer);
		}
		const auto hit = PHYSICS::QUERY::raycast(scene->physics3d(), origin, delta, filter);
		if (!hit) {
			return {};
		}
		for (const auto& object : scene->getObjects()) {
			if (object->isAlive() && object->getIsActive()) {
				if (auto component = object->getComponent<Body3D>(); component && component->simulationId() == hit.body) {
					return object;
				}
			}
		}
		return {};
	}
#endif
}

void RegisterPhysicsScriptApi([[maybe_unused]] UTILS::ReflectionManager& reflection) {
#if USE_PHYSICS_2D
	RegisterScriptFunction(
		reflection, "Physics2DHasBody",
		+[](ObjectPtr target) {
			auto component = RequireScriptTarget(target).getComponent<Body2D>();
			return component && component->body();
		},
		{ "target" }, true);
	RegisterScriptFunction(reflection, "Physics2DGetVelocityX", +[](ObjectPtr target) { return velocity2D(target).x; }, { "target" }, true);
	RegisterScriptFunction(reflection, "Physics2DGetVelocityY", +[](ObjectPtr target) { return velocity2D(target).y; }, { "target" }, true);
	RegisterScriptFunction(
		reflection, "Physics2DGetAngularVelocity", +[](ObjectPtr target) { return angularVelocity2D(target); }, { "target" }, true);
	RegisterScriptFunction(reflection, "Physics2DSetVelocity", &setVelocity2D, { "target", "x", "y" }, false);
	RegisterScriptFunction(reflection, "Physics2DSetAngularVelocity", &setAngularVelocity2D, { "target", "radiansPerSecond" }, false);
	RegisterScriptFunction(reflection, "Physics2DApplyForce", &applyForce2D, { "target", "x", "y" }, false);
	RegisterScriptFunction(reflection, "Physics2DApplyImpulse", &applyImpulse2D, { "target", "x", "y" }, false);
#endif
#if USE_PHYSICS_3D
	RegisterScriptFunction(
		reflection, "Physics3DHasBody",
		+[](ObjectPtr target) {
			auto component = RequireScriptTarget(target).getComponent<Body3D>();
			return component && component->body();
		},
		{ "target" }, true);
	RegisterScriptFunction(reflection, "Physics3DGetVelocityX", +[](ObjectPtr target) { return velocity3D(target).x; }, { "target" }, true);
	RegisterScriptFunction(reflection, "Physics3DGetVelocityY", +[](ObjectPtr target) { return velocity3D(target).y; }, { "target" }, true);
	RegisterScriptFunction(reflection, "Physics3DGetVelocityZ", +[](ObjectPtr target) { return velocity3D(target).z; }, { "target" }, true);
	RegisterScriptFunction(
		reflection, "Physics3DGetAngularVelocityX", +[](ObjectPtr target) { return angularVelocity3D(target).x; }, { "target" }, true);
	RegisterScriptFunction(
		reflection, "Physics3DGetAngularVelocityY", +[](ObjectPtr target) { return angularVelocity3D(target).y; }, { "target" }, true);
	RegisterScriptFunction(
		reflection, "Physics3DGetAngularVelocityZ", +[](ObjectPtr target) { return angularVelocity3D(target).z; }, { "target" }, true);
	RegisterScriptFunction(reflection, "Physics3DSetVelocity", &setVelocity3D, { "target", "x", "y", "z" }, false);
	RegisterScriptFunction(reflection, "Physics3DSetAngularVelocity", &setAngularVelocity3D, { "target", "x", "y", "z" }, false);
	RegisterScriptFunction(reflection, "Physics3DApplyForce", &applyForce3D, { "target", "x", "y", "z" }, false);
	RegisterScriptFunction(reflection, "Physics3DApplyImpulse", &applyImpulse3D, { "target", "x", "y", "z" }, false);
	RegisterScriptFunction(
		reflection, "Physics3DRaycast", &raycast3D, { "target", "originX", "originY", "originZ", "deltaX", "deltaY", "deltaZ", "mask" }, true);
#endif
}
}
