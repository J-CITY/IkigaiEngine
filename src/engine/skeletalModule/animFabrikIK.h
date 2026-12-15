#pragma once

#include "skeleton.h"

#define MAXIKCHAINSIZE 8

namespace IKIGAI::SKELETON {
class AnimFabrikIK {
public:
	AnimFabrikIK(Skeleton* skeleton);
	~AnimFabrikIK();

	PoseTransforms* solve(MATH::Matrix4f model, PoseTransforms* localTransforms, PoseTransforms* globalTransforms, const MATH::Vector3f& endEffector,
		const std::string& startBone, const std::string& endBone);
	uint32_t getNumIterations() const {
		return mIterations;
	}
	void setIterations(uint32_t itr) {
		mIterations = itr;
	}

private:
	uint32_t mIterations = 16;
	Skeleton* mSkeleton;
	PoseTransforms mTransforms;
};
}
