#pragma once
#include "ecsModule/systemManager.h"
namespace IKIGAI::ECS {
class GuiBindingSystem : public System {
public:
	GuiBindingSystem();
	void onUpdate(World& world, CommandBuffer& commands, std::chrono::duration<double> elapsed) override;
};
}
