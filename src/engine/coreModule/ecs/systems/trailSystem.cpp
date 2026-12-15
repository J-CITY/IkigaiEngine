#include "trailSystem.h"
#include "coreModule/ecs/components/trailComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "sceneModule/scene.h"
#include <cmath>

namespace IKIGAI::ECS {
void TrailSystem::update(SCENE_SYSTEM::Scene& scene, double dt) {
	if (!std::isfinite(dt) || dt <= 0) {
		return;
	}
	scene.getWorld().getComponentManager()->forEach<TrailComponent>([&](Entity, TrailComponent& trail) {
		if (!trail.isEnabled() || !scene.getObjectIndex(trail.obj.get())) {
			return;
		}
		const auto* transform = trail.obj->tryGetTransform();
		if (!trail.obj->getIsActive() || !transform) {
			trail.clear();
			return;
		}
		const auto position = transform->getWorldPosition();
		if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)) {
			trail.clear();
			return;
		}
		const auto& settings = trail.settings();
		auto& samples = trail.mSamples;
		trail.mClock += dt;
		// Keep the rendered head attached without accumulating a point on every tiny movement.
		if (trail.mProvisionalHead) {
			samples.pop_back();
			trail.mProvisionalHead = false;
		}
		while (!samples.empty() && trail.mClock - samples.front().timestamp >= settings.Lifetime) {
			samples.pop_front();
		}
		if (!samples.empty()) {
			const auto distance = MATH::Vector3f::Length(position - samples.back().position);
			if (distance < 1e-6f) {
				samples.back().timestamp = trail.mClock;
				return;
			}
			trail.mProvisionalHead = distance < settings.MinDistance;
		}
		samples.push_back({ position, trail.mClock });
		if (samples.size() > settings.MaxPoints) {
			samples.pop_front();
		}
	});
}
}
