#include "directionalSpriteAnimationComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "coreModule/ecs/object.h"
#include "directionalSpriteComponent.h"
#include "utilsModule/log/logger.h"
#include <cmath>
namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<DirectionalSpriteAnimationComponent>();
}
DirectionalSpriteAnimationComponent::DirectionalSpriteAnimationComponent(UTILS::Ref<ECS::Object> owner)
	: DirectionalSpriteAnimationComponent(owner, Descriptor {}) { }
DirectionalSpriteAnimationComponent::DirectionalSpriteAnimationComponent(UTILS::Ref<ECS::Object> owner, const Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(descriptor) {
	__NAME__ = "DirectionalSpriteAnimationComponent";
	mSettings.Type = GetType<DirectionalSpriteAnimationComponent>();
}
DirectionalSpriteAnimationComponent::Descriptor DirectionalSpriteAnimationComponent::getDescriptor() const {
	return mSettings;
}
bool DirectionalSpriteAnimationComponent::play(const std::string& clip) {
	const auto* sprite = obj->getWorld().getComponentManager()->tryGetComponent<DirectionalSpriteComponent>(obj->getID());
	if (!sprite) {
		return false;
	}
	auto index = sprite->findClip(clip);
	if (!index) {
		return false;
	}
	if (mInitialized && mClip == *index) {
		return true;
	}
	// Preserve normalized gait phase across clips of different lengths.
	const double previous = sprite->duration(mClip);
	mTime = previous > 0 ? mTime / previous * sprite->duration(*index) : 0;
	mClip = *index;
	mInitialized = true;
	return true;
}
void DirectionalSpriteAnimationComponent::advance(double seconds) {
	const auto* sprite = obj->getWorld().getComponentManager()->tryGetComponent<DirectionalSpriteComponent>(obj->getID());
	if (!sprite) {
		return;
	}
	if (!mInitialized && !play(mSettings.Clip)) {
		LOG_WARNING << "Unknown directional sprite clip: " << mSettings.Clip;
		mInitialized = true;
	}
	const double length = sprite->duration(mClip);
	if (length > 0 && std::isfinite(mSettings.Speed)) {
		mTime = std::fmod(mTime + seconds * mSettings.Speed, length);
		if (mTime < 0) {
			mTime += length;
		}
	}
}
}
