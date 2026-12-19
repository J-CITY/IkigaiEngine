#pragma once
#include "mathModule/math.h"
#include <algorithm>
#include <cmath>

namespace IKIGAI::PHYSICS::CHARACTER {
// Free motion only. Collision queries and the committed position belong to Motor.
inline void approachVelocity(MATH::Vector3f& velocity, const MATH::Vector3f& wish, bool grounded, float dt) {
	const float gain = std::min(1.f, (grounded ? 18.f : 5.f) * dt);
	velocity.x += (wish.x - velocity.x) * gain;
	velocity.z += (wish.z - velocity.z) * gain;
}
inline float headingChange(float heading, float target, const MATH::Vector3f& velocity, float dt) {
	if (velocity.x * velocity.x + velocity.z * velocity.z <= .15f * .15f) {
		return 0.f;
	}
	return std::remainder(target - heading, 360.f) * (1.f - std::exp(-14.f * dt));
}
}
