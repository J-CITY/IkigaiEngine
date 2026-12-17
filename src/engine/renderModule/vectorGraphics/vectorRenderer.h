#pragma once
#include "renderModule/backends/interface/renderEnums.h"
#include "renderModule/guiShaderMask.h"
#include "renderModule/vertex.h"
#include "vectorGraphicsModule/text/fontResource.h"
#include <array>
#include <map>
#include <memory>

namespace IKIGAI::ECS {
class Object;
class ComponentBase;
}
namespace IKIGAI::RENDER {
class Renderer;
class FrameSubmissionReceipt;
class TextureInterface;
class MeshInterface;
class ShaderInterface;
class MaterialInterface;
class UniformBufferInterface;
class StorageBufferInterface;
}
namespace IKIGAI::VECTOR {
struct SpriteRegions {
	MATH::Vector4f first {};
	MATH::Vector4f second {};
	bool operator==(const SpriteRegions&) const = default;
};
struct SpriteLighting {
	std::shared_ptr<RENDER::UniformBufferInterface> flatLights {};
	std::shared_ptr<RENDER::TextureInterface> emission {};
	std::array<std::shared_ptr<RENDER::TextureInterface>, 3> projectionPages {};
	std::shared_ptr<RENDER::TextureInterface> normal;
	std::shared_ptr<RENDER::TextureInterface> orm;
	std::shared_ptr<RENDER::StorageBufferInterface> lights;
	std::shared_ptr<RENDER::TextureInterface> nextColor;
	std::shared_ptr<RENDER::TextureInterface> nextNormal;
	std::shared_ptr<RENDER::TextureInterface> nextOrm;
	std::shared_ptr<RENDER::TextureInterface> selfShadow;
	std::shared_ptr<RENDER::TextureInterface> nextSelfShadow;
	SpriteRegions regions {};
	bool streamVertices = false;
	bool operator==(const SpriteLighting&) const = default;
};
struct SdfEffects {
	MATH::Vector4f metrics {}, outline {}, shadow {};
	bool operator==(const SdfEffects& b) const {
		return metrics == b.metrics && outline == b.outline && shadow == b.shadow;
	}
};
struct PreparedDraw {
	const Mesh* mesh = nullptr;
	std::shared_ptr<RENDER::TextureInterface> texture;
	bool sdf = false;
	SdfEffects effects;
};
// One ordered batch stream serves both existing GUI and new vector components.
class VectorRenderer {
public:
	struct Statistics {
		size_t geometryBuilds = 0, textLayouts = 0, atlasUploads = 0, meshUploads = 0, batches = 0;
	};
	Statistics statistics() const {
		return mStatistics;
	}
	void beginFrame(bool world = false);
#ifdef XR_USE_GRAPHICS_API_VULKAN
	void setStereoProjection(const MATH::Matrix4f& left, const MATH::Matrix4f& right) {
		mStereoProjection = { left, right };
	}
#endif
	std::vector<PreparedDraw> prepare(ECS::Object&, float pixelsPerUnit, RENDER::Renderer&);
	void enqueue(std::vector<::IKIGAI::Vertex> vertices, const std::vector<unsigned>& indices, std::shared_ptr<RENDER::TextureInterface> texture,
		std::shared_ptr<RENDER::ShaderInterface> shader, const MATH::Matrix4f& projection, RENDER::Blending blend, RENDER::Depth depth,
		const RENDER::Scissor& clip, bool clipped, bool sdf = false, SdfEffects effects = {}, SpriteLighting lighting = {},
		RENDER::MaskBinding mask = {});
	void flush(RENDER::Renderer&);
	void flushPending(RENDER::Renderer& renderer) {
		if (!mBatches.empty()) {
			flushBatches(renderer, false);
			mBatches.clear();
		}
	}
	size_t batchCount() const {
		return mBatches.size();
	}

private:
#ifdef XR_USE_GRAPHICS_API_VULKAN
	std::array<MATH::Matrix4f, 2> mStereoProjection { MATH::Matrix4f::Identity, MATH::Matrix4f::Identity };
#endif
	struct ComponentCache {
		std::string key;
		Mesh mesh;
		TextLayout text;
		std::shared_ptr<FontResource> font;
		uint64_t seen = 0;
	};

	struct FontPage {
		uint64_t revision = 0;
		std::shared_ptr<RENDER::TextureInterface> texture;
	};

	struct FontCache {
		std::shared_ptr<FontResource> font;
		std::vector<FontPage> pages;
		uint64_t seen = 0, generation = 0;
	};

	struct Batch {
		std::vector<::IKIGAI::Vertex> vertices;
		std::vector<unsigned> indices;
		std::shared_ptr<RENDER::TextureInterface> texture;
		std::shared_ptr<RENDER::ShaderInterface> shader;
		MATH::Matrix4f projection;
		RENDER::Blending blend { RENDER::BlendMode::ONE, RENDER::BlendMode::ONE_MINUS_SRC_ALPHA };
		RENDER::Depth depth;
		RENDER::Scissor clip;
		bool clipped = false, sdf = false;
		SdfEffects effects;
		SpriteLighting lighting;
		RENDER::MaskBinding mask {};
	};

	struct StreamSlot {
		std::vector<unsigned> indices {};
		std::shared_ptr<RENDER::MeshInterface> mesh {};
		std::shared_ptr<const RENDER::FrameSubmissionReceipt> receipt {};
	};
	struct BatchCache {
		RENDER::MaskBinding mask {};
		SdfEffects maskEffects {};
		std::shared_ptr<RENDER::UniformBufferInterface> maskBuffer {};
		uint64_t hash = 0;
		std::vector<StreamSlot> streams {};
		MATH::Matrix4f streamProjection {};
		std::shared_ptr<RENDER::MeshInterface> mesh;
		std::shared_ptr<RENDER::UniformBufferInterface> projection, effects;
		std::shared_ptr<RENDER::UniformBufferInterface> regions;
	};

	std::shared_ptr<RENDER::TextureInterface> pageTexture(const std::shared_ptr<FontResource>&, unsigned, RENDER::Renderer&);
	std::map<const ECS::ComponentBase*, ComponentCache> mComponents;
	std::map<const FontResource*, FontCache> mFonts;
	std::vector<Batch> mBatches;
	size_t mBatchOffset = 0;
	void flushBatches(RENDER::Renderer&, bool last);
	std::array<std::vector<BatchCache>, 2> mBatchCaches;
	bool mWorld = false;
	struct MaskAtlas {
		std::shared_ptr<RENDER::TextureInterface> texture {};
		uint64_t seen = 0;
	};
	std::map<RENDER::MaskImages, MaskAtlas> mMaskAtlases {};
	std::shared_ptr<RENDER::MaterialInterface> mMaskedMaterial {};
	std::shared_ptr<RENDER::TextureInterface> mWhite;
	uint64_t mFrame = 0;
	Statistics mStatistics;
};
}
