#if USE_AI
#include "stimulusComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include <cmath>
#include <stdexcept>
namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<StimulusComponent>();
}
StimulusComponent::StimulusComponent(UTILS::Ref<Object> owner)
	: StimulusComponent(owner, Descriptor {}) { }
StimulusComponent::StimulusComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<StimulusComponent>();
	const auto& s = mSettings;
	if (!std::isfinite(s.Height) || !std::isfinite(s.NoiseRadius) || s.NoiseRadius < 0) {
		throw std::invalid_argument("Invalid stimulus");
	}
}

void StimulusComponent::emit(float radius, float duration) {
	if (!std::isfinite(radius) || !std::isfinite(duration) || radius < 0 || duration < 0) {
		throw std::invalid_argument("Invalid noise");
	}
	mRadius = radius;
	mRemaining = duration;
}
float StimulusComponent::sample(float dt) {
	auto radius = mRemaining > 0 ? std::max(mRadius, mSettings.NoiseRadius) : mSettings.NoiseRadius;
	mRemaining = std::max(0.f, mRemaining - dt);
	return radius;
}

}
#endif
