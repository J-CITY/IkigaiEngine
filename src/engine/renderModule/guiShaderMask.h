#pragma once
#include "mathModule/math.h"
#include <memory>
#include <span>
#include <vector>
namespace IKIGAI::GUI {
struct DrawClip;
struct AlphaImage;
}
namespace IKIGAI::RENDER {
class Renderer;
class TextureInterface;
class UniformBufferInterface;
using MaskImages = std::vector<std::shared_ptr<const GUI::AlphaImage>>;
struct ShaderMask {
	std::vector<MATH::Vector4f> layers {};
	std::vector<MATH::Vector2f> points {};
	MaskImages images {};
	bool operator==(const ShaderMask&) const = default;
};
enum class MaskSource { Sprite, Premultiplied, Label, Vector, Sdf, Spine, SpinePremultiplied };
struct MaskBinding {
	std::shared_ptr<const ShaderMask> stack {};
	MaskSource source = MaskSource::Sprite;
	bool operator==(const MaskBinding& other) const;
};
// A null result for a non-empty chain selects the existing CPU overflow path.
std::shared_ptr<const ShaderMask> prepareShaderMask(std::span<const GUI::DrawClip> clips);
std::shared_ptr<TextureInterface> createMaskAtlas(Renderer& renderer, const MaskImages& images);
std::shared_ptr<UniformBufferInterface> createMaskBuffer(
	Renderer& renderer, const MaskBinding& binding, MATH::Vector4f metrics, MATH::Vector4f outline, MATH::Vector4f shadow);
}
