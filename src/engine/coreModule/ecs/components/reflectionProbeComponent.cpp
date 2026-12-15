#include "reflectionProbeComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/textureManager.h"
#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
ReflectionProbeComponent::ReflectionProbeComponent(UTILS::Ref<Object> object)
	: ReflectionProbeComponent(object, Descriptor {}) { }
ReflectionProbeComponent::ReflectionProbeComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: ReflectionProbeComponent(object, static_cast<const Descriptor&>(descriptor)) { }
ReflectionProbeComponent::ReflectionProbeComponent(UTILS::Ref<Object> object, const Descriptor& descriptor)
	: ComponentBase(object)
	, mSettings(descriptor) {
	__NAME__ = "ReflectionProbeComponent";
	mSettings.Type = GetType<ReflectionProbeComponent>();
	const auto& size = descriptor.HalfExtent;
	if (!std::isfinite(size.x) || !std::isfinite(size.y) || !std::isfinite(size.z) || size.x <= 0 || size.y <= 0 || size.z <= 0
		|| !std::isfinite(descriptor.Intensity) || descriptor.Intensity < 0 || !std::isfinite(descriptor.BlendDistance)
		|| descriptor.BlendDistance < 0 || descriptor.Priority < -32768 || descriptor.Priority > 32767) {
		throw std::invalid_argument("Invalid reflection probe bounds, intensity, priority or transition");
	}
	setAtlas(descriptor.Atlas);
}
void ReflectionProbeComponent::setAtlas(const std::string& path) {
	std::shared_ptr<RENDER::TextureInterface> atlas;
	if (!path.empty()) {
		if (!path.ends_with(".texture")) {
			throw std::invalid_argument("Reflection probe requires a baked .texture atlas");
		}
		atlas = RESOURCES::ServiceManager::Get<RESOURCES::TextureLoader>().createFromResource(path);
		if (!atlas || atlas->getType() != RENDER::TextureType::TEXTURE_2D || atlas->getWidth() < 6
			|| atlas->getHeight() != 3 * (atlas->getWidth() - 2) || atlas->getWidth() % 2 != 0) {
			throw std::invalid_argument("Expected six padded equirectangular reflection levels in " + path);
		}
	}
	mSettings.Atlas = path;
	mAtlas = std::move(atlas);
}
namespace {
	[[maybe_unused]] const bool registered = [] {
		ComponentCatalog::enroll<ReflectionProbeComponent>();
		return true;
	}();
}
}
