#include "tileMapComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<TileMapComponent>();
}
TileMapComponent::TileMapComponent(UTILS::Ref<Object> owner)
	: TileMapComponent(owner, Descriptor {}) { }
TileMapComponent::TileMapComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<TileMapComponent>();
	auto& s = mSettings;
	mSheet.load(s.Texture, s.NormalMap, s.EmissionMap, s.Columns, s.Rows);
	if (s.LightLayer < 0 || s.LightLayer > 31) {
		throw std::invalid_argument("Light layer must be in [0,31]");
	}

	if (!(s.CellSize.x > 0 && s.CellSize.y > 0)) {
		throw std::invalid_argument("Invalid tile size");
	}
	if (s.Cells.empty() && s.Width > 0 && s.Height > 0 && int64_t(s.Width) * s.Height <= 16777216) {
		s.Cells.resize(size_t(s.Width) * s.Height, 0);
	}
	mGrid = std::make_shared<DRAW2D::TileGrid>(s.Width, s.Height, std::move(s.Cells), s.Tiles, s.Columns * s.Rows);
}

TileMapComponent::Descriptor TileMapComponent::getDescriptor() const {
	auto data = mSettings;
	data.Cells = mGrid->cells();
	return data;
}
void TileMapComponent::onUpdate(std::chrono::duration<double> dt) {
	mTime += std::max(0., dt.count());
}
}
