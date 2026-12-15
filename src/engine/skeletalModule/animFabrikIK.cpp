#include "animFabrikIK.h"
#include "poseIK.h"

namespace IKIGAI::SKELETON {
AnimFabrikIK::AnimFabrikIK(Skeleton* skeleton)
	: mSkeleton(skeleton) { }
AnimFabrikIK::~AnimFabrikIK() = default;

PoseTransforms* AnimFabrikIK::solve(MATH::Matrix4f model, PoseTransforms* localTransforms, PoseTransforms* globalTransforms,
	const MATH::Vector3f& endEffector, const std::string& startBone, const std::string& endBone) {
	if (!mSkeleton || !localTransforms || !globalTransforms || MATH::Matrix4f::Determinant(model) == 0.f) {
		return globalTransforms;
	}
	const auto chain = IK::resolveChain(*mSkeleton, mSkeleton->findJointIndex(startBone), mSkeleton->findJointIndex(endBone));
	if (chain.size() < 2 || !mIterations) {
		return globalTransforms;
	}
	IK::Goal goal {};
	goal.solver = IK::Solver::Fabrik;
	goal.target = MATH::Matrix4f::Inverse(model) * endEffector;
	goal.iterations = mIterations;
	PoseTransforms local = *localTransforms;
	mTransforms = *globalTransforms;
	IK::solve(*mSkeleton, chain, goal, local, mTransforms, nullptr);
	return &mTransforms;
}
}
