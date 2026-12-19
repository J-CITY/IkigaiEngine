#pragma once
#include "animationBlend.h"
#include "animationInstance.h"
#include "motionMatching.h"
#include <functional>
#include <limits>
#include <optional>

namespace IKIGAI::SKELETON::MOTION {
struct Source {
	std::string name {};
	Role role = Role::Idle;
	float speed = 0.f;
	std::vector<uint8_t> bytes {};
};
struct Input {
	MATH::Vector3f velocity {};
	MATH::Vector3f wish {};
	float headingDegrees = 0.f;
	float desiredDegrees = 0.f;
	float fixedDt = 1.f / 60.f;
	size_t filter = 0;
	MATH::Vector3f origin {};
	std::function<float(MATH::Vector3f, MATH::Vector3f)> sweep {};
};
struct Ranked {
	Match match { {}, std::numeric_limits<float>::infinity() };
	Weights contributions { 0.f, 0.f, 0.f };
};
struct Decision {
	std::array<Ranked, 3> best {};
	std::array<PathPoint, 3> future {};
	float continuation = std::numeric_limits<float>::infinity();
	bool switched = false;
	size_t tested = 0;
	size_t pruned = 0;
	size_t skippedClips = 0;
};

class Player {
public:
	using Read = std::function<std::vector<uint8_t>(const std::string&)>;
	Player(std::shared_ptr<Skeleton> skeleton, const std::string& profile, const Read& read, std::span<const std::string> filters, float units);
	std::optional<uint8_t> contactMask() const;
	bool profiled() const {
		return bool(mProfile);
	}
	size_t clipCount() const {
		return mTracks.size();
	}

	Player(
		std::shared_ptr<Skeleton> skeleton, std::span<const uint8_t> bytes, std::span<const Source> sources, std::array<int, 3> joints, float units);
	void reset();
	void releaseTo(Pose& pose, float dt);
	const Pose& update(const Input& input, float dt, const Pose& fallback);
	bool active() const {
		return mActive;
	}
	std::vector<MATH::Vector3f> previewJoints(const Candidate& candidate) const;
	const Decision& decision() const {
		return mDecision;
	}
	const std::string& name(size_t clip) const {
		return mTracks.at(clip).name;
	}
	size_t currentClip() const {
		return mClip;
	}
	float seconds() const {
		return mTime;
	}
	float rate() const {
		return mRate;
	}

private:
	struct Profile;
	std::shared_ptr<Profile> mProfile {};
	const Pose& updateProfile(const Input&, float, const Pose&);
	void resetProfile();
	struct Track {
		std::string name {};
		Role role = Role::Idle;
		Gait gait = Gait::Stand;
		float speed = 0.f;
		MATH::Vector3f entryDirection {};
		MATH::Vector3f exitDirection {};
		float exitDistance = 0.f;
		size_t begin = 0;
		size_t end = 0;
		std::unique_ptr<AnimSample> sample {};
	};
	void search(const Input& input);
	Features query(const Input& input, size_t& continuation) const;
	MATH::Vector3f displacement(size_t row) const;
	void rank(const Features& features, const Input& input, size_t continuation, Role role, Gait filter, bool sprint);
	Frame frame(const Pose& pose) const;
	std::shared_ptr<Skeleton> mSkeleton {};
	Database mDatabase {};
	std::vector<Track> mTracks {};
	std::array<int, 3> mJoints {};
	float mUnits = 1.f;
	AnimBlend mBlend;
	Pose mOutgoing {};
	Pose mPose {};
	Decision mDecision {};
	Input mLastQuery {};
	bool mActive = false;
	size_t mClip = 0;
	float mTime = 0.f;
	float mAge = 0.f;
	float mElapsed = 0.f;
	float mRate = 1.f;
	float mReleaseDuration = .09f;
	float mRelease = 0.f;
};
}
