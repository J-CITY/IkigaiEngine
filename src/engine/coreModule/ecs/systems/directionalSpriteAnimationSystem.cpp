#include "directionalSpriteAnimationSystem.h"
#include "coreModule/ecs/components/directionalSpriteAnimationComponent.h"
#include "coreModule/ecs/components/directionalSpriteComponent.h"
#include "coreModule/ecs/object.h"
#include "ecsModule/world.h"
#include "resourceModule/serviceManager.h"
namespace IKIGAI::ECS {
DirectionalSpriteAnimationSystem::DirectionalSpriteAnimationSystem() {
	mName = "DirectionalSpriteAnimationSystem";
	setPhases({ SystemPhase::Update });
	mPriority = 15;
	auto cm = RESOURCES::ServiceManager::Get<World>().getComponentManager();
	mReads.insert(cm->getComponentType<DirectionalSpriteComponent>());
	mWrites.insert(cm->getComponentType<DirectionalSpriteAnimationComponent>());
}
void DirectionalSpriteAnimationSystem::onUpdate(World& world, CommandBuffer&, std::chrono::duration<double> dt) {
	for (auto& animation : world.getComponentManager()->getComponentsArray<DirectionalSpriteAnimationComponent>()) {
		if (animation.obj->getIsActive()) {
			animation.advance(dt.count());
		}
	}
}
}
