#pragma once
#include "mathModule/math.h"
#include <span>
#include <vector>

namespace IKIGAI::HAIR {
using Vec = MATH::Vector3f;

struct Capsule {
	Vec start = {};
	Vec end = {};
	float radius = 0.f;
};

struct Particle {
	Vec position = {};
	Vec velocity = {};
	Vec previous = {};
	Vec bendLambda = {};
	Vec shapeLambda = {};
	float lengthLambda = 0.f;
	float inverseMass = 1.f;
};

struct Guide {
	std::vector<Vec> rest = {};
	std::vector<Particle> particles = {};
	Vec widthAxis = {};
	bool initialized = false;
};

struct Parameters {
	Vec acceleration = { 0, -9.81f, 0 };
	Vec wind = {};
	float drag = 3.f;
	float shapeCompliance = .008f;
	float bendCompliance = .001f;
	float radius = .005f;
	float resetDistance = 1.f;
	unsigned iterations = 6;
};

void step(Guide& guide, const Parameters& parameters, std::span<const Capsule> colliders, float dt);
}
