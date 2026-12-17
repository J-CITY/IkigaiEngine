#include "propertyAnimationSystem.h"

#include "coreModule/ecs/components/propertyAnimationComponent.h"
#include "coreModule/ecs/object.h"
#include "ecsModule/world.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/sceneSystem.h"

using namespace IKIGAI;
using namespace IKIGAI::ECS;

PropertyAnimationSystem::PropertyAnimationSystem() {
	mName = "PropertyAnimationSystem";
	setPhases({ SystemPhase::Update });
	mPriority = 15;
	// Animation bindings can invoke setters on arbitrary components.
	mExclusiveBatch = true;
	auto cm = RESOURCES::ServiceManager::Get<ECS::World>().getComponentManager();
	mWrites.insert(cm->getComponentType<PropertyAnimationComponent>());
}

void PropertyAnimationSystem::onPhase(
	SystemPhase phase, World& world, CommandBuffer&, std::chrono::duration<double> dt, const SystemPhaseContext* context) {
	if (phase != SystemPhase::Update) {
		return;
	}
	const auto* frame = dynamic_cast<const SCENE_SYSTEM::ScenePhaseContext*>(context);
	for (auto& component : world.getComponentManager()->getComponentsArray<PropertyAnimationComponent>()) {
		if ((!frame || component.obj->getScene() == &frame->scene) && component.obj->getIsActive()) {
			component.advance(static_cast<float>(dt.count()));
		}
	}
}

void PropertyAnimationSystem::onUpdate(ECS::World& world, ECS::CommandBuffer& cb, std::chrono::duration<double> dt) {
	onPhase(SystemPhase::Update, world, cb, dt, nullptr);
}
