#pragma once
#include "mathModule/math.h"
#include <cstddef>
#include <memory>
#include <vector>

namespace IKIGAI::RENDER {
struct RenderGraphPipeline;
class TextureInterface;
class ShaderInterface;

enum class PresentationMode { Window, EditorViewport };

struct EngineUBO {
	MATH::Matrix4f View;
	MATH::Matrix4f Projection;
	MATH::Vector3f ViewPos;
	float Time = 0.0f;
	MATH::Vector2f ViewportSize;
	float FPS = 0.0f;
	int FrameCount = 0;
#ifdef XR_USE_GRAPHICS_API_VULKAN
	MATH::Matrix4f RightViewProjection = MATH::Matrix4f::Identity;
#endif
};
static_assert(offsetof(EngineUBO, ViewPos) == 128);
static_assert(offsetof(EngineUBO, Time) == 140);
static_assert(offsetof(EngineUBO, ViewportSize) == 144);
static_assert(offsetof(EngineUBO, FPS) == 152);
static_assert(offsetof(EngineUBO, FrameCount) == 156);
#ifdef XR_USE_GRAPHICS_API_VULKAN
static_assert(offsetof(EngineUBO, RightViewProjection) == 160);
#else
static_assert(sizeof(EngineUBO) == 160);
#endif

constexpr size_t MAX_BONES = 128;
struct BonesUBO {
	int use = 0;
	alignas(16) MATH::Matrix4f bones[MAX_BONES];
};

struct EngineModel {
	MATH::Matrix4f Model;
};

class GameRendererInterface {
public:
	MATH::Vector2i viewPoreSize = MATH::Vector2i(800, 600);
	virtual ~GameRendererInterface() = default;
	virtual void renderScene() = 0;
#ifdef USE_EDITOR
	virtual void shadersReloaded(const std::vector<const ShaderInterface*>&) noexcept { }
#endif
	virtual void resize() { }; // TODO: make pure virtual=
	virtual const RenderGraphPipeline& getCurrentPipeline() const = 0;
	virtual void setPresentationMode(PresentationMode mode, MATH::Vector2i viewportSize) = 0;
	virtual std::shared_ptr<TextureInterface> getEditorViewportTexture() const = 0;
};

}
