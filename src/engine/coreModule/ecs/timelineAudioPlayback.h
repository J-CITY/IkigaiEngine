#pragma once

#include <cstddef>
#include <vector>

namespace IKIGAI::ANIMATION {
class Animation;
}

namespace IKIGAI::ECS {
class TimelineAudioPlayback {
public:
	explicit TimelineAudioPlayback(const ANIMATION::Animation& animation);
	~TimelineAudioPlayback();
	TimelineAudioPlayback(const TimelineAudioPlayback&) = delete;
	TimelineAudioPlayback& operator=(const TimelineAudioPlayback&) = delete;

	void sample(double seconds, bool playing, bool seek = false);
	void setVolume(std::size_t clipIndex, float volume);
	void release();

private:
	struct Clip;
	std::vector<Clip> mClips;
	Clip* mActive = nullptr;
	double mPreviousSeconds = 0.0;
	double mNextClockCheck = 0.0;
};
} // namespace IKIGAI::ECS
