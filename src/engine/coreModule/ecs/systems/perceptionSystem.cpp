#if USE_AI
#include "perceptionSystem.h"
#include "coreModule/ecs/components/characterMotorComponent.h"
#include "coreModule/ecs/components/perceptionComponent.h"
#include "coreModule/ecs/components/stimulusComponent.h"
#include "sceneModule/scene.h"
namespace IKIGAI::ECS {
void PerceptionSystem::update(SCENE_SYSTEM::Scene& scene, const NavigationFrame& frame, float dt) {
	std::vector<AI::Stimulus> targets;
	std::vector<Object*> observers;
	for (const auto& object : scene.getObjects()) {
		if (!object->isAlive() || !object->getIsActive() || !object->tryGetTransform()) {
			continue;
		}
		if (object->getComponent<PerceptionComponent>()) {
			observers.push_back(object.get());
		}
		if (auto source = object->getComponent<StimulusComponent>()) {
			auto& s = source->settings();
			auto p = object->tryGetTransform()->getWorldPosition();
			targets.push_back({ object->getIDInt(), s.Team, p, p + AI::Point { 0, s.Height, 0 }, source->sample(dt), s.Visible });
		}
	}
	for (auto* observer : observers) {
		auto sensor = observer->getComponent<PerceptionComponent>();
		const auto& s = sensor->settings();
		auto* transform = observer->tryGetTransform();
		auto forward = transform->getWorldForward();
#if USE_PHYSICS_3D
		if (auto motor = observer->getComponent<CharacterMotorComponent>(); motor && motor->initialized) {
			float yaw = motor->heading * (MATH::PI / 180.f);
			forward = { std::sin(yaw), 0, std::cos(yaw) };
		}
#endif
		sensor->contact = AI::perceive({ s.Range, s.Fov, s.Hearing, s.Memory, s.Team, observer->getIDInt() },
			transform->getWorldPosition() + AI::Point { 0, s.EyeHeight, 0 }, forward, targets, frame.occluders, sensor->contact, dt);
	}
}
}
#endif
