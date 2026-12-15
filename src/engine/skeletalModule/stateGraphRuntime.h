#pragma once
#include "animationBlend.h"
#include "animationInstance.h"
#include "stateGraphIr.h"
#include "utilsModule/environment.h"
#include <map>
#include <string_view>
#include <vector>

namespace IKIGAI::SKELETON {
struct StateGraphParameter {
	std::string name;
	UTILS::VarValue defaultValue;
	bool trigger = false;
};

// Immutable, validated and preloaded. Instances own all clocks and samplers.
struct StateGraphDefinition {
	DATA::Symbols symbols;
	std::vector<DATA::Expression> expressions;
	struct Binding {
		size_t slot;
		DATA::Expression expression;
		float response;
	};
	std::vector<Binding> bindings;
	size_t parameterCount = 0, builtinStart = 0;
	std::vector<StateGraphParameter> parameters;
	StateGraphIR ir;
	std::shared_ptr<Skeleton> skeleton;
	std::map<std::string, std::shared_ptr<Animation>> clips;
	std::vector<std::string> dependencies;
};

class StateGraphRuntime : public DATA::StateMachineInstance {
public:
	StateGraphRuntime(std::shared_ptr<const StateGraphDefinition>, std::shared_ptr<UTILS::Environment>);
	StateGraphRuntime(const StateGraphRuntime&);
	bool update(float dt, bool updatePose = true);
	size_t curveSlot(std::string_view name) const;
	float curve(size_t slot) const;
	float clockTime() const {
		return mClockTime;
	}
	Pose* getPose() {
		return &mOutput;
	}
	const RootMotionSample& rootMotion() const {
		return mRootMotion;
	}
	std::vector<AnimationEventDispatch> consumeAnimationEvents();
	const std::string& state() const {
		return mState;
	}
	const std::string& previousState() const {
		return mPreviousState;
	}
	const std::string& lastTransitionText() const {
		return mLastTransition;
	}
	const std::map<std::string, float>& syncPhases() const {
		return mPhases;
	}
	float stateTime() const {
		return mTime;
	}
	float blendWeight() const {
		return mBlendDuration > 0 ? std::min(1.f, mBlendTime / mBlendDuration) : 1.f;
	}
	const std::vector<StateGraphParameter>& parameters() const {
		return mDefinition->parameters;
	}
	const StateGraphIR& ir() const {
		return mDefinition->ir;
	}
	const CompiledState& activeState() const {
		return mDefinition->ir.states.at(mStateIndex);
	}
	std::shared_ptr<UTILS::Environment> environment() const {
		return mEnvironment;
	}
	void reset();
	void setPoseOffset(MATH::Vector3f offset) {
		mPoseOffset = offset;
	}
	bool replace(std::shared_ptr<const StateGraphDefinition>, std::string& error);
	float evaluateProgram(uint16_t program) const;

private:
	const CompiledState& stateResource() const;
	void enter(size_t stateIndex, float blend);
	Pose sampleNode(uint16_t nodeIndex, float time, float dt);
	float sampleTime(uint16_t clipIndex, float time) const;
	void updateBindings(float dt);
	void dispatchClockEvents(double previousTime, double currentTime);
	void cancelIntervals();
	void sampleCurves(float seconds);
	void applyRootMotionExtraction(Pose& pose);
	void applyLayerStack(Pose& pose, float time, float dt);
	Pose sampleCurrentPose(float dt);
	void startInertialization();
	void applyInertialization(Pose& pose, float dt, bool entering);
	std::shared_ptr<const StateGraphDefinition> mDefinition;
	std::shared_ptr<UTILS::Environment> mEnvironment;
	std::map<std::string, std::shared_ptr<AnimSample>> mSamples;
	std::map<std::string, float> mPhases;
	std::map<std::string, float> mSmoothedBindings;
	std::vector<DATA::Value> mExpressionValues;
	std::vector<size_t> mParameterSlots;
	DATA::Value readExpressionSlot(size_t) const;
	std::map<std::string, std::pair<float, float>> mSavedTimes;
	float mPlaybackTime = 0;
	float mPreviousPlaybackTime = 0;
	size_t mStateIndex = 0;
	float mExternalTime = 0;
	float mClockTime = 0.f;
	bool mClockStart = true;
	std::vector<AnimationEventDispatch> mActiveIntervals {};
	Keyframe mBindRootPose {};
	Keyframe mLastRootPose {};
	bool mHasBindRoot = false;
	RootMotionSample mRootMotion {};
	std::vector<AnimationEventDispatch> mPendingEvents;
	bool mSnapshotBlend = false;
	Pose mOutput {};
	Pose mPreviousPose {};
	Pose mLayerScratch {};
	struct InertialJoint {
		Keyframe history {};
		MATH::Vector3f displacement {};
		MATH::Vector3f velocity {};
		MATH::Vector3f angle {};
		MATH::Vector3f angularVelocity {};
		MATH::Vector3f scale {};
		MATH::Vector3f scaleVelocity {};
	};
	std::vector<InertialJoint> mInertia {};
	float mPoseElapsed = 0.f;
	float mLastSampleDuration = 0.f;
	std::string mLastTransition;
	MATH::Vector3f mPoseOffset {};
	AnimBlend mBlend;
};
}
