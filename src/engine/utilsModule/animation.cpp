#include "animation.h"

#include "utilsModule/event.h"
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/serviceManager.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>

using namespace IKIGAI::ANIMATION;
using namespace IKIGAI::MATH;
using namespace IKIGAI::MATH::CURVES;

AnimationProperty::AnimationProperty(std::string name, std::function<void(PropType)> set, std::function<PropType()> get, InterpolationType type)
	: name(name)
	, _set(std::move(set))
	, _get(std::move(get))
	, interpolationType(type) { }

void AnimationProperty::set(PropType val) {
	_set(val);
};
PropType AnimationProperty::get() {
	return _get();
};
const std::string& AnimationProperty::getName() const {
	return name;
}
InterpolationType AnimationProperty::getInterpolationType() const {
	return interpolationType;
}

void AnimationProperty::setEulerShortestPath(bool value) {
	eulerShortestPath = value;
}

bool AnimationProperty::getEulerShortestPath() const {
	return eulerShortestPath;
}

void AnimationProperty::setTimelineEventTrack(bool value) {
	timelineEventTrack = value;
}

bool AnimationProperty::isTimelineEventTrack() const {
	return timelineEventTrack;
}

const AnimationBase::Status& AnimationBase::getStatus() const {
	return animStatus;
}

Animation::Builder::Builder(unsigned int framesCount, unsigned int fps, bool isLooped)
	: anim(new Animation(framesCount, fps, isLooped)) { }

Animation::Builder& Animation::Builder::addKeyFrame(int frame, std::map<std::string, PropType> prop) {
	anim->addKeyFrame(frame, prop);
	return *this;
}

Animation::Builder& Animation::Builder::addKeyFrameMerge(int frame, std::map<std::string, PropType> prop) {
	anim->addKeyFrameMerge(frame, prop);
	return *this;
}

Animation::Builder& Animation::Builder::addProperty(AnimationProperty p) {
	anim->addProperty(std::move(p));
	return *this;
}

std::unique_ptr<Animation> Animation::Builder::build() {
	return std::move(anim);
}

Animation::Animation(unsigned int frameCount, unsigned int fps, bool isLooped)
	: AnimationBase()
	, framesCount(static_cast<int>(frameCount))
	, FPS(static_cast<int>(fps)) {
	this->isLooped = isLooped;
}

void Animation::setFrameCount(unsigned int _frameCount) {
	framesCount = _frameCount;
}

void Animation::setFPS(unsigned int fps) {
	FPS = fps;
}

void Animation::setLooped(bool b) {
	isLooped = b;
}

void Animation::init() {
	isInit = true;
	fastAccess.clear();
	for (auto& s : frames) {
		for (auto& p : s.second) {
			fastAccess[p.first].push_back(s.first);
		}
	}
	for (auto& v : fastAccess) {
		std::sort(v.second.begin(), v.second.end());
	}
}

float Animation::linearFunc(float x0, float x1, float progress) {
	if (progress > 1.f) {
		progress = 1.0f;
	}
	return static_cast<float>(x0 + (x1 - x0) * progress);
}

int Animation::linearFunc(int x0, int x1, float progress) {
	if (progress > 1.f) {
		progress = 1.0f;
	}
	return static_cast<int>(x0 + (x1 - x0) * progress);
}

bool Animation::linearFunc(bool x0, bool x1, float progress) {
	if (progress > 1.f) {
		progress = 1.0f;
	}
	return progress == 1.0f ? x1 : x0;
}

void Animation::moveFrameInTrack(const std::string& trackName, int oldFrame, int newFrame) {
	if (oldFrame == newFrame || newFrame < 0 || newFrame >= framesCount || !frames.contains(oldFrame) || !frames.at(oldFrame).contains(trackName)
		|| (frames.contains(newFrame) && frames.at(newFrame).contains(trackName))) {
		return;
	}
	auto& source = frames.at(oldFrame);
	frames[newFrame].insert(source.extract(trackName));
	if (source.empty()) {
		frames.erase(oldFrame);
	}
	auto moveSegment = [&](auto& data) {
		auto track = data.find(trackName);
		if (track == data.end()) {
			return;
		}
		auto node = track->second.extract(oldFrame);
		track->second.erase(newFrame);
		if (node) {
			node.key() = newFrame;
			track->second.insert(std::move(node));
		}
	};
	moveSegment(curves);
	moveSegment(segmentInterpolation);
	init();
}

void Animation::addProperty(AnimationProperty p) {
	auto n = p.getName();
	props.emplace(n, std::move(p));
	isInit = false;
}

void Animation::delProperty(const std::string& name) {
	props.erase(name);
	curves.erase(name);
	segmentInterpolation.erase(name);
	trackDescriptors.erase(name);
	curState.erase(name);
	for (auto& [frame, values] : frames) {
		values.erase(name);
	}
	std::erase_if(frames, [](const auto& item) { return item.second.empty(); });
	init();
}

void Animation::addKeyFrame(int frame, std::map<std::string, PropType> prop) {
	frames.emplace(frame, prop);

	for (auto& p : prop) {
		// int startFrame = -1;
		// for (auto& e : fastAccess[p.first]) {
		//	if (e < frame) {
		//		continue;
		//	}
		//	startFrame = e;
		//	break;
		// }
		// if (frame == 0 && !curves[p.first].empty() && curves[p.first][0].mLeft.x == 0.0f) {
		//	curves[p.first].erase(curves[p.first].begin());
		// }

		curves[p.first][frame] = makeUnitBezierCurve();
		segmentInterpolation[p.first][frame] = InterpolationType::LINEAR;

		// std::sort(curves[p.first].begin(), curves[p.first].end(), [](const Curve& a, const Curve& b) {
		//	return a.mLeft.x < b.mLeft.x;
		// });
		//
		// auto& _curves = curves[p.first];
		// for (int i = 0; i < _curves.size()-1; ++i) {
		//	_curves[i].mRight = _curves[i + 1].mLeft;
		// }
		//
		// if (!_curves.empty() && _curves[0].mLeft.x != 0.0f) {
		//	_curves.emplace(_curves.begin(), Curve{
		//		{static_cast<float>(0.0f), 0.5f},
		//		_curves[0].mLeft,
		//		{0.5f, 0.0f},
		//		{-1.0f, 0.0f}
		//	});
		// }
	}

	init();
}

void Animation::delKeyFrameProp(int frame, std::map<std::string, PropType> prop) {
	for (const auto& [name, value] : prop) {
		delKeyFrameProp(frame, name);
	}
}

void Animation::delKeyFrameProp(int frame, const std::string& propName) {
	auto row = frames.find(frame);
	if (row == frames.end() || !row->second.erase(propName)) {
		return;
	}
	if (row->second.empty()) {
		frames.erase(row);
	}
	auto eraseSegment = [&](auto& data) {
		auto track = data.find(propName);
		if (track == data.end()) {
			return;
		}
		track->second.erase(frame);
		if (track->second.empty()) {
			data.erase(track);
		}
	};
	eraseSegment(curves);
	eraseSegment(segmentInterpolation);
	init();
}

void Animation::addKeyFrameMerge(int frame, std::map<std::string, PropType> prop) {
	if (frames.find(frame) == frames.end()) {
		frames.emplace(frame, prop);
	}
	else {
		for (auto& p : prop) {
			frames.at(frame).insert_or_assign(p.first, p.second);
		}
	}

	for (auto& p : prop) {
		// if (frame == 0 && !curves[p.first].empty() && curves[p.first][0].mLeft.x == 0.0f) {
		//	curves[p.first].erase(curves[p.first].begin());
		// }

		curves[p.first][frame] = makeUnitBezierCurve();
		segmentInterpolation[p.first][frame] = InterpolationType::LINEAR;

		// std::sort(curves[p.first].begin(), curves[p.first].end(), [](const Curve& a, const Curve& b) {
		//	return a.mLeft.x < b.mLeft.x;
		// });
		//
		// auto& _curves = curves[p.first];
		// for (int i = 0; i < _curves.size() - 1; ++i) {
		//	_curves[i].mRight = _curves[i + 1].mLeft;
		// }
		//
		// if (!_curves.empty() && _curves[0].mLeft.x != 0.0f) {
		//	_curves.emplace(_curves.begin(), Curve{
		//		{static_cast<float>(0.0f), 0.5f},
		//		_curves[0].mLeft,
		//		{0.5f, 0.0f},
		//		{-1.0f, 0.0f}
		//	});
		// }
	}
	init();
}

bool Animation::hasFrameForProperty(int frame, const std::string& name) {
	auto& vec = fastAccess[name];
	return std::find(vec.begin(), vec.end(), frame) != vec.end();
}

void Animation::setSegmentInterpolation(const std::string& track, int frame, InterpolationType type) {
	segmentInterpolation[track][frame] = type;
}

double Animation::getDurationSeconds() const {
	if (FPS <= 0) {
		return 0.0;
	}
	return static_cast<double>(framesCount) / static_cast<double>(FPS);
}

double Animation::frameToTime(int frame) const {
	if (FPS <= 0) {
		return 0.0;
	}
	return static_cast<double>(frame) / static_cast<double>(FPS);
}

bool Animation::selectPlaybackRange(std::string_view name) {
	if (name.empty()) {
		mPlaybackRange.reset();
	}
	else {
		const auto range = std::ranges::find_if(mRanges, [name](const auto& entry) { return entry.name == name; });
		if (range == mRanges.end()) {
			return false;
		}
		mPlaybackRange = static_cast<std::size_t>(range - mRanges.begin());
	}
	seek(playbackStartSeconds());
	return true;
}

double Animation::playbackStartSeconds() const {
	return mPlaybackRange ? frameToTime(mRanges[*mPlaybackRange].startFrame) : 0.0;
}

double Animation::playbackEndSeconds() const {
	return mPlaybackRange ? frameToTime(mRanges[*mPlaybackRange].endFrame) : getDurationSeconds();
}

bool Animation::willWrap(float dt) const {
	const double start = playbackStartSeconds();
	const double end = playbackEndSeconds();
	const double previous = mPlaybackRange && (curTime < start || curTime >= end) ? start : curTime;
	return animStatus == Status::PLAY && isLooped && std::isfinite(dt) && dt > 0.0f && end > start && previous + dt >= end;
}

namespace {
bool validTimelineCount(double value) {
	return value > 0.0 && value <= std::numeric_limits<int>::max() && std::trunc(value) == value;
}
}

void TimelineAnimationDescriptor::validateCameraCuts() const {
	if (cameraCuts.empty()) {
		return;
	}
	if (!validTimelineCount(framesCount) || !validTimelineCount(FPS)) {
		throw std::invalid_argument("CameraCuts require positive integer FramesCount and FPS");
	}
	int previousFrame = -1;
	for (const auto& cut : cameraCuts) {
		if (cut.frame < 0 || cut.frame >= static_cast<int>(framesCount)) {
			throw std::invalid_argument("CameraCuts frame outside [0, FramesCount): " + std::to_string(cut.frame));
		}
		if (cut.frame <= previousFrame) {
			throw std::invalid_argument("CameraCuts frames must increase strictly at frame " + std::to_string(cut.frame));
		}
		if (cut.objectId <= 0) {
			throw std::invalid_argument("Invalid CameraCuts ObjectId at frame " + std::to_string(cut.frame));
		}
		previousFrame = cut.frame;
	}
}

void TimelineAnimationDescriptor::validateSkeletalClips() const {
	if (skeletalClips.empty()) {
		return;
	}
	if (!validTimelineCount(framesCount) || !validTimelineCount(FPS)) {
		throw std::invalid_argument("SkeletalClips require positive integer FramesCount and FPS");
	}
	// Two consecutive clips may crossfade. Keep the authored order during serialization.
	std::map<int, std::vector<const SkeletalClipDescriptor*>> rangesByObject;
	for (const auto& clip : skeletalClips) {
		if (clip.objectId <= 0) {
			throw std::invalid_argument("Invalid SkeletalClips ObjectId: " + std::to_string(clip.objectId));
		}
		if (clip.startFrame < 0 || clip.startFrame >= clip.endFrame || clip.endFrame > static_cast<int>(framesCount)) {
			throw std::invalid_argument("Invalid SkeletalClips frame range for ObjectId " + std::to_string(clip.objectId));
		}
		const std::string_view path = clip.animationPath;
		const auto filename = path.substr(path.find_last_of("/\\") + 1);
		if (!filename.ends_with(".animation") || filename == ".animation") {
			throw std::invalid_argument("Expected SkeletalClips AnimationPath to a .animation asset for ObjectId " + std::to_string(clip.objectId));
		}
		rangesByObject[clip.objectId].push_back(&clip);
	}
	for (auto& [objectId, ranges] : rangesByObject) {
		std::ranges::sort(ranges, {}, &SkeletalClipDescriptor::startFrame);
		for (std::size_t i = 1; i < ranges.size(); ++i) {
			const auto& current = *ranges[i];
			const auto& previous = *ranges[i - 1];
			if (previous.ragdollOnEnd && current.startFrame <= previous.endFrame) {
				throw std::invalid_argument("RagdollOnEnd needs a gap before the next clip for ObjectId " + std::to_string(objectId));
			}
			if (current.startFrame == previous.startFrame || current.endFrame <= previous.endFrame) {
				throw std::invalid_argument("SkeletalClips must have increasing starts and ends for ObjectId " + std::to_string(objectId));
			}
			if (i >= 2 && current.startFrame < ranges[i - 2]->endFrame) {
				throw std::invalid_argument("More than two simultaneous SkeletalClips for ObjectId " + std::to_string(objectId));
			}
		}
	}
}

void TimelineAnimationDescriptor::validateAudioClips() const {
	if (audioClips.empty()) {
		return;
	}
	if (!validTimelineCount(framesCount) || !validTimelineCount(FPS)) {
		throw std::invalid_argument("AudioClips require positive integer FramesCount and FPS");
	}
	std::vector<std::pair<int, int>> ranges;
	ranges.reserve(audioClips.size());
	for (const auto& clip : audioClips) {
		if (clip.startFrame < 0 || clip.startFrame >= clip.endFrame || clip.endFrame > static_cast<int>(framesCount)) {
			throw std::invalid_argument("Invalid AudioClips frame range for " + clip.soundPath);
		}
		const std::string_view path = clip.soundPath;
		const auto filename = path.substr(path.find_last_of("/\\") + 1);
		if (!filename.ends_with(".sound") || filename == ".sound") {
			throw std::invalid_argument("Expected AudioClips SoundPath to a .sound asset at frame " + std::to_string(clip.startFrame));
		}
		if (!std::isfinite(clip.volume) || clip.volume < 0.0f) {
			throw std::invalid_argument("AudioClips Volume must be finite and nonnegative for " + clip.soundPath);
		}
		ranges.emplace_back(clip.startFrame, clip.endFrame);
	}
	std::sort(ranges.begin(), ranges.end());
	for (std::size_t i = 1; i < ranges.size(); ++i) {
		if (ranges[i].first < ranges[i - 1].second) {
			throw std::invalid_argument("Overlapping AudioClips at frame " + std::to_string(ranges[i].first));
		}
	}
}

void TimelineAnimationDescriptor::validateRanges() const {
	if (ranges.empty()) {
		return;
	}
	if (!validTimelineCount(framesCount) || !validTimelineCount(FPS)) {
		throw std::invalid_argument("Ranges require positive integer FramesCount and FPS");
	}
	std::set<std::string> names;
	for (const auto& range : ranges) {
		if (range.name.find_first_not_of(" \t\r\n") == std::string::npos || !names.insert(range.name).second) {
			throw std::invalid_argument("Ranges require unique, nonempty names: " + range.name);
		}
		if (range.startFrame < 0 || range.startFrame >= range.endFrame || range.endFrame > static_cast<int>(framesCount)) {
			throw std::invalid_argument("Invalid frame range for " + range.name);
		}
	}
}

std::optional<std::size_t> Animation::cameraCutIndex() const {
	const auto next = std::upper_bound(
		cameraCuts.begin(), cameraCuts.end(), curTime, [this](double time, const CameraCutDescriptor& cut) { return time < frameToTime(cut.frame); });
	if (next == cameraCuts.begin()) {
		return std::nullopt;
	}
	return static_cast<std::size_t>(next - cameraCuts.begin() - 1);
}

std::unique_ptr<Animation> Animation::createFromDescriptor(const TimelineAnimationDescriptor& desc, const TimelineTrackBinder& bindTrack) {
	desc.validateCameraCuts();
	desc.validateSkeletalClips();
	desc.validateAudioClips();
	desc.validateRanges();
	auto animation = std::make_unique<Animation>(static_cast<unsigned int>(desc.framesCount), static_cast<unsigned int>(desc.FPS), desc.isLooped);
	animation->trackDescriptors = desc.tracks;
	animation->cameraCuts = desc.cameraCuts;
	animation->skeletalClips = desc.skeletalClips;
	animation->audioClips = desc.audioClips;
	animation->mRanges = desc.ranges;

	for (const auto& [trackName, track] : desc.tracks) {
		AnimationProperty property;
		if (!bindTrack(track, trackName, property)) {
			LOG_WARNING << "Property animation: skipped track '" << trackName << "' (bind failed for " << track.componentName << '.'
						<< track.propertyName << ')';
			continue;
		}
		animation->addProperty(std::move(property));
	}

	for (const auto& trackFrames : desc.trackFrames) {
		const auto trackName = trackFrames.first;
		if (!animation->props.contains(trackName)) {
			continue;
		}
		for (const auto& frame : trackFrames.second) {
			// A descriptor already contains every key. Build fastAccess once after loading all tracks.
			animation->frames[frame.frame].try_emplace(trackName, frame.value);
			animation->curves[trackName][frame.frame] = frame.curve;
			animation->setSegmentInterpolation(trackName, frame.frame, frame.curveType);
		}
	}

	animation->init();
	return animation;
}

template <class... Ts> struct overloaded : Ts... {
	using Ts::operator()...;
};
template <class... Ts> overloaded(Ts...) -> overloaded<Ts...>;

namespace {

float lerpEulerDegrees(float from, float to, float progress) {
	float delta = to - from;
	while (delta > 180.f) {
		delta -= 360.f;
	}
	while (delta < -180.f) {
		delta += 360.f;
	}
	return from + delta * progress;
}

IKIGAI::MATH::Vector3f lerpVector3(const IKIGAI::MATH::Vector3f& from, const IKIGAI::MATH::Vector3f& to, float progress, bool eulerShortest) {
	if (eulerShortest) {
		return IKIGAI::MATH::Vector3f(
			lerpEulerDegrees(from.x, to.x, progress), lerpEulerDegrees(from.y, to.y, progress), lerpEulerDegrees(from.z, to.z, progress));
	}
	return IKIGAI::MATH::Vector3f(from.x + (to.x - from.x) * progress, from.y + (to.y - from.y) * progress, from.z + (to.z - from.z) * progress);
}

InterpolationType segmentTypeFor(const Animation& animation, const std::string& track, int startFrame, const AnimationProperty& property) {
	if (const auto trackIt = animation.segmentInterpolation.find(track); trackIt != animation.segmentInterpolation.end()) {
		if (const auto frameIt = trackIt->second.find(startFrame); frameIt != trackIt->second.end()) {
			return frameIt->second;
		}
	}
	return property.getInterpolationType();
}

float applySegmentEasing(InterpolationType type, const Curve& curve, float segmentTime) {
	if (type == InterpolationType::CUSTOM) {
		return evaluateAtTime(curve, segmentTime);
	}
	return getEasingOrLinear(type)(segmentTime);
}

} // namespace

void Animation::update(float dt) {
	update(dt, nullptr);
}
void Animation::update(float dt, std::vector<std::string>* markers) {
	if (animStatus == AnimationBase::Status::PAUSE || animStatus == AnimationBase::Status::STOP || !std::isfinite(dt)) {
		return;
	}
	if (!isInit) {
		init();
	}

	auto dispatchTimelineEvents = [&](double rangeStart, double rangeEnd, bool includeStart = false, bool includeEnd = true) {
		if (rangeEnd < rangeStart || (rangeEnd == rangeStart && !(includeStart && includeEnd))) {
			return false;
		}
		std::vector<std::pair<int, std::string>> events;
		for (const auto& property : props) {
			if (!property.second.isTimelineEventTrack()) {
				continue;
			}
			const auto keysIt = fastAccess.find(property.first);
			if (keysIt == fastAccess.end()) {
				continue;
			}
			for (const int frame : keysIt->second) {
				const double keyTime = frameToTime(frame);
				if ((keyTime > rangeStart || (includeStart && keyTime == rangeStart))
					&& (keyTime < rangeEnd || (includeEnd && keyTime == rangeEnd))) {
					if (const auto frameIt = frames.find(frame); frameIt != frames.end()) {
						if (const auto valueIt = frameIt->second.find(property.first); valueIt != frameIt->second.end()) {
							if (const auto* eventName = std::get_if<std::string>(&valueIt->second)) {
								events.emplace_back(frame, *eventName);
							}
						}
					}
				}
			}
		}
		// The map traversal already gives a deterministic track-name order for simultaneous keys.
		std::stable_sort(events.begin(), events.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
		for (const auto& [frame, eventName] : events) {
			if (markers && !eventName.empty()) {
				markers->push_back(eventName);
			}
			UTILS::ServiceManager::Get<EVENT::EventBroadcaster>().run(eventName, EVENT::EventBroadcaster::Payload {});
		}
		return !events.empty();
	};

	if (mPlaybackRange) {
		const double start = playbackStartSeconds();
		const double end = playbackEndSeconds();
		const double duration = end - start;
		if (duration <= 0.0 || dt <= 0.0f) {
			return;
		}
		// A scrub may leave the playhead outside the chosen range. Restart silently.
		if (curTime < start || curTime >= end) {
			curTime = start;
		}
		const double previous = curTime;
		const double next = previous + static_cast<double>(dt);
		if (next < end) {
			curTime = next;
			dispatchTimelineEvents(previous, curTime);
		}
		else if (isLooped) {
			const double remaining = next - end;
			const double wrappedTime = start + std::fmod(remaining, duration);
			curTime = wrappedTime;
			// A named range is half-open: never deliver the end marker, including at a wrap.
			dispatchTimelineEvents(previous, end, false, false);
			// Deliver the starting marker once for every entered iteration, even at an exact wrap.
			for (double cycles = std::floor(remaining / duration); cycles >= 1.0; --cycles) {
				if (!dispatchTimelineEvents(start, end, true, false)) {
					break;
				}
			}
			dispatchTimelineEvents(start, wrappedTime, true);
		}
		else {
			curTime = end;
			animStatus = Status::STOP;
			dispatchTimelineEvents(previous, end, false, false);
		}
		sampleProperties(true);
		return;
	}

	const double prevTime = curTime;
	curTime += static_cast<double>(dt);
	const double duration = getDurationSeconds();
	if (duration > 0.0 && curTime >= duration) {
		if (isLooped) {
			dispatchTimelineEvents(prevTime, duration);
			curTime = std::fmod(curTime, duration);
			dispatchTimelineEvents(0.0, curTime);
		}
		else {
			curTime = duration;
			animStatus = AnimationBase::Status::STOP;
			dispatchTimelineEvents(prevTime, duration);
		}
	}
	else {
		dispatchTimelineEvents(prevTime, curTime);
	}
	sampleProperties();
}

void Animation::seek(double seconds) {
	if (!std::isfinite(seconds)) {
		throw std::invalid_argument("Animation seek time must be finite");
	}
	if (!isInit) {
		init();
	}
	const double duration = getDurationSeconds();
	curTime = std::max(seconds, 0.0);
	if (curTime >= duration) {
		curTime = isLooped && duration > 0.0 ? std::fmod(curTime, duration) : duration;
	}
	sampleProperties(true);
}

void Animation::sampleProperties(bool holdLastKey) {
	curState.clear();
	for (auto& property : props) {
		if (property.second.isTimelineEventTrack()) {
			continue;
		}
		const auto keysIt = fastAccess.find(property.first);
		if (keysIt == fastAccess.end() || keysIt->second.empty()) {
			continue;
		}
		const auto& keys = keysIt->second;
		if (holdLastKey && curTime >= frameToTime(keys.back())) {
			const auto& value = frames.at(keys.back()).at(property.first);
			if (!std::holds_alternative<std::string>(value)) {
				curState[property.first] = value;
			}
			continue;
		}
		for (std::size_t i = 0; i + 1 < keys.size(); ++i) {
			const int startFrame = keys[i];
			const int endFrame = keys[i + 1];
			const double startTime = frameToTime(startFrame);
			const double endTime = frameToTime(endFrame);
			if (curTime < startTime || curTime > endTime) {
				continue;
			}
			const double segmentDuration = endTime - startTime;
			float progress = segmentDuration > 0.0 ? static_cast<float>((curTime - startTime) / segmentDuration) : 1.f;
			progress = std::clamp(progress, 0.f, 1.f);

			const auto segmentType = segmentTypeFor(*this, property.first, startFrame, property.second);
			const auto& curve = curves.at(property.first).at(startFrame);
			progress = applySegmentEasing(segmentType, curve, progress);

			std::visit(
				overloaded { [this, &property, startFrame, endFrame, progress](const float&) {
								const auto* val1 = std::get_if<float>(&frames.at(startFrame).at(property.first));
								const auto* val2 = std::get_if<float>(&frames.at(endFrame).at(property.first));
								if (val1 && val2) {
									curState[property.first] = linearFunc(*val1, *val2, progress);
								}
							},
				[this, &property, startFrame, endFrame, progress](const int&) {
					const auto* val1 = std::get_if<int>(&frames.at(startFrame).at(property.first));
					const auto* val2 = std::get_if<int>(&frames.at(endFrame).at(property.first));
					if (val1 && val2) {
						curState[property.first] = linearFunc(*val1, *val2, progress);
					}
				},
				[this, &property, startFrame, endFrame, progress](const bool&) {
					const auto* val1 = std::get_if<bool>(&frames.at(startFrame).at(property.first));
					const auto* val2 = std::get_if<bool>(&frames.at(endFrame).at(property.first));
					if (val1 && val2) {
						curState[property.first] = linearFunc(*val1, *val2, progress);
					}
				},
				[this, &property, startFrame, endFrame, progress](const MATH::Vector2f&) {
					const auto* val1 = std::get_if<MATH::Vector2f>(&frames.at(startFrame).at(property.first));
					const auto* val2 = std::get_if<MATH::Vector2f>(&frames.at(endFrame).at(property.first));
					if (val1 && val2) {
						curState[property.first] = MATH::Vector2f(linearFunc(val1->x, val2->x, progress), linearFunc(val1->y, val2->y, progress));
					}
				},
				[this, &property, startFrame, endFrame, progress](const MATH::Vector3f&) {
					const auto* val1 = std::get_if<MATH::Vector3f>(&frames.at(startFrame).at(property.first));
					const auto* val2 = std::get_if<MATH::Vector3f>(&frames.at(endFrame).at(property.first));
					if (val1 && val2) {
						curState[property.first] = lerpVector3(*val1, *val2, progress, property.second.getEulerShortestPath());
					}
				},
				[this, &property, startFrame, endFrame, progress](const MATH::Vector4f&) {
					const auto* val1 = std::get_if<MATH::Vector4f>(&frames.at(startFrame).at(property.first));
					const auto* val2 = std::get_if<MATH::Vector4f>(&frames.at(endFrame).at(property.first));
					if (val1 && val2) {
						curState[property.first] = MATH::Vector4f(linearFunc(val1->x, val2->x, progress), linearFunc(val1->y, val2->y, progress),
							linearFunc(val1->z, val2->z, progress), linearFunc(val1->w, val2->w, progress));
					}
				},
				[](const std::string&) {}, [](const auto&) {} },
				frames.at(startFrame).at(property.first));
			break;
		}
	}

	for (auto& value : curState) {
		props.at(value.first).set(value.second);
	}
}

void Animation::play() {
	if (mPlaybackRange && (curTime < playbackStartSeconds() || curTime >= playbackEndSeconds())) {
		seek(playbackStartSeconds());
	}
	else if (animStatus == Status::STOP && curTime >= getDurationSeconds()) {
		seek(0.0);
	}
	animStatus = AnimationBase::Status::PLAY;
}

void Animation::stop() {
	curTime = playbackStartSeconds();
	animStatus = AnimationBase::Status::STOP;
}

void Animation::pause() {
	animStatus = AnimationBase::Status::PAUSE;
}

// State Machine

StateMachine::Builder::Builder() = default;

StateMachine::Builder& StateMachine::Builder::addState(StateType newState, std::unique_ptr<AnimationBase> anim) {
	if (states.find(newState) == states.end()) {
		states[newState] = std::vector<std::unique_ptr<AnimationBase>>();
	}
	states.at(newState).push_back(std::move(anim));
	return *this;
}
StateMachine::Builder& StateMachine::Builder::setStartState(StateType state) {
	start = state;
	return *this;
}

StateMachine::Builder& StateMachine::Builder::addEdge(StateType from, StateType to, std::function<bool()> act) {
	if (stateGraph.find(from) == stateGraph.end()) {
		stateGraph[from] = Edges();
	}
	stateGraph[from].push_back(Edge { to, act });
	return *this;
}

StateMachine StateMachine::Builder::build() {
	StateMachine stateMachine;
	stateMachine.states = std::move(states);
	stateMachine.stateGraph = std::move(stateGraph);
	stateMachine.setStartState(start);
	return std::move(stateMachine);
}

StateMachine::StateMachine() = default;

void StateMachine::setStartState(StateType state) {
	startState = state;
}

void StateMachine::setState(StateType state) {
	currentState = state;
	for (auto& anim : states.at(currentState)) {
		anim->play();
	}
}

void StateMachine::update(float dt) {
	if (status != Status::PLAY) {
		return;
	}
	for (auto& anim : states.at(currentState)) {
		anim->update(dt);
	}
	if (stateGraph.find(currentState) == stateGraph.end()) {
		return;
	}
	for (auto& s : stateGraph.at(currentState)) {
		if (s.condition()) {
			for (auto& anim : states.at(currentState)) {
				anim->stop();
			}
			currentState = s.type;
			for (auto& anim : states.at(currentState)) {
				anim->play();
			}
			break;
		}
	}
}

void StateMachine::play() {
	currentState = startState;
	status = Status::PLAY;
}

void StateMachine::stop() {
	status = Status::STOP;
	currentState = startState;
}

void StateMachine::pause() {
	status = Status::PAUSE;
}

StateMachine::StateType StateMachine::getCurState() const {
	return currentState;
}

StateMachine::StateType StateMachine::getStartState() const {
	return startState;
}

StateMachine::Status StateMachine::getStatus() const {
	return status;
}
