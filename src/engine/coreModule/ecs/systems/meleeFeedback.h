#pragma once
#if USE_PHYSICS_3D
#include "mathModule/math.h"
#include <memory>

namespace IKIGAI::ECS {
enum class MeleeCue { Swing, Flesh, Clash, Parry, Disarm, Crack, Break, Shove, Saw, Pickup };

struct MeleeFeedback {
	void play(MeleeCue cue, MATH::Vector3f point, float strength, bool metal);
	void advance(float dt);

private:
	struct Bank;
	std::shared_ptr<Bank> mBank {};
};
}
#endif
