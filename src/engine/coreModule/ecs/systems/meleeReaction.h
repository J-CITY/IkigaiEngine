#pragma once
#if USE_PHYSICS_3D
#include "mathModule/math.h"
#include <cstddef>

namespace IKIGAI::SKELETON {
enum class HitZone;
}
namespace IKIGAI::ECS {
struct MeleeImpact;
class RagdollComponent;

// Per-target state, independent of the per-contact damage cooldown.
class MeleeReaction {
public:
	static float damageScale(SKELETON::HitZone zone);
	void advance(RagdollComponent& ragdoll, float dt);
	void shove(RagdollComponent& ragdoll, MATH::Vector3f direction, float strength, bool sprinting);
	void apply(RagdollComponent& ragdoll, std::size_t segment, MATH::Vector3f point, const MeleeImpact& impact);

private:
	void stagger(RagdollComponent& ragdoll, MATH::Vector3f impulse, float load);
	float mStagger = 0.f;
	float mRecoveryDelay = 0.f;
	float mShoveCooldown = 0.f;
	float mFallDelay = 0.f;
	MATH::Vector3f mFallImpulse {};
};
}
#endif
