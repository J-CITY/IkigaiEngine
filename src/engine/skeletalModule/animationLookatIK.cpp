#include "animationLookatIK.h"
#include "poseIK.h"

namespace IKIGAI::SKELETON {
AnimLookAtIK::AnimLookAtIK(Skeleton* skeleton)
	: mSkeleton(skeleton) { }
AnimLookAtIK::~AnimLookAtIK() = default;

PoseTransforms* AnimLookAtIK::lookAt(
	PoseTransforms* input, PoseTransforms* inputLocal, const MATH::Vector3f& target, float maxAngle, const std::string& joint) {
	if (!mSkeleton || !input || !inputLocal) {
		return nullptr;
	}
	const int index = mSkeleton->findJointIndex(joint);
	if (index < 0) {
		return nullptr;
	}
	IK::Goal goal {};
	goal.solver = IK::Solver::LookAt;
	goal.target = target;
	goal.maxAngle = maxAngle;
	mTransforms = *inputLocal;
	IK::solve(*mSkeleton, std::span(&index, 1), goal, mTransforms, *input, nullptr);
	return input;
}
}
