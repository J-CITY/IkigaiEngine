#pragma once

#include "skeleton.h"

namespace IKIGAI::SKELETON {
class AnimLocalTransform {
public:
	AnimLocalTransform(const Skeleton* skeleton);
	~AnimLocalTransform();
	PoseTransforms* generateTransforms(Pose* pose);

private:
	MATH::Matrix4f transformFromKeyframe(const Keyframe& keyframe);

private:
	const Skeleton* mSkeleton;
	PoseTransforms mTransforms;
};

class AnimGlobalTransform {
public:
	AnimGlobalTransform(const Skeleton* skeleton);
	~AnimGlobalTransform();
	PoseTransforms* generateTransforms(PoseTransforms* localTransforms);

private:
	const Skeleton* mSkeleton;
	PoseTransforms mTransforms;
};
}
