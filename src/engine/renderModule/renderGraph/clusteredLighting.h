#pragma once

#include <cstddef>
#include <memory>
#include <serdepp/attribute/default.hpp>
#include <serdepp/serializer.hpp>

namespace IKIGAI::RENDER {
class Renderer;
class ShaderInterface;
class StorageBufferInterface;
class UniformBufferInterface;
struct RenderGraphPipeline;
struct ShaderReflection;

struct ClusteredLightingSettings {
	bool Enabled = false;
	int TileSize = 64;
	int DepthSlices = 24;
	int MaxMaskMiB = 16;

	template <class Context> static void serde(Context& context, ClusteredLightingSettings& value) {
		using Self = ClusteredLightingSettings;
		using serde::attribute::default_;
		serde::serde_struct(context, value)
			.field(&Self::Enabled, "Enabled", default_ { false })
			.field(&Self::TileSize, "TileSize", default_ { 64 })
			.field(&Self::DepthSlices, "DepthSlices", default_ { 24 })
			.field(&Self::MaxMaskMiB, "MaxMaskMiB", default_ { 16 });
	}
};

class ClusteredLighting {
public:
	static std::unique_ptr<ClusteredLighting> create(RenderGraphPipeline& pipeline, Renderer& renderer);
	static void validateBindings(const ShaderReflection& reflection);
	void prepare(Renderer& renderer, const std::shared_ptr<UniformBufferInterface>& camera, const std::shared_ptr<StorageBufferInterface>& lights,
		size_t lightCount, int width, int height, float nearPlane, float farPlane, bool perspective);
	void bind(Renderer& renderer) const;

private:
	ClusteredLightingSettings mSettings {};
	std::shared_ptr<ShaderInterface> mCompute;
	std::shared_ptr<UniformBufferInterface> mParams;
	std::shared_ptr<StorageBufferInterface> mMasks;
	bool mFallback = false;
};
}
