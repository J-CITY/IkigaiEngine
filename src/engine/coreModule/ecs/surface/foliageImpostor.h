#pragma once
#include "mathModule/math.h"
#include <map>
#include <memory>
#include <string>

namespace IKIGAI::RENDER {
class ModelInterface;
class MaterialInterface;
class TextureInterface;
}
namespace IKIGAI::ECS {
inline constexpr char ImpostorShadowMaterial[] = "/materials/render/portable/gbuffer.mat";
struct DirectionalSpriteFrame;
class FoliageImpostor {
public:
	struct View {
		std::shared_ptr<RENDER::ModelInterface> model = {};
		std::shared_ptr<RENDER::MaterialInterface> material = {};
	};
	const View& select(const MATH::Vector3f& localDirection) const;
	const View& gpuView() const {
		return gpu;
	}

private:
	friend std::shared_ptr<FoliageImpostor> loadFoliageImpostor(const std::string&, const MATH::Vector3f&);
	void buildGpuView(std::shared_ptr<RENDER::TextureInterface> table, const MATH::Vector3f& center);
	View gpu {};
	void addView(float yaw, float elevation, float unitsPerPixel, const DirectionalSpriteFrame& frame);
	std::map<float, std::map<float, View>> rings = {};
	std::map<std::shared_ptr<RENDER::TextureInterface>, std::shared_ptr<RENDER::MaterialInterface>> pageMaterials = {};
};
std::shared_ptr<FoliageImpostor> loadFoliageImpostor(const std::string& manifest, const MATH::Vector3f& center);
}
