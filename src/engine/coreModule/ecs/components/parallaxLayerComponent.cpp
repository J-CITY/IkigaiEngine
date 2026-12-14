#include "parallaxLayerComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<ParallaxLayerComponent>();
}
ParallaxLayerComponent::ParallaxLayerComponent(UTILS::Ref<Object> owner)
	: ParallaxLayerComponent(owner, Descriptor {}) { }
ParallaxLayerComponent::ParallaxLayerComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<ParallaxLayerComponent>();
	auto& s = mSettings;
	if (!std::isfinite(s.Factor.x + s.Factor.y + s.Speed.x + s.Speed.y)) {
		throw std::invalid_argument("Invalid parallax motion");
	}
}
MATH::Vector2f ParallaxLayerComponent::offset() const {
	return mSettings.Speed * static_cast<float>(mTime);
}
void ParallaxLayerComponent::onUpdate(std::chrono::duration<double> dt) {
	mTime += std::max(0., dt.count());
}
}
