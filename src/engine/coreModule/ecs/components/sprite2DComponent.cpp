#include "sprite2DComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<Sprite2DComponent>();
}
Sprite2DComponent::Sprite2DComponent(UTILS::Ref<Object> owner)
	: Sprite2DComponent(owner, Descriptor {}) { }
Sprite2DComponent::Sprite2DComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<Sprite2DComponent>();
	auto& s = mSettings;
	mSheet.load(s.Texture, s.NormalMap, s.EmissionMap, s.Columns, s.Rows);
	if (s.LightLayer < 0 || s.LightLayer > 31) {
		throw std::invalid_argument("Light layer must be in [0,31]");
	}

	if (s.Size.x < 0 || s.Size.y < 0 || s.Frame < 0 || s.Frames < 1 || s.Frame > s.Columns * s.Rows - s.Frames || !std::isfinite(s.FPS)
		|| s.FPS < 0) {
		throw std::invalid_argument("Invalid sprite size or animation range");
	}
}

void Sprite2DComponent::onUpdate(std::chrono::duration<double> dt) {
	mTime += std::max(0., dt.count());
}
int Sprite2DComponent::frame() const {
	const double step = mTime * mSettings.FPS;
	return mSettings.Frame + int(mSettings.Loop ? std::fmod(step, mSettings.Frames) : std::min(step, double(mSettings.Frames - 1)));
}
}
