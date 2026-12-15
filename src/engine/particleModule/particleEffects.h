#pragma once
#include "mathModule/math.h"
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace IKIGAI::PARTICLES {
enum class CollisionSource { Plane, Heightfield };
enum class CollisionResponse { Bounce, Kill };
enum class FieldType { Vortex, Curl, Grid };

struct SurfacePoint {
	float height = 0;
	MATH::Vector3f normal = { 0, 1, 0 };
};
// Borrowed for a single update. Queries must be safe to call from particle jobs.
struct ParticleEnvironment {
	MATH::Vector3f wind = {};
	std::optional<MATH::Vector3f> camera = {};
	std::function<std::optional<SurfacePoint>(MATH::Vector3f)> surface = {};
};

struct ParticleEffects {
	bool collision = false;
	CollisionSource collisionSource = CollisionSource::Plane;
	CollisionResponse collisionResponse = CollisionResponse::Bounce;
	float planeHeight = 0;
	float radius = 0;
	float restitution = .4f;
	float friction = .25f;
	uint32_t maxBounces = 3;
	float killBelowSpeed = 0;
	bool wind = false;
	float windStrength = 1;
	bool vortex = false;
	float vortexStrength = 1;
	bool attraction = false;
	float attractionStrength = 1;
	bool turbulence = false;
	float turbulenceStrength = 1;
	float frequency = 1;
	MATH::Vector3f center = {};
	bool vectorField = false;
	float fieldStrength = 1;
	float fieldSize = 10;
	uint32_t fieldResolution = 16;
	bool fieldRepeat = false;
	bool followFlow = false;
	std::vector<MATH::Vector3f> grid = {};
	bool distanceEmission = false;
	float ratePerMeter = 1;
	float prewarm = 0;
	uint32_t particleBudget = 0;
	float lodStart = 0;
	float lodEnd = 0;
	bool hasForces() const;
	void bake(FieldType type);
	MATH::Vector3f acceleration(MATH::Vector3f position, MATH::Vector3f velocity, MATH::Vector3f windVelocity, float time, bool planar) const;
};
}
