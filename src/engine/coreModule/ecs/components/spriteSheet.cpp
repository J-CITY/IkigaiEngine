#include "spriteSheet.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "resourceModule/textureManager.h"
#include "utilsModule/serviceManager.h"
#include <stdexcept>
namespace IKIGAI::ECS {
void SpriteSheet::load(const std::string& texture, const std::string& normalMap, const std::string& emissionMap, int width, int height) {
	if (width < 1 || height < 1 || int64_t(width) * height > 1048576) {
		throw std::invalid_argument("Invalid sprite sheet dimensions");
	}
	columns = width;
	rows = height;
	if (texture.empty()) {
		return;
	}
	auto& loader = UTILS::ServiceManager::Get<RESOURCES::TextureLoader>();
	region = loader.resolveSprite(texture).region;
	image = loader.createSprite(texture);
	if (!image || pixels().x < 1 || pixels().y < 1) {
		throw std::invalid_argument("Invalid sprite sheet " + texture);
	}
	auto companion = [&](const std::string& path) {
		auto result = loader.createSprite(path);
		if (!result || result->getWidth() != image->getWidth() || result->getHeight() != image->getHeight()) {
			throw std::invalid_argument("Sprite material maps must share the same atlas layout");
		}
		return result;
	};
	if (!normalMap.empty()) {
		normal = companion(normalMap);
	}
	if (!emissionMap.empty()) {
		emission = companion(emissionMap);
	}
}
DRAW2D::Rect SpriteSheet::uv(int frame) const {
	const auto r = image->getPieceUV(region);
	float w = r.mW / columns;
	float h = r.mH / rows;
	return { r.mX + (frame % columns) * w, 1.f - r.mY - (frame / columns) * h, w, -h };
}
DRAW2D::Vec SpriteSheet::pixels() const {
	const auto piece = image->getPiece(region);
	return { piece.mW / columns, piece.mH / rows };
}
}
