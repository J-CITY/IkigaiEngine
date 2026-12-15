#include "triggerSystem.h"
#if USE_PHYSICS_2D || USE_PHYSICS_3D
#include "coreModule/ecs/components/characterMotorComponent.h"
#include "coreModule/ecs/components/ikigaiScriptComponent.h"
#include "coreModule/ecs/components/logicComponent.h"
#include "coreModule/ecs/components/physics2dComponent.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/systems/ragdollSystem.h"
#include "coreModule/ecs/systems/scriptSystem.h"
#include "sceneModule/scene.h"

namespace IKIGAI::ECS {
using PHYSICS_COMMON::TriggerPhase;
void TriggerSystem::notify(Owner owner, int other, TriggerPhase phase) {
	auto object = owner.object.lock();
	if (!object || !object->isAlive() || !object->getIsActive()) {
		return;
	}
	if (auto logic = object->getComponent<LogicComponent>()) {
		auto callback = phase == TriggerPhase::Enter ? logic->_onTriggerEnter
			: phase == TriggerPhase::Stay			 ? logic->_onTriggerStay
													 : logic->_onTriggerExit;
		if (callback) {
			callback(other);
		}
	}
#if USE_LUA || USE_IKIGAI_SCRIPT
	const char* method = phase == TriggerPhase::Enter ? "OnTriggerEnter" : phase == TriggerPhase::Stay ? "OnTriggerStay" : "OnTriggerExit";
#endif
#if USE_LUA
	if (object->isAlive()) {
		if (auto script = object->getComponent<ScriptComponent>()) {
			ScriptSystem::luaCall(*script, method, other);
		}
	}
#endif
#if USE_IKIGAI_SCRIPT
	if (object->isAlive()) {
		if (auto script = object->getComponent<IkigaiScriptComponent>()) {
			script->onTrigger(method, other);
		}
	}
#endif
}
template <class Component> void TriggerSystem::deliver(SCENE_SYSTEM::Scene& scene, std::span<const PHYSICS_COMMON::TriggerEvent> events) {

	// Keep IDs across removal for Exit. Copy notifications before invoking scripts:
	// a callback can destroy a body or a scene object.
	Owners next;
	for (const auto& object : scene.getObjects()) {
		if (!object->isAlive() || !object->getIsActive()) {
			continue;
		}
		if (auto c = object->getComponent<Component>(); c && c->simulationId()) {
			next.emplace(c->simulationId(), Owner { object, object->getIDInt() });
		}
	}
	auto lookup = [&](auto id) {
		if (auto it = next.find(id); it != next.end()) {
			return it->second;
		}
		return mOwners.contains(id) ? Owner { {}, mOwners.at(id).id } : Owner {};
	};
	const std::vector<PHYSICS_COMMON::TriggerEvent> snapshot(events.begin(), events.end());
	for (auto event : snapshot) {
		const auto a = lookup(event.a);
		const auto b = lookup(event.b);
		notify(a, b.id, event.phase);
		notify(b, a.id, event.phase);
	}
	mOwners = std::move(next);
}
#if USE_PHYSICS_2D
void TriggerSystem::dispatch(SCENE_SYSTEM::Scene& scene, const PHYSICS2D::World& world) {
	if (world.triggerEvents().empty()) {
		mOwners.clear();
		return;
	}
	deliver<Physics2DComponent>(scene, world.triggerEvents());
}
#endif
#if USE_PHYSICS_3D
void TriggerSystem::dispatch(SCENE_SYSTEM::Scene& scene, const PHYSICS::PhysicWorld& world) {
	if (world.triggerEvents().empty() && std::ranges::none_of(world.bodies(), [](const auto& entry) { return entry.second.isTrigger; })) {
		mOwners.clear();
		return;
	}
	deliver<Physics3DComponent>(scene, world.triggerEvents());
}
void TriggerSystem::processMotors(SCENE_SYSTEM::Scene& scene, const PHYSICS::PhysicWorld& world) {
	Owners owners;
	std::vector<const PHYSICS::Body*> sensors;
	for (const auto& [id, body] : world.bodies()) {
		if (body.isTrigger) {
			sensors.push_back(&body);
		}
	}
	if (sensors.empty() && mMotors.active.empty()) {
		return;
	}
	for (const auto& object : scene.getObjects()) {
		if (!object->isAlive() || !object->getIsActive()) {
			continue;
		}
		const auto id = static_cast<PHYSICS_COMMON::Id>(object->getIDInt());
		owners.emplace(id, Owner { object, object->getIDInt() });
	}
	for (auto& [motorId, owner] : owners) {
		const auto object = owner.object.lock();
		auto motor = object->getComponent<CharacterMotorComponent>();
		if (!motor || !motor->initialized || RagdollSystem::controlsMotor(scene, *motor)) {
			continue;
		}
		const auto& capsule = motor->motor.capsule;
		auto start = capsule;
		start.feet = motor->previous;
		auto filter = motor->motor.filter;
		filter.includeTriggers = true;
		filter.staticsOnly = false;
		for (auto sensor : sensors) {
			if (!filter.accepts(*sensor)) {
				continue;
			}
			const auto it = mOwners.find(sensor->id);
			if (it == mOwners.end()) {
				continue;
			}
			const auto key = std::pair { static_cast<PHYSICS_COMMON::Id>(it->second.id), motorId };
			if (PHYSICS::CHARACTER::separation(capsule, *sensor).gap <= 0) {
				mMotors.current.insert(key);
				mMotors.touched.insert(key);
			}
			else if (PHYSICS::CHARACTER::crosses(*sensor, start, capsule.feet - start.feet)) {
				mMotors.touched.insert(key);
			}
		}
	}
	PHYSICS_COMMON::publishTriggers(mMotors, [&](auto a, auto b, TriggerPhase phase) {
		if (owners.contains(a)) {
			notify(owners.at(a), static_cast<int>(b), phase);
		}
		if (owners.contains(b)) {
			notify(owners.at(b), static_cast<int>(a), phase);
		}
	});
}
#endif
}
#endif
