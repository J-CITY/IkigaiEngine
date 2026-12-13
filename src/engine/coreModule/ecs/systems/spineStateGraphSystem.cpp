#include "spineStateGraphSystem.h"
#include "coreModule/gui/components/spriteComponent.h"
#include "sceneModule/scene.h"

namespace IKIGAI::ECS {
void SpineStateGraphSystem::update(SCENE_SYSTEM::Scene& scene, float dt) {
	for (auto& object : scene.getObjects()) {
		if (!object->getIsActive()) {
			continue;
		}
		if (auto component = object->getComponent<SpineComponent>()) {
			component->updateGraph(dt);
		}
	}
}
}
