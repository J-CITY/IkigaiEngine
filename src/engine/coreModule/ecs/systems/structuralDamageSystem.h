#pragma once
#if USE_PHYSICS_3D
#include "ecsModule/entityManager.h"
#include "impactKind.h"
#include "physicsModule/worldQueries.h"
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}

namespace IKIGAI::ECS {
enum class StructuralMaterial { None, Brick, Concrete, Glass };
struct StructuralStrengthDefaults {
	float bullet = .4f;
	float impact = .65f;
	float rocket = .8f;
	template <class C> static void serde(C& context, StructuralStrengthDefaults& value);
};
struct StructuralDamageProfile {
	std::string name {};
	unsigned maximumPerFrame = 1;
	unsigned maximumDepth = 4;
	unsigned maxInFlight = 2;
	unsigned maximumDebris = 72;
	unsigned manualReserve = 0;
	unsigned automaticLevels = 1;
	unsigned physicsSubsteps = 0;
	unsigned prefractureDepth = 0;
	unsigned prefractureMemoryMiB = 24;
	unsigned particlePoolSize = 6;
	unsigned glintPoolSize = 0;
	unsigned rubblePoolSize = 0;
	unsigned dustPoolSize = 0;
	float landingSpeed = 3.f;
	bool stabilizeDebris = false;
	bool debrisSelfCollision = true;
	float minimumVolume = .035f;
	float automaticVolume = .15f;
	float automaticDistance = 50.f;
	StructuralStrengthDefaults strengthDefaults {};
	template <class C> static void serde(C& context, StructuralDamageProfile& value);
};
struct StructuralEffect {
	MATH::Vector3f point {};
	MATH::Vector3f normal {};
	StructuralMaterial material = StructuralMaterial::None;
	float strength = 0;
	bool detached = false;
	bool fragmented = false;
	bool landed = false;
};

// Scene-local orchestration of DestructibleMeshComponent requests. Keep the instance with its scene owner.
class StructuralDamageSystem {
public:
	StructuralDamageSystem();
	~StructuralDamageSystem();
	StructuralDamageSystem(StructuralDamageSystem&&) noexcept;
	StructuralDamageSystem& operator=(StructuralDamageSystem&&) noexcept;
	void bind(SCENE_SYSTEM::Scene& scene, const std::string& settingsPath);
	const StructuralDamageProfile& profile() const;
	void update(SCENE_SYSTEM::Scene& scene);
	StructuralMaterial material(SCENE_SYSTEM::Scene& scene, PHYSICS::Id body) const;
	// A hit with body == 0 may still originate an area effect on a non-structural surface.
	StructuralMaterial apply(SCENE_SYSTEM::Scene& scene, const PHYSICS::QUERY::Hit& hit, MATH::Vector3f direction, ImpactKind kind, float strength);
	void reset(SCENE_SYSTEM::Scene& scene, PHYSICS::Id body = 0);
	void resetLast(SCENE_SYSTEM::Scene& scene);
	void resetPane(SCENE_SYSTEM::Scene& scene, Entity entity);
	std::optional<Entity> lastTarget() const;
	std::vector<StructuralEffect> takeEffects();
	std::size_t looseCount() const;
	std::size_t debrisCount() const;
	const std::string& lastError() const;

private:
	struct State;
	std::unique_ptr<State> mState;
};
}
#endif
