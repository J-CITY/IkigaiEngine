#pragma once
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mathModule/curves.h"
#include <serdepp/attribute/default.hpp>
#include <serdepp/serializer.hpp>

namespace IKIGAI::ANIMATION {
namespace FUNC = MATH::CURVES::FUNC;
using MATH::CURVES::Curve;
using MATH::CURVES::getEasing;
using MATH::CURVES::getEasingOrLinear;
using MATH::CURVES::InterpolationType;
using MATH::CURVES::makeUnitBezierCurve;
using PropType = std::variant<float, int, bool, std::string, MATH::Vector4f, MATH::Vector3f, MATH::Vector2f>;

class AnimationProperty {
	std::string name;
	InterpolationType interpolationType;
	std::function<void(PropType)> _set;
	std::function<PropType()> _get;
	bool eulerShortestPath = false;
	bool timelineEventTrack = false;

public:
	AnimationProperty() = default;
	AnimationProperty(
		std::string name, std::function<void(PropType)> set, std::function<PropType()> get, InterpolationType type = InterpolationType::LINEAR);
	void set(PropType val);
	PropType get();
	const std::string& getName() const;
	InterpolationType getInterpolationType() const;
	void setEulerShortestPath(bool value);
	bool getEulerShortestPath() const;
	void setTimelineEventTrack(bool value);
	bool isTimelineEventTrack() const;
};

struct TimelineAnimationFrameDescriptor {
	int frame = 0;
	PropType value;

	InterpolationType curveType = InterpolationType::LINEAR;
	Curve curve;

	template <class Context> constexpr static auto serde(Context& context, TimelineAnimationFrameDescriptor& value) {
		using Self = TimelineAnimationFrameDescriptor;
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&Self::frame, "Frame")
			.field(&Self::value, "Value")
			.field(&Self::curveType, "CurveType")
			.field(&Self::curve, "Curve");
	}
};

struct TimelineAnimationTrackDescriptor {
	std::string objectName;
	int objectId = -1;
	std::string componentName;
	std::string propertyName;

	template <class Context> constexpr static auto serde(Context& context, TimelineAnimationTrackDescriptor& value) {
		using Self = TimelineAnimationTrackDescriptor;
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&Self::objectName, "ObjectName")
			.field(&Self::objectId, "ObjectId")
			.field(&Self::componentName, "ComponentName")
			.field(&Self::propertyName, "PropertyName");
	}
};

struct CameraCutDescriptor {
	int frame = -1;
	int objectId = -1;

	template <class Context> constexpr static auto serde(Context& context, CameraCutDescriptor& value) {
		using Self = CameraCutDescriptor;
		serde::serde_struct(context, value).field(&Self::frame, "Frame").field(&Self::objectId, "ObjectId");
	}
};

struct SkeletalClipDescriptor {
	int objectId = -1;
	int startFrame = -1;
	int endFrame = -1; // Exclusive.
	std::string animationPath;
	bool ragdollOnEnd = false;

	template <class Context> constexpr static auto serde(Context& context, SkeletalClipDescriptor& value) {
		using Self = SkeletalClipDescriptor;
		serde::serde_struct(context, value)
			.field(&Self::objectId, "ObjectId")
			.field(&Self::startFrame, "StartFrame")
			.field(&Self::endFrame, "EndFrame")
			.field(&Self::animationPath, "AnimationPath")
			.field(&Self::ragdollOnEnd, "RagdollOnEnd", serde::attribute::default_ { false });
	}
};

struct AudioClipDescriptor {
	int startFrame = -1;
	int endFrame = -1; // Exclusive.
	std::string soundPath;
	float volume = 1.0f;

	template <class Context> constexpr static auto serde(Context& context, AudioClipDescriptor& value) {
		using Self = AudioClipDescriptor;
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&Self::startFrame, "StartFrame")
			.field(&Self::endFrame, "EndFrame")
			.field(&Self::soundPath, "SoundPath")
			.field(&Self::volume, "Volume", default_ { 1.0f });
	}
};

struct TimelineRangeDescriptor {
	std::string name;
	int startFrame = 0;
	int endFrame = 1; // Exclusive.

	template <class Context> constexpr static auto serde(Context& context, TimelineRangeDescriptor& value) {
		using Self = TimelineRangeDescriptor;
		serde::serde_struct(context, value).field(&Self::name, "Name").field(&Self::startFrame, "StartFrame").field(&Self::endFrame, "EndFrame");
	}
};

struct TimelineAnimationDescriptor {
	bool isLooped = false;
	float framesCount = 100;
	float FPS = 60;
	// track name -> track info
	std::map<std::string, TimelineAnimationTrackDescriptor> tracks;

	// track name -> array of frames
	std::map<std::string, std::vector<TimelineAnimationFrameDescriptor>> trackFrames;

	std::string pathResource;
	std::vector<CameraCutDescriptor> cameraCuts;
	std::vector<SkeletalClipDescriptor> skeletalClips;
	std::vector<AudioClipDescriptor> audioClips;
	std::vector<TimelineRangeDescriptor> ranges;

	void validateCameraCuts() const;
	void validateSkeletalClips() const;
	void validateAudioClips() const;
	void validateRanges() const;

	template <class Context> constexpr static auto serde(Context& context, TimelineAnimationDescriptor& value) {
		using Self = TimelineAnimationDescriptor;
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&Self::isLooped, "IsLooped")
			.field(&Self::framesCount, "FramesCount")
			.field(&Self::FPS, "FPS")
			.field(&Self::tracks, "Tracks")
			.field(&Self::trackFrames, "TrackFrames")
			.field(&Self::cameraCuts, "CameraCuts", default_ { std::vector<CameraCutDescriptor> {} })
			.field(&Self::skeletalClips, "SkeletalClips", default_ { std::vector<SkeletalClipDescriptor> {} })
			.field(&Self::audioClips, "AudioClips", default_ { std::vector<AudioClipDescriptor> {} })
			.field(&Self::ranges, "Ranges", default_ { std::vector<TimelineRangeDescriptor> {} });
	}
};

using TimelineTrackBinder = std::function<bool(const TimelineAnimationTrackDescriptor&, std::string_view, AnimationProperty&)>;

class AnimationBase
//: public UTILS::ControlBlockHandler TODO: add component
{
public:
	AnimationBase() = default;
	virtual ~AnimationBase() = default;

	enum class Status { PLAY, PAUSE, STOP };
	virtual void update(float dt) = 0;
	virtual void stop() = 0;
	virtual void play() = 0;
	virtual void pause() = 0;
	const Status& getStatus() const;

protected:
	bool isLooped = false;
	Status animStatus = Status::STOP;
};

class Animation : public AnimationBase {
	friend class Builder;

public:
	int FPS = 30;
	int framesCount = 50;
	// Playback clock in seconds (authoring grid still uses framesCount / FPS).
	double curTime = 0.0;

	std::map<int, std::map<std::string, PropType>> frames;
	std::map<std::string, AnimationProperty> props;
	std::map<std::string, std::map<int, Curve>> curves;
	std::map<std::string, std::map<int, InterpolationType>> segmentInterpolation;
	std::map<std::string, TimelineAnimationTrackDescriptor> trackDescriptors;
	std::vector<CameraCutDescriptor> cameraCuts;
	std::vector<SkeletalClipDescriptor> skeletalClips;
	std::vector<AudioClipDescriptor> audioClips;
	bool isInit = false;
	std::map<std::string, std::vector<int>> fastAccess;
	std::map<std::string, PropType> curState;

public:
	struct Builder {
	private:
		std::unique_ptr<Animation> anim;

	public:
		Builder(unsigned int framesCount, unsigned int fps, bool isLooped);
		Builder& addKeyFrame(int frame, std::map<std::string, PropType> prop);
		Builder& addKeyFrameMerge(int frame, std::map<std::string, PropType> prop);
		Builder& addProperty(AnimationProperty p);
		std::unique_ptr<Animation> build();
	};
	// private:
	Animation(unsigned int frameCount, unsigned int fps, bool isLooped);
	void setFrameCount(unsigned _frameCount);
	void setFPS(unsigned fps);
	void setLooped(bool b);
	unsigned getFrameCount() const {
		return framesCount;
	};
	unsigned getFPS() const {
		return FPS;
	};
	bool getLooped() const {
		return isLooped;
	};
	void init();

	float linearFunc(float x0, float x1, float progress);
	int linearFunc(int x0, int x1, float progress);
	bool linearFunc(bool x0, bool x1, float progress);

	void moveFrameInTrack(const std::string& trackName, int oldFrame, int newFrame);

	void addProperty(AnimationProperty p);
	void delProperty(const std::string& name);
	void addKeyFrame(int frame, std::map<std::string, PropType> prop);
	void delKeyFrameProp(int frame, std::map<std::string, PropType> prop);
	void delKeyFrameProp(int frame, const std::string& propName);
	void addKeyFrameMerge(int frame, std::map<std::string, PropType> prop);
	void setSegmentInterpolation(const std::string& track, int frame, InterpolationType type);

	bool hasFrameForProperty(int frame, const std::string& name);
	double getDurationSeconds() const;
	double frameToTime(int frame) const;
	// Select a named half-open playback interval and seek to its beginning silently.
	// An empty name selects the whole timeline. An unknown name leaves playback unchanged.
	bool selectPlaybackRange(std::string_view name);
	double playbackStartSeconds() const;
	double playbackEndSeconds() const;
	bool willWrap(float dt) const;
	// Indices follow authored order. Before the first cut, the scene controls the camera.
	[[nodiscard]] std::optional<std::size_t> cameraCutIndex() const;
	// Sample properties at the requested time without dispatching events or changing playback status.
	void seek(double seconds);

	// The binder is used only during construction. Playback owns the resulting properties.
	static std::unique_ptr<Animation> createFromDescriptor(const TimelineAnimationDescriptor& desc, const TimelineTrackBinder& bindTrack);

public:
	void update(float dt) override;
	// Collect the same ordered markers as the broadcaster, including wrapped intervals.
	void update(float dt, std::vector<std::string>* markers);
	void play() override;
	void stop() override;
	void pause() override;

private:
	std::vector<TimelineRangeDescriptor> mRanges;
	std::optional<std::size_t> mPlaybackRange;
	void sampleProperties(bool holdLastKey = false);
};

class StateMachine {
	friend class Builder;

public:
	enum class Status {
		PLAY,
		PAUSE,
		STOP,
	};

	using StateType = unsigned int;
	using Condition = std::function<bool()>;
	struct Edge {
		StateType type;
		Condition condition;
	};
	using Edges = std::vector<Edge>;
	using StateGraphMap = std::map<StateType, Edges>;

	struct Builder {
	private:
		StateGraphMap stateGraph;
		std::map<StateType, std::vector<std::unique_ptr<AnimationBase>>> states;
		StateType start = 0;

	public:
		Builder();
		Builder& addEdge(StateType from, StateType to, std::function<bool()> act);
		Builder& addState(StateType newState, std::unique_ptr<AnimationBase> anim);
		Builder& setStartState(StateType state);
		StateMachine build();
	};

	void setStartState(StateType state);
	void setState(StateType state);
	void update(float dt);
	void play();
	void stop();
	void pause();
	StateType getCurState() const;
	StateType getStartState() const;
	Status getStatus() const;

private:
	StateMachine();

	StateGraphMap stateGraph;
	std::map<StateType, std::vector<std::unique_ptr<AnimationBase>>> states;
	StateType currentState;
	StateType startState;
	Status status = Status::STOP;
};

// class NodableAnimation : public AnimationBase {
//	std::unique_ptr<NodableAnimationNode> root;
// public:
//	void update(float dt) override {
//		root->update(dt);
//	}
//	void stop() override;
//	void play() override;
//	void pause() override;
// };

class NodableAnimationNode {
public:
	enum class Status {
		NOT_START,
		PROGRESS,
		FINISH,
	};
	NodableAnimationNode() = default;
	virtual ~NodableAnimationNode() = default;
	Status status = Status::NOT_START;

	virtual void update(float dt) = 0;
};

class NodableAnimationNodeSequence : public NodableAnimationNode {
	std::vector<std::unique_ptr<NodableAnimationNode>> childs;
	size_t currentId = 0;

public:
	void update(float dt) override;
	void clear();
	void add(std::unique_ptr<NodableAnimationNode> node);
};

class NodableAnimationNodeSimultaneous : public NodableAnimationNode {
public:
	std::vector<std::unique_ptr<NodableAnimationNode>> childs;

public:
	void update(float dt) override;
	void clear();
	void add(std::unique_ptr<NodableAnimationNode> node);
};

class NodableAnimationNodePos : public NodableAnimationNode {
public:
	MATH::Vector3f toPos {};

	MATH::Vector3f fromPos {};
	float time = 0.0f;
	float curTime = 0.0f;

	Curve curve;
	AnimationProperty prop;

	NodableAnimationNodePos(MATH::Vector3f toPos, float time, std::optional<AnimationProperty> binding);
	void update(float dt) override;
};

class NodableAnimationNodeScale : public NodableAnimationNode {
public:
	MATH::Vector3f to {};

	MATH::Vector3f from {};
	float time = 0.0f;
	float curTime = 0.0f;

	Curve curve;
	AnimationProperty prop;

	NodableAnimationNodeScale(MATH::Vector3f to, float time, std::optional<AnimationProperty> binding);
	void update(float dt) override;
};

class NodableAnimationNodeRotate : public NodableAnimationNode {
public:
	MATH::Vector3f to {};

	MATH::Vector3f from {};
	float time = 0.0f;
	float curTime = 0.0f;

	Curve curve;
	AnimationProperty prop;

	NodableAnimationNodeRotate(MATH::Vector3f to, float time, std::optional<AnimationProperty> binding);
	void update(float dt) override;
};

class NodableAnimationNodeWait : public NodableAnimationNode {
public:
	float time = 0.0f;
	float curTime = 0.0f;

	explicit NodableAnimationNodeWait(float time);
	void update(float dt) override;
};

class NodableAnimationNodeEvent : public NodableAnimationNode {
public:
	float time = 0.0f;
	float curTime = 0.0f;
	std::string eventId;

	NodableAnimationNodeEvent(const std::string& eventId, float time);
	void update(float dt) override;
};

class NodableAnimation : public AnimationBase {
public:
	NodableAnimation() = default;
	virtual ~NodableAnimation() = default;
	Status status = Status::STOP;
	std::vector<std::unique_ptr<NodableAnimationNode>> animations;
	int currentAnim = 0;
	void update(float dt) override;
	void stop() override;
	void play() override;
	void pause() override;
};

}
