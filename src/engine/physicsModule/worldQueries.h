#pragma once
#include "physicWorld.h"

namespace IKIGAI::PHYSICS::QUERY {
struct Hit {
	Id body = 0;
	float fraction = 1;
	float distance = 0;
	Vec3 point {};
	Vec3 normal { 0, 1, 0 };
	explicit operator bool() const {
		return body != 0;
	}
};
struct Filter {
	std::uint32_t layer = 1;
	std::uint32_t mask = ~0u;
	Id ignore = 0;
	bool staticsOnly = true;
	bool includeTriggers = false;
	bool accepts(const Body& b) const {
		return (includeTriggers || !b.isTrigger) && b.id != ignore && (!staticsOnly || b.type == BodyType::Static) && (b.layer & mask)
			&& (layer & b.mask);
	}
};
// Sweep a sphere by its centre; distance is centre travel and point lies on the collider.
// minSupportDot filters normals relative to the direction opposite displacement.
Hit sphereSweep(const PhysicWorld& world, Vec3 centre, float radius, Vec3 delta, Filter filter = {}, float minSupportDot = -1.f);
// Return the first solid along the finite displacement.
Hit raycast(const PhysicWorld& world, Vec3 origin, Vec3 delta, Filter filter = {});
}
