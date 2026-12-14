#if USE_AI
#include "steeringSystem.h"
#include "coreModule/ecs/components/behaviorTreeComponent.h"
#include "coreModule/ecs/components/characterMotorComponent.h"
#include "coreModule/ecs/components/perceptionComponent.h"
#include "coreModule/ecs/components/steeringComponent.h"
#include "sceneModule/scene.h"
#include <cmath>
namespace IKIGAI::ECS {
namespace {
	using namespace AI;
	Point desired(Object& object, SteeringComponent& agent, SCENE_SYSTEM::Scene& scene, const NavigationFrame& frame,
		std::span<const Point> neighbors, float dt) {
		const auto& s = agent.settings();
		if (!agent.active || dt <= 0) {
			return {};
		}
		const auto position = object.tryGetTransform()->getWorldPosition();
		auto target = agent.goal;
		int tracked = 0;
		if (!agent.overrideTarget && s.UsePerception) {
			auto sensor = object.getComponent<PerceptionComponent>();
			if (!sensor || !sensor->contact.id) {
				agent.onDisable();
				return {};
			}
			target = sensor->contact.position;
			tracked = sensor->contact.id;
		}
		else if (!agent.overrideTarget && s.TargetId) {
			auto other = scene.findObjectByID(Entity(Entity::ID(s.TargetId)));
			if (!other || !other->isAlive() || !other->getIsActive() || !other->tryGetTransform()) {
				agent.onDisable();
				return {};
			}
			target = other->tryGetTransform()->getWorldPosition();
			tracked = s.TargetId;
		}
		auto targetVelocity = tracked && agent.tracked == tracked ? (target - agent.previousTarget) * (1.f / dt) : Point {};
		agent.tracked = tracked;
		agent.previousTarget = target;
		agent.reached = false;
		auto mode = s.Mode;
		const bool follow = mode == SteeringMode::FollowPath;
		if (follow) {
			if (!frame.query || (s.Drive == SteeringDrive::Motor && frame.query->volumetric())) {
				return {};
			}
			if (agent.navigation.lock() != frame.query) {
				agent.navigation = frame.query;
				agent.follower.reset();
			}
			auto waypoint = agent.follower.next(*frame.query, position, target, s.Tolerance);
			if (!waypoint) {
				return {};
			}
			if (agent.follower.finished()) {
				agent.reached = true;
				return {};
			}
			target = *waypoint;
		}
		if (s.Drive == SteeringDrive::Motor) {
			target.y = position.y;
			targetVelocity.y = 0;
		}
		float distance = distance3D(position, target);
		const bool toward = mode != SteeringMode::Flee && mode != SteeringMode::Evade;
		if (!follow && toward && distance <= s.Tolerance) {
			agent.reached = true;
			return {};
		}
		Point velocity {};
		if (follow) {
			// Stay on the portal corridor even when inertia would cut across a corner.
			float speed = std::min(distance / dt, Point::Length(agent.velocity) + s.Acceleration * dt);
			if (agent.follower.finalSegment()) {
				speed = std::min(speed, std::max(.01f, s.Speed * distance / s.SlowRadius));
			}
			velocity = (target - position) * (std::min(s.Speed, speed) / std::max(distance, 1e-6f));
		}
		else {
			velocity = steer(
				{ mode, position, agent.velocity, target, targetVelocity, s.Speed, s.Acceleration, s.SlowRadius, s.Separation }, neighbors, dt);
			if (toward && Point::Length(velocity) * dt > distance) {
				velocity = (target - position) * (1.f / dt);
			}
		}
		if (s.Drive == SteeringDrive::Motor) {
			velocity.y = 0;
		}
		return velocity;
	}
}
void SteeringSystem::update(SCENE_SYSTEM::Scene& scene, const NavigationFrame& frame, float dt) {
	std::vector<Object*> agents;
	std::vector<Point> positions;
	for (const auto& object : scene.getObjects()) {
		if (object->isAlive() && object->getIsActive() && object->tryGetTransform() && object->getComponent<SteeringComponent>()) {
			agents.push_back(object.get());
			positions.push_back(object->tryGetTransform()->getWorldPosition());
		}
	}
	// Sample all positions before moving any agent, independent of scene order.
	for (auto* object : agents) {
		auto agent = object->getComponent<SteeringComponent>();
		agent->velocity = desired(*object, *agent, scene, frame, positions, dt);
	}
	for (auto* object : agents) {
		auto agent = object->getComponent<SteeringComponent>();
		auto velocity = agent->velocity;
		auto drive = agent->settings().Drive;
		if (drive == SteeringDrive::Manual) {
			continue;
		}
		if (auto tree = object->getComponent<BehaviorTreeComponent>(); tree && !tree->settings.Motor.empty()) {
			throw std::runtime_error("Steering and Behavior Tree cannot both drive a motor");
		}
#if USE_PHYSICS_3D
		auto motor = object->getComponent<CharacterMotorComponent>();
		if (drive == SteeringDrive::Motor) {
			if (!motor) {
				throw std::runtime_error("Steering requires CharacterMotorComponent");
			}
			motor->wish = velocity;
			if (Point::Length(velocity) > 1e-5f) {
				motor->desiredHeading = std::atan2(velocity.x, velocity.z) * (180.f / MATH::PI);
			}
			continue;
		}
		if (motor) {
			throw std::runtime_error("Use Motor or Manual steering for a character motor");
		}
#else
		if (drive == SteeringDrive::Motor) {
			throw std::runtime_error("Motor steering requires USE_PHYSICS_3D");
		}
#endif
		if (object->hasParent()) {
			throw std::runtime_error("Transform steering requires an unparented agent");
		}
		if (Point::Length(velocity) > 1e-6f) {
			auto* transform = object->tryGetTransform();
			transform->setLocalPosition(transform->getLocalPosition() + velocity * dt);
		}
	}
}
}
#endif
