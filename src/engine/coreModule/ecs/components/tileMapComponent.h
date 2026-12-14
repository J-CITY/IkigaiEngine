#pragma once
#include "component.h"
#include "render2dModule/geometry2d.h"
#include "render2dModule/tileGrid.h"
#include "spriteSheet.h"
namespace IKIGAI::ECS {
struct TileColliders;
}
namespace IKIGAI::ECS {
class TileMapComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "TileMapComponent";
		std::string Texture = std::string {};
		int Columns = 1;
		int Rows = 1;
		int Layer = 0;
		int Order = 0;
		MATH::Vector4f Tint = MATH::Vector4f { 1, 1, 1, 1 };
		DRAW2D::Blend Blend = DRAW2D::Blend::Alpha;
		bool Lit = false;
		int LightLayer = 0;
		std::string NormalMap = std::string {};
		std::string EmissionMap = std::string {};
		int Width = 1;
		int Height = 1;
		MATH::Vector2f CellSize = MATH::Vector2f { 16, 16 };
		std::vector<DRAW2D::Tile> Tiles = std::vector<DRAW2D::Tile> {};
		std::vector<int> Cells {};
		bool Collision = false;

		template <class C> static void serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "TileMapComponentType")
				.field(&Descriptor::Texture, "Texture", default_ { std::string {} })
				.field(&Descriptor::Columns, "Columns", default_ { 1 })
				.field(&Descriptor::Rows, "Rows", default_ { 1 })
				.field(&Descriptor::Layer, "Layer", default_ { 0 })
				.field(&Descriptor::Order, "Order", default_ { 0 })
				.field(&Descriptor::Tint, "Tint", default_ { MATH::Vector4f { 1, 1, 1, 1 } })
				.field(&Descriptor::Blend, "Blend", default_ { DRAW2D::Blend::Alpha })
				.field(&Descriptor::Lit, "Lit", default_ { false })
				.field(&Descriptor::LightLayer, "LightLayer", default_ { 0 })
				.field(&Descriptor::NormalMap, "NormalMap", default_ { std::string {} })
				.field(&Descriptor::EmissionMap, "EmissionMap", default_ { std::string {} })
				.field(&Descriptor::Width, "Width", default_ { 1 })
				.field(&Descriptor::Height, "Height", default_ { 1 })
				.field(&Descriptor::CellSize, "CellSize", default_ { MATH::Vector2f { 16, 16 } })
				.field(&Descriptor::Tiles, "Tiles", default_ { std::vector<DRAW2D::Tile> {} })
				.field(&Descriptor::Cells, "Cells", default_ { std::vector<int> { 0 } })
				.field(&Descriptor::Collision, "Collision", default_ { false });
		}
	};
	explicit TileMapComponent(UTILS::Ref<Object> owner);
	TileMapComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	static auto GetMembers() {
		return std::tuple {};
	}
	const Descriptor& settings() const {
		return mSettings;
	}

	Descriptor getDescriptor() const;
	const SpriteSheet& sheet() const {
		return mSheet;
	}
	DRAW2D::TileGrid& grid() {
		return *mGrid;
	}
	const DRAW2D::TileGrid& grid() const {
		return *mGrid;
	}
	int frame(const DRAW2D::TileQuad& q) const {
		return mGrid->frame(q, mTime);
	}
	void onUpdate(std::chrono::duration<double> dt) override;
#if USE_PHYSICS_2D
	std::shared_ptr<TileColliders> colliders {};
#endif
private:
	Descriptor mSettings {};
	SpriteSheet mSheet {};
	std::shared_ptr<DRAW2D::TileGrid> mGrid {};
	double mTime = 0.;
};
template <> inline std::string GetType<TileMapComponent>() {
	return "class IKIGAI::ECS::TileMapComponent";
}
template <> inline std::string GetComponentName<TileMapComponent>() {
	return "TileMapComponent";
}
}
