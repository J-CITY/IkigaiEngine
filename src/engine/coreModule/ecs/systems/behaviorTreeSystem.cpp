#include "behaviorTreeSystem.h"
#include "arenaCombatSystem.h"
#include "coreModule/ecs/components/arenaCombatComponent.h"
#include "coreModule/ecs/components/behaviorTreeComponent.h"
#include "coreModule/ecs/components/characterMotorComponent.h"
#include "navigationSystem.h"
#include "perceptionSystem.h"
#include "sceneModule/scene.h"
#include "steeringSystem.h"

namespace IKIGAI::ECS {
void BehaviorTreeSystem::applyCommands(SCENE_SYSTEM::Scene& scene) {
	for (const auto& object : scene.getObjects()) {
		if (auto component = object->getComponent<BehaviorTreeComponent>()) {
			component->applyCommands(scene);
#if USE_PHYSICS_3D
			if (auto guard = object->getComponent<ArenaCombatComponent>(); guard
				&& (guard->activity.phase != ArenaPhase::Free || guard->stun > 0 || guard->attackTime > 0 || guard->blocking
					|| guard->action == ArenaAction::Takedown)) {
				if (auto motor = object->getComponent<CharacterMotorComponent>()) {
					motor->wish = {};
				}
			}
#endif
		}
	}
}
void BehaviorTreeSystem::update(SCENE_SYSTEM::Scene& scene, double dt) {
	const auto frame = NavigationSystem::update(scene);
	PerceptionSystem::update(scene, frame, float(dt));
	SteeringSystem::update(scene, frame, float(dt));
#if USE_PHYSICS_3D
	ArenaCombatSystem::prepare(scene, float(dt));
#endif
	for (const auto& object : scene.getObjects()) {
		if (object->isAlive() && object->getIsActive()) {
			if (auto component = object->getComponent<BehaviorTreeComponent>()) {
				component->update(scene, dt, frame.query);
			}
		}
	}
#if USE_PHYSICS_3D
	ArenaCombatSystem::resolve(scene);
#endif
}
}
