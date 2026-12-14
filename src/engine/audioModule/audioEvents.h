#pragma once
#include "audioSource.h"
#include <chrono>
#include <functional>
#include <unordered_map>
#include <vector>

namespace IKIGAI::AUDIO {
// One-shot and music ownership lives here, independently of scene emitters.
// Commands, follow callbacks and collection all run on the game thread.
class AudioEvents {
public:
	using Id = uint32_t;
	using Follow = std::function<std::optional<MATH::Vector3f>()>;
	struct Event {
		Id id = 0;
		std::shared_ptr<SoundResource> voice {};
		Follow follow {};
		bool music = false;
	};
	static AudioEvents& instance();
	Id playOneShot(const SoundResource& clip, std::optional<MATH::Vector3f> position = {}, Follow follow = {});
	Id speak(const std::string& text);
	Id music(const SoundResource& clip, double fadeSeconds);
	bool stop(Id id);
	void clear();
	void update();
	const auto& events() const {
		return mEvents;
	}
	size_t rejected() const {
		return mRejected;
	}
	size_t stolen() const {
		return mStolen;
	}

private:
	using Clock = std::chrono::steady_clock;
	Id start(std::shared_ptr<SoundResource> voice, Follow follow, bool music);
	std::vector<Event> mEvents {};
	std::unordered_map<std::string, Clock::time_point> mCooldowns {};
	Id mNext = 1;
	size_t mRejected = 0;
	size_t mStolen = 0;
};
}
