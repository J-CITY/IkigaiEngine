#include "propertyAnimationComponent.h"

#include "coreModule/ecs/animationTimelineBind.h"
#include "coreModule/ecs/componentCatalog.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/scene.h"
#include "utilsModule/log/logger.h"
#include "utilsModule/serialization/typedDescriptor.h"

using namespace IKIGAI;
using namespace IKIGAI::ECS;

PropertyAnimationComponent::PropertyAnimationComponent(UTILS::Ref<ECS::Object> obj)
	: ComponentBase(obj) {
	__NAME__ = "PropertyAnimationComponent";
}

PropertyAnimationComponent::PropertyAnimationComponent(UTILS::Ref<ECS::Object> obj, const Descriptor& descriptor)
	: ComponentBase(obj)
	, mTimelinePath(descriptor.TimelinePath)
	, mPlayOnStart(descriptor.PlayOnStart)
	, mLoopOverride(descriptor.LoopOverride)
	, mLoop(descriptor.Loop)
	, mTimelineEvents(descriptor.TimelineEvents) {
	__NAME__ = "PropertyAnimationComponent";
}

PropertyAnimationComponent::Descriptor PropertyAnimationComponent::getDescriptor() const {
	Descriptor descriptor;
	descriptor.Type = GetType<PropertyAnimationComponent>();
	descriptor.TimelinePath = mTimelinePath;
	descriptor.PlayOnStart = mPlayOnStart;
	descriptor.LoopOverride = mLoopOverride;
	descriptor.Loop = mLoop;
	descriptor.TimelineEvents = mTimelineEvents;
	return descriptor;
}

void PropertyAnimationComponent::rebuildRuntimeAnimation() {
	releaseCamera();
	mAudioPlayback.reset();
	mSkeletalPlayback.reset();
	mPoseUnavailable = false;
	mCutCameras.clear();
	mAnimation.reset();
	mLoaded = false;
	if (mTimelinePath.empty()) {
		return;
	}

	auto& fileSystem = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
	if (!fileSystem.isFileExist(mTimelinePath)) {
		LOG_WARNING << "PropertyAnimationComponent: timeline asset not found: " << mTimelinePath;
		return;
	}
	const auto file = fileSystem.getFile(mTimelinePath);
	if (!file) {
		LOG_WARNING << "PropertyAnimationComponent: failed to open timeline: " << mTimelinePath;
		return;
	}

	try {
		const auto descriptor = DATA::readDescriptor<ANIMATION::TimelineAnimationDescriptor>(nlohmann::json::parse(file->readStr()));
		auto animation = ANIMATION::Animation::createFromDescriptor(descriptor, makeTimelineTrackBinder(obj->getWorld()));
		auto* scene = obj->getScene();
		if (!animation->skeletalClips.empty()) {
			if (!scene) {
				throw std::invalid_argument("SkeletalClips requires a scene");
			}
			mSkeletalPlayback = std::make_unique<TimelineSkeletalPlayback>(*scene, *animation);
		}
		std::vector<UTILS::WeakPtr<CameraComponent>> cameras;
		cameras.reserve(descriptor.cameraCuts.size());
		for (const auto& cut : descriptor.cameraCuts) {
			auto camera = obj->getWorld().getComponentManager()->getComponent<CameraComponent>(Entity(Entity::ID(cut.objectId)));
			if (!camera || !scene || camera->obj->getScene() != scene) {
				throw std::invalid_argument("CameraCuts requires a CameraComponent in this scene on object " + std::to_string(cut.objectId)
					+ " at frame " + std::to_string(cut.frame));
			}
			cameras.push_back(std::move(camera));
		}
		if (!animation->audioClips.empty()) {
			mAudioPlayback = std::make_unique<TimelineAudioPlayback>(*animation);
		}
		mCutCameras = std::move(cameras);
		mAnimation = std::move(animation);
	} catch (const std::exception& ex) {
		mSkeletalPlayback.reset();
		LOG_ERROR << "PropertyAnimationComponent: invalid timeline at " << mTimelinePath << ": " << ex.what();
		return;
	}

	if (mLoopOverride) {
		mAnimation->setLooped(mLoop);
	}
	mLoaded = true;
}

void PropertyAnimationComponent::onEnable() {
	rebuildRuntimeAnimation();
	if (mPlayOnStart && mAnimation) {
		// Scene loading can enable objects before the first update on the game thread.
		// Apply the starting pose now and let advance() start the sound.
		mAnimation->play();
		applyTimelineFrame();
	}
}

void PropertyAnimationComponent::onDisable() {
	stop();
}

void PropertyAnimationComponent::play() {
	if (!mAnimation) {
		rebuildRuntimeAnimation();
	}
	if (mAnimation) {
		mAnimation->play();
		applyTimelineFrame();
		syncAudio();
	}
}

void PropertyAnimationComponent::pause() {
	if (mAnimation) {
		mAnimation->pause();
		syncAudio();
	}
}

void PropertyAnimationComponent::stop() {
	releaseCamera();
	if (mAudioPlayback) {
		mAudioPlayback->release();
	}
	if (mSkeletalPlayback) {
		mSkeletalPlayback->release();
	}
	if (mAnimation) {
		mAnimation->stop();
	}
}

void PropertyAnimationComponent::seek(double seconds) {
	if (!mAnimation) {
		rebuildRuntimeAnimation();
	}
	if (mAnimation) {
		if (mSkeletalPlayback) {
			mSkeletalPlayback->release();
		}
		mAnimation->seek(seconds);
		// Seeking a stopped timeline previews the frame until play or stop.
		if (mAnimation->getStatus() == ANIMATION::AnimationBase::Status::STOP) {
			mAnimation->pause();
		}
		applyTimelineFrame();
		syncAudio(true);
	}
}

void PropertyAnimationComponent::advance(float seconds) {
	if (mAnimation) {
		const bool advancing = isPlaying() && seconds > 0.f;
		const bool wrapped = advancing && mAnimation->getLooped() && mAnimation->curTime + seconds >= mAnimation->getDurationSeconds();
		if (wrapped && mSkeletalPlayback) {
			mSkeletalPlayback->release();
		}
		mAnimation->update(seconds);
		applyTimelineFrame(advancing);
		syncAudio(wrapped);
	}
}

void PropertyAnimationComponent::syncAudio(bool seek) {
	if (!mAudioPlayback) {
		return;
	}
	if (mAnimation->getStatus() == ANIMATION::AnimationBase::Status::STOP) {
		mAudioPlayback->release();
		return;
	}
	mAudioPlayback->sample(mAnimation->curTime, isPlaying(), seek);
}

void PropertyAnimationComponent::applyTimelineFrame(bool advancing) {
	if (mSkeletalPlayback) {
		if (mAnimation->getStatus() == ANIMATION::AnimationBase::Status::STOP) {
			if (advancing) {
				// Sample the exclusive end once. Explicit stop() also resets any simulation we started.
				mSkeletalPlayback->sample(mAnimation->curTime, true);
			}
		}
		else {
			const bool available = mSkeletalPlayback->sample(mAnimation->curTime, advancing);
			if (!available && !mPoseUnavailable) {
				LOG_WARNING << "Timeline actor unavailable or pose already controlled: " << mTimelinePath;
			}
			mPoseUnavailable = !available;
		}
	}
	if (mCutCameras.empty()) {
		return;
	}
	auto* scene = obj->getScene();
	const auto index = mAnimation->cameraCutIndex();
	if (!scene || mAnimation->getStatus() == ANIMATION::AnimationBase::Status::STOP || !index || !mCutCameras[*index]) {
		releaseCamera();
		return;
	}
	mOwnsCamera = scene->setCameraOverride(obj.get(), mCutCameras[*index]);
}

void PropertyAnimationComponent::releaseCamera() {
	if (mOwnsCamera && obj->getScene()) {
		obj->getScene()->clearCameraOverride(obj->getID());
	}
	mOwnsCamera = false;
}

bool PropertyAnimationComponent::isPlaying() const {
	return mAnimation && mAnimation->getStatus() == ANIMATION::AnimationBase::Status::PLAY;
}

ANIMATION::Animation* PropertyAnimationComponent::getRuntimeAnimation() {
	return mAnimation.get();
}

const ANIMATION::Animation* PropertyAnimationComponent::getRuntimeAnimation() const {
	return mAnimation.get();
}

namespace {
[[maybe_unused]] const bool kRegisterComponents = [] {
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::PropertyAnimationComponent>();
	return true;
}();
}
