#include "stateGraphRuntime.h"
#include "characterAnimation.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace IKIGAI::SKELETON {
namespace {
	void require(bool valid, const std::string& message) {
		if (!valid) {
			throw std::runtime_error("State graph: " + message);
		}
	}

	// A shortest-arc rotation vector lets the same decay function operate on position and orientation.
	MATH::Vector3f rotationVector(const MATH::QuaternionF& to, const MATH::QuaternionF& from) {
		const auto q = MATH::QuaternionF::Normalize(to * MATH::QuaternionF::Conjugate(from));
		const auto axis = MATH::Vector3f { q.x, q.y, q.z } * (q.w < 0.f ? -1.f : 1.f);
		const float length = axis.magnitude();
		return axis * (length < 1e-6f ? 2.f : 2.f * std::atan2(length, std::abs(q.w)) / length);
	}

	MATH::QuaternionF fromRotationVector(const MATH::Vector3f& vector) {
		const float length = vector.magnitude();
		const auto axis = vector * (length < 1e-6f ? .5f : std::sin(.5f * length) / length);
		return { axis.x, axis.y, axis.z, std::cos(.5f * length) };
	}
}

StateGraphRuntime::StateGraphRuntime(std::shared_ptr<const StateGraphDefinition> def, std::shared_ptr<UTILS::Environment> env)
	: mDefinition(std::move(def))
	, mEnvironment(std::move(env))
	, mBlend(mDefinition->skeleton) {
	mParameterSlots.reserve(mDefinition->parameters.size());
	for (const auto& parameter : mDefinition->parameters) {
		mEnvironment->declare(parameter.name, parameter.defaultValue, parameter.trigger);
		mParameterSlots.push_back(mEnvironment->slot(parameter.name));
	}
	mExpressionValues.resize(mDefinition->symbols.size(), 0.f);
	if (std::any_of(mDefinition->ir.states.begin(), mDefinition->ir.states.end(), [](const auto& state) { return state.inertialize; })) {
		mInertia.resize(mDefinition->skeleton->getNumJolts());
	}
	for (const auto& clip : mDefinition->ir.clips) {
		auto sample = std::make_shared<AnimSample>(
			mDefinition->skeleton, mDefinition->clips.at(clip.name), mDefinition->ir.sharePoses ? PoseSharing::Immutable : PoseSharing::Disabled);
		sample->setLooping(clip.loop);
		sample->seek(0);
		mSamples[clip.name] = sample;
	}
	enter(mDefinition->ir.initialStateIndex, 0);
	updateBindings(0);
	sampleCurves(sampleTime(activeState().clockClipIndex, mPlaybackTime));
	mOutput = sampleNode(activeState().nodeIndex, mPlaybackTime, 0);
}
StateGraphRuntime::StateGraphRuntime(const StateGraphRuntime& other)
	: DATA::StateMachineInstance(other)
	, mDefinition(other.mDefinition)
	, mEnvironment(std::make_shared<UTILS::Environment>(other.mEnvironment->snapshot()))
	, mPhases(other.mPhases)
	, mSmoothedBindings(other.mSmoothedBindings)
	, mExpressionValues(other.mExpressionValues)
	, mParameterSlots(other.mParameterSlots)
	, mSavedTimes(other.mSavedTimes)
	, mPlaybackTime(other.mPlaybackTime)
	, mPreviousPlaybackTime(other.mPreviousPlaybackTime)
	, mStateIndex(other.mStateIndex)
	, mExternalTime(other.mExternalTime)
	, mClockTime(other.mClockTime)
	, mClockStart(other.mClockStart)
	, mActiveIntervals(other.mActiveIntervals)
	, mBindRootPose(other.mBindRootPose)
	, mLastRootPose(other.mLastRootPose)
	, mHasBindRoot(other.mHasBindRoot)
	, mRootMotion(other.mRootMotion)
	, mPendingEvents(other.mPendingEvents)
	, mSnapshotBlend(other.mSnapshotBlend)
	, mOutput(other.mOutput)
	, mPreviousPose(other.mPreviousPose)
	, mInertia(other.mInertia)
	, mPoseElapsed(other.mPoseElapsed)
	, mLastSampleDuration(other.mLastSampleDuration)
	, mLastTransition(other.mLastTransition)
	, mPoseOffset(other.mPoseOffset)
	, mBlend(other.mDefinition->skeleton) {
	for (const auto& [name, s] : other.mSamples) {
		mSamples[name] = std::shared_ptr<AnimSample>(static_cast<AnimSample*>(s->clone().release()));
	}
}
const CompiledState& StateGraphRuntime::stateResource() const {
	return mDefinition->ir.states.at(mStateIndex);
}
void StateGraphRuntime::reset() {
	for (size_t i = 0; i < mDefinition->parameters.size(); ++i) {
		mEnvironment->set(mParameterSlots[i], mDefinition->parameters[i].defaultValue);
	}
	mPhases.clear();
	mSmoothedBindings.clear();
	mSavedTimes.clear();
	mState.clear();
	mPreviousState.clear();
	mOutput = {};
	mPoseOffset = {};
	mLastTransition.clear();
	mHasBindRoot = false;
	mRootMotion = {};
	mPendingEvents.clear();
	mActiveIntervals.clear();
	mPoseElapsed = 0.f;
	mLastSampleDuration = 0.f;
	std::fill(mExpressionValues.begin(), mExpressionValues.end(), 0.f);
	enter(mDefinition->ir.initialStateIndex, 0);
	update(0);
}
DATA::Value StateGraphRuntime::readExpressionSlot(size_t slot) const {
	if (slot < mDefinition->parameterCount) {
		return std::visit([](auto v) -> DATA::Value { return v; }, mEnvironment->get(mParameterSlots.at(slot)));
	}
	const auto built = slot - mDefinition->builtinStart;
	if (built < 4) {
		const auto& s = activeState();
		const auto& clock = mDefinition->ir.clips[s.clockClipIndex];
		const float duration = mSamples.at(clock.name)->duration();
		switch (built) {
		case 0:
			return mTime;
		case 1:
			return mPlaybackTime / duration;
		case 2:
			return duration;
		case 3:
			return !clock.loop && mPlaybackTime >= duration;
		}
	}
	return mExpressionValues.at(slot);
}
float StateGraphRuntime::evaluateProgram(uint16_t program) const {
	const auto result = mDefinition->expressions.at(program).evaluate([&](size_t slot) { return readExpressionSlot(slot); });
	return std::holds_alternative<bool>(result) ? (std::get<bool>(result) ? 1.f : 0.f) : DATA::number(result);
}
void StateGraphRuntime::enter(size_t stateIndex, float blend) {
	const auto& state = mDefinition->ir.states.at(stateIndex);
	if (stateIndex == mStateIndex && !mState.empty()) {
		return;
	}
	if (!mState.empty()) {
		mSavedTimes[mState] = { mTime, mPlaybackTime };
	}
	mSnapshotBlend = blendWeight() < 1 || mPoseOffset.x != 0 || mPoseOffset.y != 0 || mPoseOffset.z != 0;
	mPreviousPose = mOutput;
	mPreviousState = mState;
	mPreviousTime = mTime;
	mPreviousPlaybackTime = mPlaybackTime;
	mStateIndex = stateIndex;
	mState = state.name;
	mTime = 0;
	mPlaybackTime = 0;
	mBlendTime = 0;
	mBlendDuration = mPreviousState.empty() ? 0 : blend;
	mHasBindRoot = false;
	cancelIntervals();
	mClockStart = true;
	mExternalTime = 0.f;
	if (state.preserveTime && mSavedTimes.contains(mState)) {
		mTime = mSavedTimes[mState].first;
		mPlaybackTime = mSavedTimes[mState].second;
	}
	else if (state.entryTimeProgram) {
		mPlaybackTime = std::max(0.f, evaluateProgram(*state.entryTimeProgram));
	}
}
float StateGraphRuntime::sampleTime(uint16_t clipIndex, float time) const {
	const auto& s = activeState();
	const auto& clipMeta = mDefinition->ir.clips[clipIndex];
	const float duration = mSamples.at(clipMeta.name)->duration();
	if (s.externalTimeProgram && clipIndex == s.clockClipIndex) {
		return evaluateProgram(*s.externalTimeProgram);
	}
	if (clipMeta.loop && !s.syncGroup.empty()) {
		const float p = (mPhases.contains(s.syncGroup) ? mPhases.at(s.syncGroup) : 0) + clipMeta.phaseOffset;
		return (p - std::floor(p)) * duration;
	}
	return time;
}
Pose StateGraphRuntime::sampleNode(uint16_t nodeIndex, float time, float dt) {
	const auto& node = mDefinition->ir.nodes.at(nodeIndex);
	if (const auto* clip = std::get_if<ClipNode>(&node)) {
		const auto& meta = mDefinition->ir.clips[clip->clipIndex];
		auto& sample = mSamples.at(meta.name);
		sample->seek(sampleTime(clip->clipIndex, time));
		return *sample->getPose();
	}
	if (const auto* select = std::get_if<SelectNode>(&node)) {
		const bool pickTrue
			= DATA::boolean(mDefinition->expressions.at(select->conditionProgram).evaluate([&](size_t slot) { return readExpressionSlot(slot); }));
		return sampleNode(pickTrue ? select->whenTrue : select->whenFalse, time, dt);
	}
	if (const auto* blend = std::get_if<BlendNode>(&node)) {
		auto low = sampleNode(blend->childA, time, dt), high = sampleNode(blend->childB, time, dt);
		return *mBlend.blend(&low, &high, std::clamp(evaluateProgram(blend->weightProgram), 0.f, 1.f));
	}
	const auto& space = *std::get_if<Blendspace1DNode>(&node);
	const float v = evaluateProgram(space.parameterProgram);
	if (v <= space.points.front().value) {
		return sampleNode(space.points.front().nodeIndex, time, dt);
	}
	for (size_t i = 1; i < space.points.size(); ++i) {
		if (v < space.points[i].value) {
			auto low = sampleNode(space.points[i - 1].nodeIndex, time, dt), high = sampleNode(space.points[i].nodeIndex, time, dt);
			const float x = space.points[i - 1].value, y = space.points[i].value;
			return *mBlend.blend(&low, &high, (v - x) / (y - x));
		}
	}
	return sampleNode(space.points.back().nodeIndex, time, dt);
}
size_t StateGraphRuntime::curveSlot(std::string_view name) const {
	const auto& slots = mDefinition->ir.curveSlots;
	const auto it = slots.find(name);
	if (it == slots.end()) {
		throw std::runtime_error("State graph: unknown curve " + std::string(name));
	}
	return it->second;
}

float StateGraphRuntime::curve(size_t slot) const {
	return std::get<float>(mExpressionValues.at(slot));
}

void StateGraphRuntime::sampleCurves(float seconds) {
	const auto& clock = mDefinition->ir.clips[activeState().clockClipIndex];
	const float duration = mSamples.at(clock.name)->duration();
	const float time = clock.loop ? std::fmod(std::max(0.f, seconds), duration) : std::clamp(seconds, 0.f, duration);
	mClockTime = time;
	for (const auto& slot : mDefinition->ir.curveSlots) {
		mExpressionValues[slot.second] = 0.f;
	}
	for (const auto& curve : clock.curves) {
		const auto& keys = curve.keys;
		const auto next = std::upper_bound(keys.begin(), keys.end(), time, [](float t, const CurveKey& key) { return t < key.time; });
		if (next == keys.begin() || next == keys.end()) {
			mExpressionValues[curve.slot] = next == keys.begin() ? keys.front().value : keys.back().value;
		}
		else {
			const auto& previous = *(next - 1);
			mExpressionValues[curve.slot] = std::lerp(previous.value, next->value, (time - previous.time) / (next->time - previous.time));
		}
	}
}

void StateGraphRuntime::cancelIntervals() {
	for (auto& event : mActiveIntervals) {
		event.phase = AnimationEventPhase::Cancel;
		mPendingEvents.push_back(std::move(event));
	}
	mActiveIntervals.clear();
}

void StateGraphRuntime::dispatchClockEvents(double previousTime, double currentTime) {
	if (currentTime < previousTime) {
		cancelIntervals();
		mClockStart = true;
		return;
	}
	if (currentTime == previousTime) {
		return;
	}
	const auto& clock = mDefinition->ir.clips[activeState().clockClipIndex];
	if (clock.events.empty()) {
		return;
	}
	const double duration = mSamples.at(clock.name)->duration();
	// Compare against absolute time. At a seam the previous clip's end precedes time zero of the next iteration.
	const double first = clock.loop ? std::floor(previousTime / duration) : 0;
	const double crossings = clock.loop ? std::floor(currentTime / duration) - first : 0;
	require(crossings >= 0 && crossings * clock.events.size() <= 65536, "excessive clip event count in one update");
	for (size_t step = 0; step <= static_cast<size_t>(crossings); ++step) {
		const double offset = (first + step) * duration;
		for (const auto& marker : clock.events) {
			const double at = offset + marker.timeSeconds;
			if (at < previousTime || (at == previousTime && !mClockStart) || at > currentTime) {
				continue;
			}
			AnimationEventDispatch event { marker.name, clock.name, marker.timeSeconds, marker.phase, marker.value, marker.text, marker.index };
			if (marker.phase == AnimationEventPhase::Begin) {
				mActiveIntervals.push_back(event);
			}
			else if (marker.phase == AnimationEventPhase::End) {
				const auto erased = std::erase_if(mActiveIntervals, [&](const auto& active) { return active.index == marker.index; });
				if (!erased) {
					continue; // Entry time or seek skipped this interval's start.
				}
			}
			mPendingEvents.push_back(std::move(event));
		}
	}
	mClockStart = false;
}
void StateGraphRuntime::applyRootMotionExtraction(Pose& pose) {
	const auto& clock = mDefinition->ir.clips[activeState().clockClipIndex];
	if (clock.rootMotion != RootMotionPolicy::Extract) {
		mRootMotion.valid = false;
		return;
	}
	const int root = mDefinition->ir.rig.rootJoint;
	if (root < 0 || root >= int(pose.numKeyframes)) {
		mRootMotion.valid = false;
		return;
	}
	auto& joint = pose.keyframes[root];
	if (!mHasBindRoot) {
		mBindRootPose = joint;
		mLastRootPose = joint;
		mHasBindRoot = true;
		mRootMotion.valid = false;
		return;
	}
	const float scale = mDefinition->ir.rig.unitsToMeters;
	mRootMotion.translationDeltaMeters = (joint.translation - mLastRootPose.translation) * scale;
	mRootMotion.rotationDelta = rotationDelta(mLastRootPose.rotation, joint.rotation);
	mRootMotion.valid = true;
	mLastRootPose = joint;
	joint.translation = mBindRootPose.translation;
	joint.rotation = mBindRootPose.rotation;
}
void StateGraphRuntime::applyLayerStack(Pose& pose, float time, float dt) {
	(void)dt;
	for (const auto& layer : mDefinition->ir.layers) {
		mLayerScratch = sampleNode(layer.nodeIndex, time, 0);
		const float weight = layer.weightProgram ? evaluateProgram(*layer.weightProgram) : layer.defaultWeight;
		const float t = std::clamp(weight, 0.f, 1.f);
		if (t <= 0) {
			continue;
		}
		if (layer.mode == AnimationLayerMode::Override) {
			pose = *mBlend.blendMasked(&pose, &mLayerScratch, t, layer.boneMask);
		}
		else {
			pose = *mBlend.blendMaskedAdditive(&pose, &mLayerScratch, t, layer.boneMask);
		}
	}
}
Pose StateGraphRuntime::sampleCurrentPose(float dt) {
	const auto& current = activeState();
	auto pose = sampleNode(current.nodeIndex, mPlaybackTime, dt);
	applyLayerStack(pose, mPlaybackTime, dt);
	const auto& rig = mDefinition->ir.rig;
	const int root = rig.rootJoint;
	if (current.applyPoseOffset && root >= 0 && root < int(pose.numKeyframes)) {
		pose.keyframes[root].translation += mPoseOffset / rig.unitsToMeters;
	}
	return pose;
}

void StateGraphRuntime::startInertialization() {
	sampleCurves(sampleTime(activeState().clockClipIndex, mPlaybackTime));
	const auto target = sampleCurrentPose(0.f);
	const float inverseDt = mLastSampleDuration > 1e-6f ? 1.f / mLastSampleDuration : 0.f;
	for (size_t joint = 0; joint < mInertia.size(); ++joint) {
		auto& state = mInertia[joint];
		const auto& source = mOutput.keyframes[joint];
		const auto& entry = target.keyframes[joint];
		state.displacement = source.translation - entry.translation;
		state.angle = rotationVector(source.rotation, entry.rotation);
		state.scale = source.scale - entry.scale;
		state.velocity = (source.translation - state.history.translation) * inverseDt;
		state.angularVelocity = rotationVector(source.rotation, state.history.rotation) * inverseDt;
		state.scaleVelocity = (source.scale - state.history.scale) * inverseDt;
	}
	mPreviousPose = target;
}

void StateGraphRuntime::applyInertialization(Pose& pose, float dt, bool entering) {
	// Cubic Hermite residual has zero displacement and velocity at the end of the transition.
	const float u = blendWeight();
	const float remaining = (1.f - u) * (1.f - u);
	const float positionGain = (1.f + 2.f * u) * remaining;
	const float velocityGain = mBlendTime * remaining;
	for (size_t joint = 0; joint < mInertia.size(); ++joint) {
		auto& state = mInertia[joint];
		auto& target = pose.keyframes[joint];
		if (entering && dt > 1e-6f) {
			const auto& entry = mPreviousPose.keyframes[joint];
			state.velocity -= (target.translation - entry.translation) * (1.f / dt);
			state.angularVelocity -= rotationVector(target.rotation, entry.rotation) * (1.f / dt);
			state.scaleVelocity -= (target.scale - entry.scale) * (1.f / dt);
		}
		target.translation += state.displacement * positionGain + state.velocity * velocityGain;
		target.scale += state.scale * positionGain + state.scaleVelocity * velocityGain;
		const auto offset = fromRotationVector(state.angle * positionGain + state.angularVelocity * velocityGain);
		target.rotation = MATH::QuaternionF::Normalize(offset * target.rotation);
	}
}

bool StateGraphRuntime::update(float dt, bool updatePose) {
	require(std::isfinite(dt) && dt >= 0, "invalid delta time");
	updateBindings(dt);
	const auto& active = activeState();
	const auto* selected = select(mDefinition->ir.machine, active.lockTransitions, [&](size_t slot) { return readExpressionSlot(slot); });
	if (selected) {
		mLastTransition = selected->displayText;
		const auto it = mDefinition->ir.stateByName.find(selected->target);
		require(it != mDefinition->ir.stateByName.end(), "transition target missing from IR");
		enter(it->second, selected->blend);
		if (activeState().inertialize && mBlendDuration > dt) {
			startInertialization();
		}
		for (const auto slot : selected->consumeSlots) {
			mEnvironment->set(mParameterSlots.at(slot), false);
		}
	}
	const float previousPlaybackTime = mPlaybackTime;
	const bool blending = mBlendTime < mBlendDuration;
	mPoseElapsed += dt;
	mTime += dt;
	mPreviousTime += dt;
	mBlendTime += dt;
	const auto& current = activeState();
	const auto& clock = mDefinition->ir.clips[current.clockClipIndex];
	const float rate = std::max(0.f, current.rateProgram ? evaluateProgram(*current.rateProgram) : 1.f);
	require(std::isfinite(rate), "non-finite playback rate");
	mPlaybackTime += dt * rate;
	require(std::isfinite(mPlaybackTime), "non-finite playback time");
	double previousClock = previousPlaybackTime;
	double currentClock = mPlaybackTime;
	if (!current.syncGroup.empty()) {
		const float duration = mSamples.at(clock.name)->duration();
		auto& phase = mPhases[current.syncGroup];
		const auto next = phase + dt * rate / duration;
		require(std::isfinite(next), "non-finite sync phase");
		const float cycles = std::floor(next);
		const float previous = phase + clock.phaseOffset;
		phase = next - cycles;
		if (clock.loop) {
			const float updated = phase + clock.phaseOffset;
			previousClock = (previous - std::floor(previous)) * duration;
			currentClock = (updated - std::floor(updated)) * duration + (double(cycles) + std::floor(updated) - std::floor(previous)) * duration;
		}
	}
	if (current.externalTimeProgram) {
		previousClock = mExternalTime;
		const auto time = evaluateProgram(*current.externalTimeProgram);
		require(std::isfinite(time), "non-finite external time");
		mExternalTime = std::max(0.f, time);
		currentClock = mExternalTime;
	}
	dispatchClockEvents(previousClock, currentClock);
	sampleCurves(static_cast<float>(currentClock));
	// Root deltas drive simulation. Evaluate blends until their final pose, even if the visual budget is exhausted.
	if (!updatePose && clock.rootMotion != RootMotionPolicy::Extract && !selected && !blending) {
		mRootMotion.valid = false;
		mEnvironment->clearTriggers();
		return false;
	}
	auto pose = sampleCurrentPose(dt);
	// A direct looped clip samples the start pose again at each seam. Unwrap
	// the previous root before differencing so a completed stride never moves
	// the motor backwards. Blend trees can have several unrelated clip clocks.
	if (mHasBindRoot && clock.rootMotion == RootMotionPolicy::Extract && clock.loop && currentClock >= previousClock) {
		const auto* clip = std::get_if<ClipNode>(&mDefinition->ir.nodes.at(current.nodeIndex));
		const double duration = mSamples.at(clock.name)->duration();
		const double cycles = std::floor(currentClock / duration) - std::floor(previousClock / duration);
		if (clip && clip->clipIndex == current.clockClipIndex && cycles > 0) {
			require(cycles <= 65536, "excessive root motion loops in one update");
			AnimSample endpoints(mDefinition->skeleton, mDefinition->clips.at(clock.name));
			endpoints.setLooping(false);
			const int root = mDefinition->ir.rig.rootJoint;
			endpoints.seek(0.f);
			const auto start = endpoints.getPose()->keyframes[root];
			endpoints.seek(static_cast<float>(duration));
			const auto end = endpoints.getPose()->keyframes[root];
			mLastRootPose.translation -= (end.translation - start.translation) * static_cast<float>(cycles);
			using Rotation = MATH::QuaternionF;
			auto wrap = start.rotation * Rotation::Conjugate(end.rotation);
			for (auto count = static_cast<unsigned>(cycles); count; count >>= 1) {
				if (count & 1) {
					mLastRootPose.rotation = Rotation::Normalize(wrap * mLastRootPose.rotation);
				}
				wrap = Rotation::Normalize(wrap * wrap);
			}
		}
	}
	applyRootMotionExtraction(pose);
	if (current.inertialize && blendWeight() < 1) {
		applyInertialization(pose, dt, selected != nullptr);
	}
	else if (blendWeight() < 1 && !mPreviousState.empty()) {
		Pose previous = mPreviousPose;
		if (!mSnapshotBlend) {
			const auto savedIndex = mStateIndex;
			const auto savedName = mState;
			const float time = mTime, playback = mPlaybackTime;
			const auto previousIndex = mDefinition->ir.stateByName.at(mPreviousState);
			mStateIndex = previousIndex;
			mState = mPreviousState;
			mTime = mPreviousTime;
			mPlaybackTime = mPreviousPlaybackTime;
			const auto& previousState = activeState();
			const float previousRate = std::max(0.f, previousState.rateProgram ? evaluateProgram(*previousState.rateProgram) : 1.f);
			mPreviousPlaybackTime += dt * previousRate;
			const auto previousGroup = previousState.syncGroup;
			if (!previousGroup.empty() && previousGroup != current.syncGroup) {
				auto& phase = mPhases[previousGroup];
				const auto& clock = mDefinition->ir.clips[previousState.clockClipIndex];
				phase += dt * previousRate / mSamples.at(clock.name)->duration();
				phase -= std::floor(phase);
			}
			previous = sampleNode(previousState.nodeIndex, mPreviousPlaybackTime, dt);
			mStateIndex = savedIndex;
			mState = savedName;
			mTime = time;
			mPlaybackTime = playback;
		}
		pose = *mBlend.blend(&previous, &pose, blendWeight());
	}
	for (size_t joint = 0; joint < mInertia.size(); ++joint) {
		mInertia[joint].history = mOutput.keyframes[joint];
	}
	mLastSampleDuration = mPoseElapsed;
	mPoseElapsed = 0.f;
	mOutput = pose;
	mEnvironment->clearTriggers();
	return true;
}
void StateGraphRuntime::updateBindings(float dt) {
	for (const auto& binding : mDefinition->bindings) {
		auto value = binding.expression.evaluate([&](size_t slot) { return readExpressionSlot(slot); });
		if (binding.response > 0) {
			const float target = DATA::number(value);
			auto [it, added] = mSmoothedBindings.try_emplace(std::to_string(binding.slot), target);
			if (!added && dt > 0) {
				it->second += (target - it->second) * (1 - std::exp(-binding.response * dt));
			}
			value = it->second;
		}
		mExpressionValues.at(binding.slot) = value;
	}
}
std::vector<AnimationEventDispatch> StateGraphRuntime::consumeAnimationEvents() {
	return std::exchange(mPendingEvents, {});
}
bool StateGraphRuntime::replace(std::shared_ptr<const StateGraphDefinition> def, std::string& error) {
	try {
		require(def->skeleton->getNumJolts() == mDefinition->skeleton->getNumJolts(),
			"reload changed skeleton joint count; reload scene to replace the rig");
		for (size_t i = 0; i < def->skeleton->joints().size(); ++i) {
			require(def->skeleton->joints()[i].name == mDefinition->skeleton->joints()[i].name
					&& def->skeleton->joints()[i].parentIndex == mDefinition->skeleton->joints()[i].parentIndex,
				"reload changed skeleton joint layout; reload scene to replace the rig");
		}
		auto parameters = std::make_shared<UTILS::Environment>(*mEnvironment);
		StateGraphRuntime candidate(def, parameters);
		if (auto it = def->ir.stateByName.find(mState); it != def->ir.stateByName.end()) {
			candidate.mStateIndex = it->second;
			candidate.mState = mState;
			candidate.mTime = mTime;
			candidate.mPlaybackTime = mPlaybackTime;
			candidate.mPhases = mPhases;
			candidate.mPoseOffset = mPoseOffset;
		}
		candidate.mSmoothedBindings.clear();
		for (const auto& [name, symbol] : def->symbols) {
			const auto old = mDefinition->symbols.find(name);
			if (old != mDefinition->symbols.end()) {
				if (auto value = mSmoothedBindings.find(std::to_string(old->second.slot)); value != mSmoothedBindings.end()) {
					candidate.mSmoothedBindings[std::to_string(symbol.slot)] = value->second;
				}
			}
		}
		candidate.mSavedTimes = mSavedTimes;
		candidate.updateBindings(0);
		candidate.mClockStart = false;
		candidate.mExternalTime = mExternalTime;
		candidate.sampleCurves(candidate.sampleTime(candidate.activeState().clockClipIndex, candidate.mPlaybackTime));
		candidate.mOutput = candidate.sampleNode(candidate.activeState().nodeIndex, candidate.mPlaybackTime, 0);
		const auto& rig = def->ir.rig;
		const int rootJoint = rig.rootJoint;
		if (candidate.activeState().applyPoseOffset && rootJoint >= 0) {
			candidate.mOutput.keyframes[rootJoint].translation += candidate.mPoseOffset / rig.unitsToMeters;
		}
		cancelIntervals();
		*mEnvironment = *parameters;
		mDefinition = def;
		mSamples = std::move(candidate.mSamples);
		mState = candidate.mState;
		mStateIndex = candidate.mStateIndex;
		mTime = candidate.mTime;
		mParameterSlots = std::move(candidate.mParameterSlots);
		mExpressionValues = std::move(candidate.mExpressionValues);
		mPlaybackTime = candidate.mPlaybackTime;
		mClockStart = candidate.mClockStart;
		mExternalTime = candidate.mExternalTime;
		mClockTime = candidate.mClockTime;
		mRootMotion = {};
		mHasBindRoot = false;
		mPhases = std::move(candidate.mPhases);
		mSmoothedBindings = std::move(candidate.mSmoothedBindings);
		mSavedTimes = std::move(candidate.mSavedTimes);
		mOutput = candidate.mOutput;
		mInertia = std::move(candidate.mInertia);
		mPoseElapsed = 0.f;
		mLastSampleDuration = 0.f;
		mPreviousState.clear();
		mBlendDuration = 0;
		error.clear();
		return true;
	} catch (const std::exception& e) {
		error = e.what();
		return false;
	}
}
}
