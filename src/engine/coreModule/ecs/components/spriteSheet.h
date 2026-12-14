#pragma once
#include "render2dModule/geometry2d.h"
#include <memory>
#include <string>
namespace IKIGAI::RENDER {
class TextureInterface;
}
namespace IKIGAI::ECS {
struct SpriteSheet {
	std::shared_ptr<RENDER::TextureInterface> image {};
	std::shared_ptr<RENDER::TextureInterface> normal {};
	std::shared_ptr<RENDER::TextureInterface> emission {};
	int columns = 1;
	int rows = 1;
	std::string region {};
	void load(const std::string& texture, const std::string& normalMap, const std::string& emissionMap, int width, int height);
	DRAW2D::Rect uv(int frame) const;
	DRAW2D::Vec pixels() const;
};
}
