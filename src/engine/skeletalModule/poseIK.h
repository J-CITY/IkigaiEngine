#pragma once

#include "skeleton.h"
#include <optional>
#include <span>

namespace IKIGAI::SKELETON::IK {
enum class Solver { TwoBone, Fabrik, LookAt };

// All positions are in model space. Axis is local to the aiming joint.
struct Goal {
	Solver solver = Solver::TwoBone;
	MATH::Vector3f target {};
	std::optional<MATH::Vector3f> pole {};
	MATH::Vector3f axis { 0, 0, 1 };
	float weight = 1.f;
	float maxAngle = 180.f;
	uint32_t iterations = 16;
	bool preserveTipRotation = false;
};

// Parent-before-child layout is required by the engine's global pose evaluation.
std::vector<int> resolveChain(const Skeleton& skeleton, int start, int tip);
void warpOrientation(const Skeleton& skeleton, Pose& pose, std::span<const int> pelvisToSpine, float yawDegrees);
MATH::Vector3f warpStride(MATH::Vector3f hip, MATH::Vector3f foot, MATH::Vector3f forward, float scale);
void solve(const Skeleton& skeleton, std::span<const int> chain, const Goal& goal, PoseTransforms& local, PoseTransforms& global, Pose* pose);
}
