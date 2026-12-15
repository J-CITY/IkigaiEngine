#pragma once
#if USE_PHYSICS_2D || USE_PHYSICS_3D
#include "physicsCommon/trigger.h"
#include <memory>
#include <span>

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::PHYSICS {
class PhysicWorld;
}
namespace IKIGAI::PHYSICS2D {
class World;
}
namespace IKIGAI::ECS {
class Object;
class TriggerSystem {
public:
#if USE_PHYSICS_2D
	void dispatch(SCENE_SYSTEM::Scene& scene, const PHYSICS2D::World& world);
#endif
#if USE_PHYSICS_3D
	void dispatch(SCENE_SYSTEM::Scene& scene, const PHYSICS::PhysicWorld& world);
	void processMotors(SCENE_SYSTEM::Scene& scene, const PHYSICS::PhysicWorld& world);
#endif
private:
	struct Owner {
		std::weak_ptr<Object> object {};
		int id = -1;
	};
	using Owners = std::map<PHYSICS_COMMON::Id, Owner>;
	Owners mOwners {};

	PHYSICS_COMMON::TriggerState mMotors {};
	static void notify(Owner owner, int other, PHYSICS_COMMON::TriggerPhase phase);
	template <class Component> void deliver(SCENE_SYSTEM::Scene& scene, std::span<const PHYSICS_COMMON::TriggerEvent> events);
};
}
#endif
