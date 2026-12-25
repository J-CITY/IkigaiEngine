#include "skeletalStateGraphSystem.h"
#include "coreModule/ecs/components/cameraComponent.h"
#if USE_IKIGAI_SCRIPT
#include "coreModule/ecs/components/ikigaiScriptComponent.h"
#endif
#include "coreModule/ecs/components/skeletalStateGraphComponent.h"
#include "coreModule/testHooks.h"
#if USE_LUA
#include "scriptSystem.h"
#endif
#include "sceneModule/scene.h"
#include <algorithm>

namespace IKIGAI::ECS {
void SkeletalStateGraphSystem::dispatch(Object& source, std::vector<SKELETON::AnimationEventDispatch> events) {
	if (events.empty()) {
		return;
	}
	auto owner = source.shared_from_this();
	for (auto& marker : events) {
		if (!owner->isAlive() || !owner->getIsActive()) {
			break;
		}
		const AnimationEvent event { owner->getID(), std::move(marker) };
		if (TESTHOOK::animationEvent) {
			TESTHOOK::animationEvent(event.marker.clip, event.marker.name, event.marker.timeSeconds);
		}
		owner->getWorld().getComponentManager()->getEventManager().emit(event);
		if (!owner->isAlive() || !owner->getIsActive()) {
			break;
		}
#if USE_LUA
		if (auto script = owner->getComponent<ScriptComponent>()) {
			const auto& data = event.marker;
			ScriptSystem::luaCall(
				*script, "OnAnimationEvent", data.name, data.clip, data.timeSeconds, static_cast<int>(data.phase), data.value, data.text);
		}
#endif
#if USE_IKIGAI_SCRIPT
		if (owner->isAlive() && owner->getIsActive()) {
			if (auto script = owner->getComponent<IkigaiScriptComponent>()) {
				const auto& data = event.marker;
				script->onAnimationEvent(data.name, data.clip, data.timeSeconds, static_cast<int>(data.phase), data.value, data.text);
			}
		}
#endif
	}
}

void SkeletalStateGraphSystem::update(SCENE_SYSTEM::Scene& scene, float dt) {
	struct Scheduled {
		UTILS::WeakPtr<SkeletalStateGraphComponent> component;
		bool evaluate = false;
		float overdue = 0.f;
	};
	std::vector<Scheduled> schedule;
	std::map<const SKELETON::StateGraphIR*, std::vector<size_t>> due;
	std::optional<MATH::Vector3f> view;
	bool cameraChecked = false;
	for (const auto& object : scene.getObjects()) {
		if (!object->getIsActive()) {
			continue;
		}
		auto component = object->getComponent<SkeletalStateGraphComponent>();
		if (!component) {
			continue;
		}
		auto& job = schedule.emplace_back(Scheduled { component, true });
		if (component->paused) {
			continue;
		}
		component->poseElapsed += dt;
		component->poseInterval = 0.f;
		if (!component->instance) {
			continue;
		}
		const auto& graph = component->instance->runtime()->ir();
		if (!graph.poseLods.empty()) {
			if (!cameraChecked) {
				if (const auto camera = scene.findMainCamera()) {
					if (const auto transform = camera->obj->tryGetTransform()) {
						view = transform->getWorldPosition();
					}
				}
				cameraChecked = true;
			}
			if (const auto transform = object->tryGetTransform(); view && transform) {
				const auto distanceSquared = (transform->getWorldPosition() - *view).squareMagnitude();
				for (const auto& level : graph.poseLods) {
					if (distanceSquared < level.distanceSquared) {
						break;
					}
					component->poseInterval = level.interval;
				}
			}
		}
		job.overdue = component->poseElapsed - component->poseInterval;
		job.evaluate = job.overdue >= -1e-6f;
		if (graph.poseBudget && job.evaluate) {
			due[&graph].push_back(schedule.size() - 1);
		}
	}
	// Rank overdue samples rather than object IDs. A postponed character gains priority on the next fixed tick.
	for (auto& [graph, jobs] : due) {
		if (jobs.size() <= graph->poseBudget) {
			continue;
		}
		std::stable_sort(jobs.begin(), jobs.end(), [&](auto a, auto b) { return schedule[a].overdue > schedule[b].overdue; });
		for (size_t index = graph->poseBudget; index < jobs.size(); ++index) {
			schedule[jobs[index]].evaluate = false;
		}
	}
	// Finish all graph updates before invoking game callbacks, which can remove components or objects.
	for (auto& job : schedule) {
		if (job.component) {
			job.component->update(scene, dt, job.evaluate);
		}
	}
	for (auto& job : schedule) {
		if (job.component && job.component->instance) {
			dispatch(job.component->obj.get(), job.component->instance->consumeAnimationEvents());
		}
	}
}
}
