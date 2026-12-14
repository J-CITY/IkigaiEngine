#include "behaviorTreeSystem.h"
#include "coreModule/ecs/components/behaviorTreeComponent.h"
#include "navigationSystem.h"
#include "perceptionSystem.h"
#include "sceneModule/scene.h"
#include "steeringSystem.h"

namespace IKIGAI::ECS {
void BehaviorTreeSystem::applyCommands(SCENE_SYSTEM::Scene& scene) {
	for (const auto& object : scene.getObjects()) {
		if (auto component = object->getComponent<BehaviorTreeComponent>()) {
			component->applyCommands(scene);
		}
	}
}
void BehaviorTreeSystem::update(SCENE_SYSTEM::Scene& scene, double dt) {
	const auto frame = NavigationSystem::update(scene);
	PerceptionSystem::update(scene, frame, float(dt));
	SteeringSystem::update(scene, frame, float(dt));
	for (const auto& object : scene.getObjects()) {
		if (object->isAlive() && object->getIsActive()) {
			if (auto component = object->getComponent<BehaviorTreeComponent>()) {
				component->update(scene, dt, frame.query);
			}
		}
	}
}
}
