#include "guiShaderMask.h"
#include "coreModule/gui/components/spriteComponent.h"
#include "guiModule/guiGeometry.h"
#include "render.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace IKIGAI::RENDER {
namespace {
	using Vec = MATH::Vector4f;
	using Shape = ECS::ClipComponent::Shape;
	// Matches the std140 block in guiMask.frag.glsl. Size stays below the ES 3.0 minimum of 16 KiB.
	constexpr size_t maxLayers = 16;
	constexpr size_t maxPoints = 64 * maxLayers;
	constexpr int atlasLimit = 4096;
	struct MaskBuffer {
		Vec header {};
		Vec metrics {};
		Vec outline {};
		Vec shadow {};
		std::array<Vec, 4 * maxLayers> layers {};
		std::array<Vec, maxPoints / 2> points {};
	};
	static_assert(sizeof(MaskBuffer) == (4 + 4 * maxLayers + maxPoints / 2) * 16);
	Vec row(const GUI::ClipPlane& p) {
		return { p.normal.x, p.normal.y, p.normal.z, p.offset };
	}
}
bool MaskBinding::operator==(const MaskBinding& other) const {
	return source == other.source && (stack == other.stack || (stack && other.stack && *stack == *other.stack));
}

std::shared_ptr<const ShaderMask> prepareShaderMask(std::span<const GUI::DrawClip> clips) {
	if (clips.empty() || clips.size() > maxLayers) {
		return {};
	}
	auto mask = std::make_shared<ShaderMask>();
	mask->layers.reserve(clips.size() * 4);
	int y = 0;
	for (const auto& layer : clips) {
		const auto& clip = *layer.source;
		const auto size = layer.size;
		const auto radius = std::clamp(clip.mRadius, 0.f, .5f * std::min(size.x, size.y));
		Vec extra {};
		if (clip.mShape == Shape::Polygon) {
			if (clip.mPoints.size() < 3 || clip.mPoints.size() > 64) {
				return {};
			}
			extra.x = float(mask->points.size());
			extra.y = float(clip.mPoints.size());
			mask->points.insert(mask->points.end(), clip.mPoints.begin(), clip.mPoints.end());
		}
		if (clip.mShape == Shape::Alpha) {
			const auto& image = clip.mAlphaImage;
			if (!image || image->width > atlasLimit || image->rows.size() > size_t(atlasLimit - y)) {
				return {};
			}
			extra = { float(image->width), float(image->rows.size()), 0, float(y) };
			mask->images.push_back(image);
			y += int(image->rows.size());
		}
		mask->layers.push_back(row(layer.u));
		mask->layers.push_back(row(layer.v));
		mask->layers.emplace_back(float(clip.mShape), size.x, size.y, radius);
		mask->layers.push_back(extra);
	}
	return mask;
}

std::shared_ptr<TextureInterface> createMaskAtlas(Renderer& renderer, const MaskImages& images) {
	TextureResource resource;
	resource.channels = 1;
	resource.pixelType = PixelFormat::R_INT;
	resource.useMipmap = false;
	resource.minFilter = resource.magFilter = MinMagFilter::NEAREST;
	for (const auto& image : images) {
		resource.width = std::max(resource.width, image->width);
		resource.height += int(image->rows.size());
	}
	// Align R8 rows for GL unpacking. texelFetch addresses individual pixels, including at atlas borders.
	resource.width = (resource.width + 3) & ~3;
	resource.colorData.resize(size_t(resource.width) * resource.height);
	size_t offset = 0;
	for (const auto& image : images) {
		for (const auto& row : image->rows) {
			for (const auto& run : row) {
				std::fill(resource.colorData.begin() + offset + run.begin, resource.colorData.begin() + offset + run.end,
					static_cast<uint8_t>(std::lround(run.opacity * 255.f)));
			}
			offset += resource.width;
		}
	}
	return renderer.createTexture(resource);
}

std::shared_ptr<UniformBufferInterface> createMaskBuffer(Renderer& renderer, const MaskBinding& binding, Vec metrics, Vec outline, Vec shadow) {
	const auto& mask = *binding.stack;
	MaskBuffer buffer {};
	buffer.header = { float(mask.layers.size() / 4), float(binding.source), 0, 0 };
	buffer.metrics = metrics;
	buffer.outline = outline;
	buffer.shadow = shadow;
	std::copy(mask.layers.begin(), mask.layers.end(), buffer.layers.begin());
	for (size_t i = 0; i < mask.points.size(); ++i) {
		auto& pair = buffer.points[i / 2];
		pair[2 * (i % 2)] = mask.points[i].x;
		pair[2 * (i % 2) + 1] = mask.points[i].y;
	}
	return renderer.createUniformBuffer(buffer);
}
}
