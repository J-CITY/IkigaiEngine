#include "clusteredLighting.h"
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/backends/interface/shaderInterface.h"
#include "renderModule/backends/interface/storageBufferInterface.h"
#include "renderModule/gameRenderer.h"
#include "renderModule/render.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/shaderManager.h"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace IKIGAI::RENDER {
namespace {
	constexpr size_t MaskBinding = 7;
	constexpr size_t ParamsBinding = 32;
	constexpr const char* ComputePath = "/shaders/render/cluster/build.shader";

	struct ClusterParams {
		MATH::Vector4f Grid {}; // tiles X/Y, slices (0 = original lighting), words per cell (0 = full loop)
		float NearPlane = 0.f;
		float FarPlane = 0.f;
		uint32_t LightCount = 0;
		float SliceScale = 0.f;
	};
	static_assert(sizeof(ClusterParams) == 32);

	void RequireBinding(const ShaderReflection& reflection, const char* name, ShaderReflection::UniformType type, size_t binding) {
		const auto id = reflection.mNameToUniforms.identifier(name);
		if (reflection.mNameToUniforms.contains(id)) {
			const auto& uniform = reflection.mUniforms.at(reflection.mNameToUniforms.at(id));
			if (uniform.mSet == 0 && uniform.mType == type && uniform.mBind == binding) {
				return;
			}
		}
		throw std::invalid_argument(std::string("Invalid clustered lighting binding: ") + name);
	}
}

void ClusteredLighting::validateBindings(const ShaderReflection& reflection) {
	using Type = ShaderReflection::UniformType;
	RequireBinding(reflection, "engine_UBO", Type::UNIFORM_BUFFER, 0);
	RequireBinding(reflection, "engine_Lights", Type::STORAGE_BUFFER, 1);
	RequireBinding(reflection, "engine_ClusterMasks", Type::STORAGE_BUFFER, MaskBinding);
	RequireBinding(reflection, "engine_ClusterParams", Type::UNIFORM_BUFFER, ParamsBinding);
}

std::unique_ptr<ClusteredLighting> ClusteredLighting::create(RenderGraphPipeline& pipeline, Renderer& renderer) {
	const auto& settings = pipeline.mDescriptor.ClusteredLighting;
	if (!settings.Enabled) {
		return {};
	}
	if (settings.TileSize < 8 || settings.TileSize > 512 || settings.DepthSlices < 1 || settings.DepthSlices > 128 || settings.MaxMaskMiB < 1
		|| settings.MaxMaskMiB > 64) {
		throw std::invalid_argument("ClusteredLighting requires TileSize 8..512, DepthSlices 1..128 and MaxMaskMiB 1..64");
	}
	const auto features = renderer.gpuFeatures();
	if (!features.Compute || !features.BufferUsageFlags || !RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().isFileExist(ComputePath)) {
		std::cout << "CLUSTERED_LIGHTING_FALLBACK requires compute, storage buffers and clustered shaders\n";
		return {};
	}

	// Keep source material paths intact for settings reload and visibility pipeline validation.
	std::vector<std::pair<PipelineStage*, const char*>> consumers;
	for (auto& stage : pipeline.mStages) {
		const auto& desc = stage->mDescriptor;
		if (desc.Draw == DrawContent::QUAD && desc.Material == "/materials/render/portable/lighting.mat") {
			consumers.emplace_back(stage.get(), "/shaders/render/cluster/lighting.shader");
		}
		if (desc.Draw == DrawContent::TRANSPARENT_GEOMETRY && desc.OverrideMaterial
			&& desc.Material == "/materials/render/portable/forwardTransparent.mat") {
			consumers.emplace_back(stage.get(), "/shaders/render/cluster/transparent.shader");
		}
	}
	if (consumers.empty() || !pipeline.mDescriptor.LightPasses.empty()) {
		std::cout << "CLUSTERED_LIGHTING_FALLBACK requires stock raster lighting without streamed light passes\n";
		return {};
	}

	auto result = std::make_unique<ClusteredLighting>();
	result->mSettings = settings;
	result->mCompute = RESOURCES::ShaderLoader::Create(ComputePath);
	if (!result->mCompute) {
		throw std::runtime_error("Failed to load clustered lighting compute shader");
	}
	validateBindings(result->mCompute->getReflection());
	for (const auto& [stage, path] : consumers) {
		auto material = stage->mMaterial->getDescriptor();
		material.ShaderPath = path;
		stage->mMaterial = renderer.createMaterial(material);
		if (!stage->mMaterial || !stage->mMaterial->hasShader()) {
			throw std::runtime_error(std::string("Failed to load clustered lighting shader: ") + path);
		}
		stage->mUsesClusteredLighting = true;
	}
	std::cout << "CLUSTERED_LIGHTING GPU tile=" << settings.TileSize << " slices=" << settings.DepthSlices << " stages=" << consumers.size() << '\n';
	return result;
}

void ClusteredLighting::prepare(Renderer& renderer, const std::shared_ptr<UniformBufferInterface>& camera,
	const std::shared_ptr<StorageBufferInterface>& lights, size_t lightCount, int width, int height, float nearPlane, float farPlane,
	bool perspective) {
	const auto& reflection = mCompute->getReflection();
	const auto& local = reflection.mLocalSize;
	const auto limits = renderer.gpuFeatures();
	const auto tile = static_cast<unsigned>(mSettings.TileSize);
	const auto slices = static_cast<unsigned>(mSettings.DepthSlices);
	const bool valid = perspective && width > 0 && height > 0 && nearPlane > 0 && farPlane > nearPlane && std::isfinite(farPlane / nearPlane);
	const auto columns = valid ? (unsigned(width) - 1) / tile + 1 : 1u;
	const auto rows = valid ? (unsigned(height) - 1) / tile + 1 : 1u;
	const auto words = lightCount ? (lightCount - 1) / 32 + 1 : 1;
	const size_t budget = size_t(mSettings.MaxMaskMiB) * 1024 * 1024 / sizeof(uint32_t);
	const auto groupsX = (columns - 1) / local[0] + 1;
	const auto groupsY = (rows - 1) / local[1] + 1;
	const auto groupsZ = (slices - 1) / local[2] + 1;
	const bool build = valid && words <= budget / columns / rows / slices && groupsX <= limits.MaxComputeWorkGroupCountX
		&& groupsY <= limits.MaxComputeWorkGroupCountY && groupsZ <= limits.MaxComputeWorkGroupCountZ;
	if (!build && !mFallback) {
		std::cout << "CLUSTERED_LIGHTING_FALLBACK " << (valid ? "mask or dispatch budget" : "unsupported view") << '\n';
	}
	mFallback = !build;
	ClusterParams params {};
	// A DX12 UAV can keep its high-water capacity after the visible light count drops.
	params.LightCount = static_cast<uint32_t>(lightCount);
	if (valid) {
		params.Grid = { float(columns), float(rows), float(slices), build ? float(words) : 0.f };
		params.NearPlane = nearPlane;
		params.FarPlane = farPlane;
		params.SliceScale = float(slices) / std::log(farPlane / nearPlane);
	}
	if (!mParams) {
		mParams = renderer.createUniformBuffer(params);
	}
	else {
		renderer.updateUniformBuffer(mParams, params);
	}
	const auto count = build ? words * columns * rows * slices : size_t(1);
	if (!mMasks || mMasks->getSize() < count) {
		mMasks = renderer.createStorageBuffer(nullptr, count, sizeof(uint32_t), BufferUsage::STORAGE);
	}
	else if (build
		&& (DriverInterface::settings.backend == RenderSettings::Backend::VULKAN
			|| DriverInterface::settings.backend == RenderSettings::Backend::DIRECTX12)) {
		// The previous view can still be reading this allocation when the next dispatch starts.
		renderer.execute([driver = renderer.getDriver(), masks = mMasks] {
			driver->renderGraphBufferBarrier(masks, { GraphBufferAccess::GraphicsRead, GraphBufferAccess::ComputeWrite });
		});
	}
	if (build) {
		renderer.setShader(mCompute);
		renderer.setUniformBuffer(0, camera);
		renderer.setStorageBuffer(1, lights);
		bind(renderer);
		// GL/Vulkan/DX12 dispatch orders the following reads. Metal ends the compute encoder and tracks the shared buffer.
		renderer.dispatch(groupsX, groupsY, groupsZ);
	}
}

void ClusteredLighting::bind(Renderer& renderer) const {
	renderer.setUniformBuffer(ParamsBinding, mParams);
	renderer.setStorageBuffer(MaskBinding, mMasks);
}
}
