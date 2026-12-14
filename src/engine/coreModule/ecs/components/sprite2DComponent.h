#pragma once
#include "component.h"
#include "render2dModule/geometry2d.h"
#include "spriteSheet.h"
namespace IKIGAI::ECS {
class Sprite2DComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "Sprite2DComponent";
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
		MATH::Vector2f Size = MATH::Vector2f {};
		MATH::Vector2f Pivot = MATH::Vector2f { .5f, .5f };
		bool YSort = false;
		int Frame = 0;
		int Frames = 1;
		float FPS = 0.f;
		bool Loop = true;
		bool FlipX = false;
		bool FlipY = false;

		template <class C> static void serde(C& c, Descriptor& v) {
			using namespace serde::attribute;
			serde::serde_struct(c, v)
				.field(&Descriptor::Type, "Sprite2DComponentType")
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
				.field(&Descriptor::Size, "Size", default_ { MATH::Vector2f {} })
				.field(&Descriptor::Pivot, "Pivot", default_ { MATH::Vector2f { .5f, .5f } })
				.field(&Descriptor::YSort, "YSort", default_ { false })
				.field(&Descriptor::Frame, "Frame", default_ { 0 })
				.field(&Descriptor::Frames, "Frames", default_ { 1 })
				.field(&Descriptor::FPS, "FPS", default_ { 0.f })
				.field(&Descriptor::Loop, "Loop", default_ { true })
				.field(&Descriptor::FlipX, "FlipX", default_ { false })
				.field(&Descriptor::FlipY, "FlipY", default_ { false });
		}
	};
	explicit Sprite2DComponent(UTILS::Ref<Object> owner);
	Sprite2DComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	static auto GetMembers() {
		return std::tuple {};
	}
	const Descriptor& settings() const {
		return mSettings;
	}
	const Descriptor& getDescriptor() const {
		return mSettings;
	}

	const SpriteSheet& sheet() const {
		return mSheet;
	}
	void onUpdate(std::chrono::duration<double> dt) override;
	int frame() const;

private:
	Descriptor mSettings {};
	SpriteSheet mSheet {};
	double mTime = 0.;
};
template <> inline std::string GetType<Sprite2DComponent>() {
	return "class IKIGAI::ECS::Sprite2DComponent";
}
template <> inline std::string GetComponentName<Sprite2DComponent>() {
	return "Sprite2DComponent";
}
}
