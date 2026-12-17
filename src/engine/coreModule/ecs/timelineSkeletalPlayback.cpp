#include "timelineSkeletalPlayback.h"

#include "components/skeletalComponent.h"
#include "resourceModule/jsonLoader.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/skeletonAnimationManager.h"
#include "sceneModule/scene.h"
#include "skeletalModule/animationBlend.h"
#include "skeletalModule/animationInstance.h"
#include "utilsModule/animation.h"

#if USE_PHYSICS_3D
#include "components/ragdollComponent.h"
#endif

#include <algorithm>
#include <cmath>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>

namespace IKIGAI::ECS {
namespace {
	struct Clip {
		double startSeconds = 0.0;
		double endSeconds = 0.0;
		std::shared_ptr<SKELETON::AnimSample> pose {};
		bool ragdollOnEnd = false;

		SKELETON::Pose* sample(double seconds) const {
			pose->seek(static_cast<float>(seconds - startSeconds));
			return pose->getPose();
		}
	};

	// The timeline owns the clock. Sampling either direction must give the same pose.
	class CrossfadePose final : public SKELETON::IAnimationPlayable {
	public:
		explicit CrossfadePose(const std::shared_ptr<SKELETON::Skeleton>& skeleton)
			: mBlend(skeleton) { }

		void sample(const Clip& outgoing, const Clip& incoming, double seconds) {
			const auto t = static_cast<float>((seconds - incoming.startSeconds) / (outgoing.endSeconds - incoming.startSeconds));
			const float weight = t * t * (3.f - 2.f * t);
			const auto* result = mBlend.blend(outgoing.sample(seconds), incoming.sample(seconds), weight);
			mPose.numKeyframes = result->numKeyframes;
			std::copy_n(result->keyframes, result->numKeyframes, mPose.keyframes);
		}

		void update(float) override { }
		SKELETON::Pose* getPose() override {
			return &mPose;
		}
		std::unique_ptr<SKELETON::IAnimationPlayable> clone() const override {
			return std::make_unique<CrossfadePose>(*this);
		}

	private:
		SKELETON::AnimBlend mBlend;
		SKELETON::Pose mPose {};
	};

	std::shared_ptr<SKELETON::AnimSample> loadPose(const std::string& path, const SkeletalComponent& component) {
		using Loader = RESOURCES::SkeletonAnimationLoader;
		const auto normalized = Loader::NormalizePath(path);
		const auto descriptor = UTILS::FromJson<RENDER::AnimationResource>(normalized);
		if (descriptor.isErr()) {
			throw std::invalid_argument(descriptor.unwrapErr().text);
		}
		const auto& resource = descriptor.unwrap();
		if (resource.skeletonPath.empty()
			|| Loader::NormalizePath(resource.skeletonPath) != Loader::NormalizePath(component.getDescriptor().SkeletalPath)) {
			throw std::invalid_argument("SkeletonPath does not match the actor's skeleton");
		}
		if (resource.additive) {
			throw std::invalid_argument("An additive clip cannot supply a full pose");
		}
		auto animation = RESOURCES::ServiceManager::Get<Loader>().loadResource(normalized);
		if (!animation) {
			throw std::invalid_argument("Animation resource unavailable");
		}
		auto pose = std::make_shared<SKELETON::AnimSample>(component.getSkeleton(), animation);
		pose->setLooping(false);
		return pose;
	}
}

struct TimelineSkeletalPlayback::Actor {
	int objectId = -1;
	UTILS::WeakPtr<SkeletalComponent> component {};
	std::shared_ptr<SKELETON::Skeleton> skeleton {};
	std::vector<Clip> clips {};
	std::shared_ptr<CrossfadePose> crossfade {};
	const SKELETON::IAnimationPlayable* activePose = nullptr;
	const Clip* sampledClip = nullptr;

#if USE_PHYSICS_3D
	UTILS::WeakPtr<RagdollComponent> ragdoll {};
	bool handedOff = false;
#endif

	void release(bool resetSimulation = false) {
#if USE_PHYSICS_3D
		if (ragdoll) {
			if (handedOff && resetSimulation) {
				ragdoll->release();
				handedOff = false;
			}
			ragdoll->clearTimelinePose(activePose);
		}
#endif
		if (component && activePose) {
			component->clearPoseOverride(activePose);
		}
		activePose = nullptr;
		sampledClip = nullptr;
	}

	bool sample(double seconds, bool playing) {
		const auto after = std::ranges::upper_bound(clips, seconds, {}, &Clip::startSeconds);
		const auto* clip = after == clips.begin() ? nullptr : &*std::prev(after);
		const bool inClip = clip && seconds < clip->endSeconds;
#if USE_PHYSICS_3D
		if (ragdoll && handedOff) {
			if (!inClip) {
				return true;
			}
			// A later clip takes control after the transform tracks for this frame ran.
			ragdoll->release(true);
			handedOff = false;
			release();
		}
		if (ragdoll && ragdoll->state() == RagdollState::Simulated) {
			release();
			return true;
		}
		if (!inClip && clip && clip->ragdollOnEnd && playing && sampledClip == clip) {
			if (!component || !ragdoll || !component->getObject().isAlive() || !component->getObject().getIsActive()
				|| component->getSkeleton() != skeleton || component->sourcePlayable(nullptr) != activePose || ragdoll->mTimelinePose != activePose) {
				return false;
			}
			ragdoll->activate();
			handedOff = true;
			return true;
		}
#endif
		if (!inClip) {
			release();
			return true;
		}
		if (!component || !component->getObject().isAlive() || !component->getObject().getIsActive() || component->getSkeleton() != skeleton) {
			return false;
		}
		const auto* owner = component->sourcePlayable(nullptr);
		if (owner && owner != activePose) {
			return false;
		}
		const auto current = std::prev(after);
		std::shared_ptr<SKELETON::IAnimationPlayable> output;
		if (current != clips.begin() && seconds < std::prev(current)->endSeconds) {
			crossfade->sample(*std::prev(current), *clip, seconds);
			output = crossfade;
		}
		else {
			clip->sample(seconds);
			output = clip->pose;
		}
		if (owner != output.get()) {
			release();
			component->setPoseOverride(output);
			activePose = output.get();
		}
		sampledClip = clip;
#if USE_PHYSICS_3D
		if (ragdoll && !ragdoll->settings.Definition.empty()) {
			ragdoll->recordTimelinePose(*output, seconds);
		}
#endif
		return true;
	}
};

TimelineSkeletalPlayback::TimelineSkeletalPlayback(SCENE_SYSTEM::Scene& scene, const ANIMATION::Animation& animation) {
	for (const auto& clip : animation.skeletalClips) {
		const auto context = "SkeletalClips ObjectId " + std::to_string(clip.objectId) + " (" + clip.animationPath + "): ";
		auto actor = std::find_if(mActors.begin(), mActors.end(), [&](const Actor& candidate) { return candidate.objectId == clip.objectId; });
		if (actor == mActors.end()) {
			const auto object = scene.findObjectByID(Entity(Entity::ID(clip.objectId)));
			if (!object || !object->isAlive()) {
				throw std::invalid_argument(context + "Actor not found");
			}
			const auto component = object->getComponent<SkeletalComponent>();
			const auto skeleton = component ? component->getSkeleton() : nullptr;
			if (!skeleton || skeleton->getNumJolts() <= 0 || skeleton->getNumJolts() > MAXBONES) {
				throw std::invalid_argument(context + "Actor has no usable skeleton");
			}
			mActors.push_back(Actor { clip.objectId, component, skeleton });
			actor = std::prev(mActors.end());
#if USE_PHYSICS_3D
			actor->ragdoll = object->getComponent<RagdollComponent>();
			if (actor->ragdoll && actor->ragdoll->settings.StartSimulated) {
				throw std::invalid_argument(context + "StartSimulated conflicts with Timeline animation");
			}
#endif
		}
		if (clip.ragdollOnEnd) {
#if USE_PHYSICS_3D
			if (!actor->ragdoll || actor->ragdoll->settings.Definition.empty()) {
				throw std::invalid_argument(context + "RagdollOnEnd requires a configured RagdollComponent");
			}
#else
			throw std::invalid_argument(context + "RagdollOnEnd requires 3D physics");
#endif
		}
		try {
			actor->clips.push_back({ animation.frameToTime(clip.startFrame), animation.frameToTime(clip.endFrame),
				loadPose(clip.animationPath, *actor->component), clip.ragdollOnEnd });
		} catch (const std::exception& error) {
			throw std::invalid_argument(context + error.what());
		}
	}
	for (auto& actor : mActors) {
		std::ranges::sort(actor.clips, {}, &Clip::startSeconds);
		if (std::adjacent_find(actor.clips.begin(), actor.clips.end(), [](const Clip& a, const Clip& b) { return a.endSeconds > b.startSeconds; })
			!= actor.clips.end()) {
			actor.crossfade = std::make_shared<CrossfadePose>(actor.skeleton);
		}
	}
}

TimelineSkeletalPlayback::~TimelineSkeletalPlayback() {
	release();
}

bool TimelineSkeletalPlayback::sample(double seconds, bool playing) {
	if (!std::isfinite(seconds)) {
		release();
		return false;
	}
	bool available = true;
	for (auto& actor : mActors) {
		if (!actor.sample(seconds, playing)) {
			actor.release();
			available = false;
		}
	}
	return available;
}

void TimelineSkeletalPlayback::release() {
	for (auto& actor : mActors) {
		actor.release(true);
	}
}
} // namespace IKIGAI::ECS
