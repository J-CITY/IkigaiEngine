#pragma once

#include "skeleton.h"

#include "iAnimationPlayable.h"

namespace IKIGAI::SKELETON {
// Only snapshots that cannot be reloaded in place may share sampled poses.
enum class PoseSharing { Disabled, Immutable };

class AnimSample : public IAnimationPlayable {
public:
	AnimSample(std::shared_ptr<Skeleton> skeleton, std::shared_ptr<Animation> animation, PoseSharing sharing = PoseSharing::Disabled);
	~AnimSample() override;
	void update(float dt) override;
	Pose* getPose() override;
	std::unique_ptr<IAnimationPlayable> clone() const override;

	void setPlaybackRate(float rate);
	float playbackRate();
	void setLooping(bool value) { mLooping = value; }
	void seek(float seconds);
	float duration() const;
	float time() const { return static_cast<float>(mGlobalTime); }
	bool finished() const { return !mLooping && time() >= duration(); }

private:
	MATH::Vector3f interpolateTranslation(const MATH::Vector3f& a, const MATH::Vector3f& b, float t);
	MATH::Vector3f interpolateScale(const MATH::Vector3f& a, const MATH::Vector3f& b, float t);
	MATH::QuaternionF interpolateRotation(const MATH::QuaternionF& a, const MATH::QuaternionF& b, float t);
	uint32_t findTranslationKey(const std::vector<TranslationKey>& translations, double ticks);
	uint32_t findRotationKey(const std::vector<RotationKey>& rotations, double ticks);
	uint32_t findScaleKey(const std::vector<ScaleKey>& scale, double ticks);

private:
	double mGlobalTime;
	double mLocalTime;
	float mLocalTimeNormalized;
	std::shared_ptr<Skeleton> mSkeleton;
	std::shared_ptr<Animation> mAnimation;
	float mPlaybackRate;
	Pose mPose {};
	bool mLooping = true;
	PoseSharing mSharing = PoseSharing::Disabled;
};
}
