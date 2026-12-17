#pragma once

#include <vector>

namespace IKIGAI::ANIMATION {
class Animation;
}

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}

namespace IKIGAI::ECS {
class TimelineSkeletalPlayback {
public:
	TimelineSkeletalPlayback(SCENE_SYSTEM::Scene& scene, const ANIMATION::Animation& animation);
	~TimelineSkeletalPlayback();
	TimelineSkeletalPlayback(const TimelineSkeletalPlayback&) = delete;
	TimelineSkeletalPlayback& operator=(const TimelineSkeletalPlayback&) = delete;

	bool sample(double seconds, bool playing = false);
	void release();

private:
	struct Actor;
	std::vector<Actor> mActors;
};
} // namespace IKIGAI::ECS
