#if USE_AI
#include "navigationSystem.h"
#include "coreModule/ecs/components/navMeshComponent.h"
#include "coreModule/ecs/components/navObstacleComponent.h"
#include "sceneModule/scene.h"
namespace IKIGAI::ECS {
NavigationFrame NavigationSystem::update(SCENE_SYSTEM::Scene& scene) {
	NavigationFrame frame;
	NavMeshComponent* surface = nullptr;
	for (const auto& object : scene.getObjects()) {
		if (!object->isAlive() || !object->getIsActive() || !object->tryGetTransform()) {
			continue;
		}
		if (auto obstacle = object->getComponent<NavObstacleComponent>()) {
			const auto bounds = obstacle->bounds(object->tryGetTransform()->getWorldMatrix());
			if (obstacle->settings().BlocksPath) {
				frame.blockers.push_back(bounds);
			}
			if (obstacle->settings().BlocksSight) {
				frame.occluders.push_back(bounds);
			}
		}
		if (auto nav = object->getComponent<NavMeshComponent>()) {
			if (surface) {
				throw std::runtime_error("Only one active NavMeshComponent is supported per scene");
			}
			surface = nav.get();
		}
	}
	if (surface) {
		surface->synchronize(surface->obj.get().tryGetTransform()->getWorldMatrix(), frame.blockers);
		frame.query = surface->query();
	}
	return frame;
}
}
#endif
