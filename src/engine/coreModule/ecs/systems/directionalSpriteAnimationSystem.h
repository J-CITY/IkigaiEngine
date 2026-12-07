#pragma once
#include "ecsModule/systemManager.h"
namespace IKIGAI::ECS {
class DirectionalSpriteAnimationSystem : public System {
public:
	DirectionalSpriteAnimationSystem();
	void onUpdate(World& world, CommandBuffer&, std::chrono::duration<double> dt) override;
};
}
