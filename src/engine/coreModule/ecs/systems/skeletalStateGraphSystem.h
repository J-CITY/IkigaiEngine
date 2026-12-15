#pragma once
#include "ecsModule/entityManager.h"
#include "skeletalModule/stateGraphIr.h"

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::ECS {
class Object;
struct AnimationEvent {
	Entity source {};
	SKELETON::AnimationEventDispatch marker {};
};

class SkeletalStateGraphSystem {
public:
	static void update(SCENE_SYSTEM::Scene&, float);
	static void dispatch(Object& source, std::vector<SKELETON::AnimationEventDispatch> events);
};
}
