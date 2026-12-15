#include "skeletalStateGraph.h"

#include <iostream>
#include <stdexcept>

namespace IKIGAI::SKELETON {

SkeletalStateGraphInstance::SkeletalStateGraphInstance(
	std::shared_ptr<Skeleton> skeleton, std::shared_ptr<SkeletalStateGraph> graph, std::shared_ptr<UTILS::Environment> env)
	: mSkeleton(skeleton)
	, mGraph(graph)
	, mEnvironment(env) {
	if (!mGraph || !mGraph->definition || !mEnvironment) {
		throw std::runtime_error("State graph instance requires a compiled definition and environment");
	}
	const auto& expected = mGraph->definition->skeleton;
	if (!mSkeleton || !expected || mSkeleton->getNumJolts() != expected->getNumJolts()) {
		throw std::runtime_error("State graph skeleton differs from visual skeleton");
	}
	if (mSkeleton->joints().size() != expected->joints().size()) {
		throw std::runtime_error("State graph joint layout differs from visual skeleton");
	}
	for (size_t i = 0; i < mSkeleton->joints().size(); ++i) {
		if (mSkeleton->joints()[i].name != expected->joints()[i].name || mSkeleton->joints()[i].parentIndex != expected->joints()[i].parentIndex) {
			throw std::runtime_error("State graph joint layout differs from visual skeleton");
		}
	}
	mRuntime = std::make_unique<StateGraphRuntime>(mGraph->definition, mEnvironment);
	mRevision = mGraph->revision;
}

SkeletalStateGraphInstance::~SkeletalStateGraphInstance() = default;

void SkeletalStateGraphInstance::update(float dt) {
	update(dt, true);
}

bool SkeletalStateGraphInstance::update(float dt, bool updatePose) {
	if (mReloadPolicy == ReloadPolicy::Automatic && mRevision != mGraph->revision && !mRuntime->activeState().lockTransitions) {
		std::string error;
		if (!mRuntime->replace(mGraph->definition, error)) {
			std::cerr << "State graph reload rejected: " << error << std::endl;
		}
		mRevision = mGraph->revision;
	}
	if (!mRuntime->update(dt, updatePose)) {
		return false;
	}
	mHasEditedPose = false;
	return true;
}

Pose* SkeletalStateGraphInstance::getPose() {
	return mHasEditedPose ? mEditedPose.get() : mRuntime->getPose();
}

Pose& SkeletalStateGraphInstance::editablePose() {
	// Procedural offsets belong to the presented frame, not the next transition's source pose.
	if (!mHasEditedPose) {
		if (!mEditedPose) {
			mEditedPose = std::make_unique<Pose>(*mRuntime->getPose());
		}
		else {
			*mEditedPose = *mRuntime->getPose();
		}
		mHasEditedPose = true;
	}
	return *mEditedPose;
}

std::unique_ptr<IAnimationPlayable> SkeletalStateGraphInstance::clone() const {
	auto env = std::make_shared<UTILS::Environment>(mEnvironment->snapshot());
	auto copy = std::make_unique<SkeletalStateGraphInstance>(mSkeleton, mGraph, env);
	copy->mReloadPolicy = mReloadPolicy;
	copy->mRevision = mRevision;
	copy->mRuntime = std::make_unique<StateGraphRuntime>(*mRuntime);
	if (mHasEditedPose) {
		copy->editablePose() = *mEditedPose;
	}
	copy->mEnvironment = copy->mRuntime->environment();
	return copy;
}
}
