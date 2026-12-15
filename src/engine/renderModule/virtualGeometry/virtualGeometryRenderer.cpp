#include "virtualGeometryRenderer.h"

#include "profilerModule/profiler.h"
#include "profilerModule/profilerSpy.h"
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/backends/interface/frameBufferInterface.h"
#include "renderModule/backends/interface/meshInterface.h"
#include "renderModule/backends/interface/modelInterface.h"
#include "renderModule/backends/interface/storageBufferInterface.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "renderModule/backends/interface/vertexBufferInterface.h"
#include "renderModule/backends/meshFactory.h"
#include "renderModule/diagnostics/renderStatistics.h"
#include "renderModule/drawable.h"
#include "renderModule/render.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/shaderManager.h"
#include "virtualGeometryModule/runtime/virtualMeshPageSource.h"
#include "virtualGeometrySoftwareRaster.h"
#include "virtualMeshAsset.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <numeric>

namespace IKIGAI::VG {
namespace {
	constexpr const char* ClusterMaterialPath = "/shaders/virtualGeometry/vgGBuffer.mat";
	constexpr const char* InstanceBufferName = "engine_VgInstances";
	constexpr const char* DrawBufferName = "engine_VgDraws";
	constexpr uint32_t ClusterVertexBinding = 0;

	bool SupportsVisibilityMaterial(const RENDER::MaterialInterface& material) {
		const auto shader = material.getShader();
		if (!shader || (shader->mPath != "/shaders/render/portable/gbuffer.shader" && shader->mPath != "/shaders/virtualGeometry/vgGBuffer.shader")
			|| material.getGPUInstances() != 1 || material.isBlendable() || material.deformation().Mode != RENDER::DeformationMode::None
			|| !material.pbrLayers().Layers.empty()) {
			return false;
		}
		for (const auto* name : { "u_AlbedoMap", "u_DiffuseMap" }) {
			if (const auto* uniform = material.findUniform(name)) {
				const auto* texture = std::get_if<std::shared_ptr<RENDER::TextureInterface>>(uniform);
				if (!texture) {
					return false;
				}
				// Raster writes IDs without sampling alpha. Only admit a texture
				// when its format guarantees an implicit opaque alpha channel.
				if (*texture
					&& ((*texture)->getFormat() != RENDER::PixelFormat::RGB_INT && (*texture)->getFormat() != RENDER::PixelFormat::RGB_FLOAT
						&& (*texture)->getFormat() != RENDER::PixelFormat::R11G11B10_FLOAT)) {
					return false;
				}
			}
		}
		for (const auto* name : { "data_UBOu_Albedo", "u_Albedo", "data_UBOu_Diffuse" }) {
			if (const auto* uniform = material.findUniform(name)) {
				const auto* color = std::get_if<MATH::Vector4f>(uniform);
				if (!color || !(color->w >= 0.5f)) {
					return false;
				}
			}
		}
		return true;
	}

	bool IsBeyondNearPlane(const VMeshSphere& sphere, const VirtualGeometryInstanceTransform& transform, const VirtualGeometryFrameInput& input) {
		auto modelView = input.ViewMatrix * transform.World;
		const auto center = modelView * MATH::Vector4f(sphere.Center[0], sphere.Center[1], sphere.Center[2], 1.0f);
		const auto radiusZ = sphere.Radius * std::hypot(modelView(2, 0), modelView(2, 1), modelView(2, 2));
		return -center.z - radiusZ > input.View.ZNear;
	}
	constexpr uint32_t DrawIndexBinding = 1;
	constexpr uint32_t MinimumCapacity = 256;
	// Upload granularity: keeps DX12 upload-ring allocations inside its 4 MiB pages.
	constexpr size_t UploadChunkBytes = 2u * 1024u * 1024u;

	uint32_t GrowCapacity(uint32_t current, size_t required) {
		uint64_t capacity = std::max<uint64_t>(current, MinimumCapacity);
		while (capacity < required) {
			capacity *= 2;
		}
		if (capacity > UINT32_MAX) {
			throw std::runtime_error("Virtual geometry draw count exceeds 32-bit range");
		}
		return static_cast<uint32_t>(capacity);
	}

	void UploadChunked(RENDER::Renderer& renderer, const std::shared_ptr<RENDER::StorageBufferInterface>& buffer, const void* data, size_t bytes) {
		const auto* source = static_cast<const uint8_t*>(data);
		for (size_t offset = 0; offset < bytes; offset += UploadChunkBytes) {
			renderer.updateStorageBufferRange(buffer, source + offset, std::min(UploadChunkBytes, bytes - offset), offset);
		}
	}

	void InsertDrawable(RENDER::RenderChunk& chunk, float distance, const RENDER::Drawable& drawable) {
		const auto& material = drawable.material;
		if (material->isBlendable()) {
			if (material->isDeferred()) {
				chunk.transparentDrawablesDeferred.emplace(distance, drawable);
			}
			else {
				chunk.transparentDrawablesForward.emplace(distance, drawable);
			}
		}
		else if (material->isDeferred()) {
			chunk.opaqueDrawablesDeferred.emplace(distance, drawable);
		}
		else {
			chunk.opaqueDrawablesForward.emplace(distance, drawable);
		}
	}

	MATH::Matrix4f ShaderMatrix(const MATH::Matrix4f& matrix) {
		// The math library is row-major; shaders read column-major mat4 (same convention as the model push constant).
		return MATH::Matrix4f::Transpose(matrix);
	}

	// First three rows of a row-major matrix (the GPU selection transforms points exactly like Matrix4f * Vector3f).
	void CopyRows(const MATH::Matrix4f& matrix, float rows[3][4]) {
		const auto* data = matrix.getData();
		for (int row = 0; row < 3; ++row) {
			for (int column = 0; column < 4; ++column) {
				rows[row][column] = data[row * 4 + column];
			}
		}
	}

	const char* SelectionPathName(VirtualGeometrySelectionPath path) {
		switch (path) {
		case VirtualGeometrySelectionPath::AUTO:
			return "auto";
		case VirtualGeometrySelectionPath::CPU:
			return "cpu";
		case VirtualGeometrySelectionPath::GPU:
			return "gpu";
		}
		return "unknown";
	}

	bool ParseSelectionPath(std::string value, VirtualGeometrySelectionPath& path) {
		std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		for (const auto candidate : { VirtualGeometrySelectionPath::AUTO, VirtualGeometrySelectionPath::CPU, VirtualGeometrySelectionPath::GPU }) {
			if (value == SelectionPathName(candidate)) {
				path = candidate;
				return true;
			}
		}
		return false;
	}

	std::string Lowercase(std::string value) {
		std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return value;
	}

	bool ParseOcclusionDebug(const std::string& text, VirtualGeometryOcclusionDebug& debug) {
		const auto value = Lowercase(text);
		if (value == "none") {
			debug = VirtualGeometryOcclusionDebug::NONE;
		}
		else if (value == "phase-colors") {
			debug = VirtualGeometryOcclusionDebug::PHASE_COLORS;
		}
		else if (value == "phase1-only") {
			debug = VirtualGeometryOcclusionDebug::PHASE1_ONLY;
		}
		else if (value == "unsafe-mip") {
			debug = VirtualGeometryOcclusionDebug::UNSAFE_MIP;
		}
		else {
			return false;
		}
		return true;
	}

	void CopyMatrixRows(const MATH::Matrix4f& matrix, float rows[4][4]) {
		const auto* data = matrix.getData();
		for (int row = 0; row < 4; ++row) {
			for (int column = 0; column < 4; ++column) {
				rows[row][column] = data[row * 4 + column];
			}
		}
	}

	// Phase-colour debug mode of vgGBuffer.vert.glsl (outside the component's VirtualMeshDebugMode range).
	constexpr float OcclusionPhaseDebugMode = 4.0f;
}

void ValidateVirtualGeometrySettings(const VirtualGeometrySettings& settings) {
	const auto& pool = settings.Streaming.Pool;
	const auto& requests = settings.Streaming.Requests;
	if (!pool.SlotCount || pool.SlotCount > 4096 || pool.MaxPageBytes < sizeof(VMeshVertex) || pool.MaxPageBytes > VMeshMaxPageBytes
		|| 2ull * pool.SlotCount * pool.MaxPageBytes > 512ull * 1024u * 1024u || !requests.WorkerCount || requests.WorkerCount > 8
		|| !requests.MaxRequests || requests.MaxRequests > 4096 || !requests.MaxStagingBytes || !settings.Streaming.MaxFeedbackAgeFrames
		|| settings.Streaming.MaxFeedbackAgeFrames > 64 || !settings.Streaming.MaxReadBytesPerFrame || !settings.Streaming.MaxUploadBytesPerFrame) {
		throw std::invalid_argument("Invalid VG streaming pool or request limits");
	}
	if (!std::isfinite(settings.ThresholdScale) || settings.ThresholdScale < 0.0f) {
		throw std::invalid_argument("VirtualGeometrySettings.ThresholdScale must be finite and non-negative");
	}
	const auto path = static_cast<int>(settings.SelectionPath);
	if (path < static_cast<int>(VirtualGeometrySelectionPath::AUTO) || path > static_cast<int>(VirtualGeometrySelectionPath::GPU)) {
		throw std::invalid_argument("VirtualGeometrySettings.SelectionPath must be AUTO, CPU or GPU");
	}
	const auto debug = static_cast<int>(settings.DebugOverride);
	if (debug < static_cast<int>(VirtualMeshDebugMode::NONE) || debug > static_cast<int>(VirtualMeshDebugMode::GROUP)) {
		throw std::invalid_argument("VirtualGeometrySettings.DebugOverride is out of range");
	}
	const auto occlusionDebug = static_cast<int>(settings.OcclusionDebug);
	if (occlusionDebug < static_cast<int>(VirtualGeometryOcclusionDebug::NONE)
		|| occlusionDebug > static_cast<int>(VirtualGeometryOcclusionDebug::UNSAFE_MIP)) {
		throw std::invalid_argument("VirtualGeometrySettings.OcclusionDebug must be NONE, PHASE_COLORS, PHASE1_ONLY or UNSAFE_MIP");
	}
}

VirtualGeometryRenderer::VirtualGeometryRenderer() {
	if (const char* value = std::getenv("IKIGAI_VG_MESH_SHADERS")) {
		const auto mode = Lowercase(value);
		if (mode != "on" && mode != "off") {
			std::cerr << "VG_MESH_ENV_INVALID IKIGAI_VG_MESH_SHADERS=" << value << " (expected on or off)\n";
		}
		mSettings.MeshShaders = mode == "on";
	}
	mLayout.streams.push_back({ ClusterVertexBinding, static_cast<uint32_t>(sizeof(VMeshVertex)), RENDER::VertexInputRate::PerVertex, 1 });
	mLayout.streams.push_back({ DrawIndexBinding, static_cast<uint32_t>(sizeof(uint32_t)), RENDER::VertexInputRate::PerInstance, 1 });
	mLayout.attributes.push_back({ 0, ClusterVertexBinding, RENDER::VertexFormat::Float3, static_cast<uint32_t>(offsetof(VMeshVertex, Position)) });
	mLayout.attributes.push_back({ 1, ClusterVertexBinding, RENDER::VertexFormat::UInt, static_cast<uint32_t>(offsetof(VMeshVertex, Normal)) });
	mLayout.attributes.push_back({ 2, ClusterVertexBinding, RENDER::VertexFormat::UInt, static_cast<uint32_t>(offsetof(VMeshVertex, Tangent)) });
	mLayout.attributes.push_back({ 3, ClusterVertexBinding, RENDER::VertexFormat::Float2, static_cast<uint32_t>(offsetof(VMeshVertex, Uv)) });
	mLayout.attributes.push_back({ 4, DrawIndexBinding, RENDER::VertexFormat::UInt, 0 });
	mLayout.validate();
}

VirtualGeometryRenderer::~VirtualGeometryRenderer() = default;

void VirtualGeometryRenderer::setSettings(const VirtualGeometrySettings& settings) {
	ValidateVirtualGeometrySettings(settings);
	if (!settings.FreezeLod) {
		mFrozenCuts.clear();
		mFrozenLodViews.clear();
	}
	const auto& old = mSettings.Streaming;
	const auto& next = settings.Streaming;
	if (old.Pool.SlotCount != next.Pool.SlotCount || old.Pool.MaxPageBytes != next.Pool.MaxPageBytes
		|| old.Requests.WorkerCount != next.Requests.WorkerCount || old.Requests.MaxRequests != next.Requests.MaxRequests
		|| old.Requests.MaxStagingBytes != next.Requests.MaxStagingBytes || old.GpuFeedback != next.GpuFeedback
		|| old.MaxFeedbackAgeFrames != next.MaxFeedbackAgeFrames || old.MaxReadBytesPerFrame != next.MaxReadBytesPerFrame
		|| old.MaxUploadBytesPerFrame != next.MaxUploadBytesPerFrame) {
		if (mStreaming) {
			throw std::invalid_argument("VG streaming budgets are fixed for this renderer lifetime");
		}
		mStreamingInitFailed = false;
	}
	if (!mSettings.Enabled && settings.Enabled) {
		mStreamingInitFailed = false;
	}
	mSettings = settings;
}

const VirtualGeometrySettings& VirtualGeometryRenderer::settings() const {
	return mSettings;
}

const VirtualGeometryFrameStatistics& VirtualGeometryRenderer::lastFrame() const {
	return mStatistics;
}

bool VirtualGeometryRenderer::clusterPathAvailable() const {
	return mClusterPathAvailable;
}

VirtualGeometrySelectionPath VirtualGeometryRenderer::activeSelectionPath() const {
	return mActivePath;
}

const VirtualGeometryGpuFrameRecord& VirtualGeometryRenderer::lastGpuFrame() const {
	return mGpuFrameRecord;
}

VirtualGeometryGpuCapture VirtualGeometryRenderer::captureGpuSelection(RENDER::Renderer& renderer) {
	VirtualGeometryGpuCapture capture;
	if (!mGpuFrameRecorded) {
		return capture;
	}
	capture.Record = mGpuFrameRecord;
	capture.Segments = mGpuFrame.Segments;
	capture.Tickets = mGpuSelection.requestCapture(renderer, mGpuFrame);
	return capture;
}

bool VirtualGeometryRenderer::collectGpuSelection(RENDER::Renderer& renderer, const VirtualGeometryGpuCapture& capture,
	std::vector<VirtualGeometryGpuVisibleCluster>& visible, VirtualGeometryGpuStatistics& statistics) {
	return mGpuSelection.collectCapture(renderer, capture.Tickets, capture.Segments, visible, statistics);
}

bool VirtualGeometryRenderer::occlusionActive() const {
	return mOcclusionPending;
}

void VirtualGeometryRenderer::resolveOcclusion(const VirtualGeometryFrameInput& input) {
	if (!mEnvironmentOcclusionRead) {
		mEnvironmentOcclusionRead = true;
		if (const char* value = std::getenv("IKIGAI_VG_OCCLUSION")) {
			const auto text = Lowercase(value);
			mHasEnvironmentOcclusion = text == "on" || text == "off";
			mEnvironmentOcclusion = text == "on";
			if (!mHasEnvironmentOcclusion) {
				std::cerr << "VG_OCCLUSION_ENV_INVALID IKIGAI_VG_OCCLUSION=" << value << " (expected on or off)" << std::endl;
			}
		}
		if (const char* value = std::getenv("IKIGAI_VG_OCCLUSION_DEBUG")) {
			mHasEnvironmentOcclusionDebug = ParseOcclusionDebug(value, mEnvironmentOcclusionDebug);
			if (!mHasEnvironmentOcclusionDebug) {
				std::cerr << "VG_OCCLUSION_ENV_INVALID IKIGAI_VG_OCCLUSION_DEBUG=" << value
						  << " (expected none, phase-colors, phase1-only or unsafe-mip)" << std::endl;
			}
		}
	}
	auto& occlusion = mGpuFrame.Occlusion;
	occlusion = {};
	occlusion.FallbackTexture = input.FallbackTexture;
	const bool enabled = mHasEnvironmentOcclusion ? mEnvironmentOcclusion : mSettings.OcclusionCulling;
	const auto debug = mHasEnvironmentOcclusionDebug ? mEnvironmentOcclusionDebug : mSettings.OcclusionDebug;
	std::string reason;
	if (!enabled) {
		reason = "setting";
	}
	else if (mOcclusionBroken) {
		reason = "post-missed";
	}
	else if (!input.OcclusionPostStageActive) {
		reason = "no-post-stage";
	}
	else if (!input.Hzb || !input.FallbackTexture) {
		reason = "no-hzb";
	}
	occlusion.Active = reason.empty();
	// The previous HZB is usable when the previous frame ran phase 2 with an HZB of the same size and nothing broke
	// the temporal history (camera cut, resize, pipeline reload): otherwise phase 1 tests frustum and cone only.
	occlusion.History = occlusion.Active && mHistoryHzbValid && mHistoryHzb && mHistoryFrame + 1 == input.Frame && input.HistoryValid
		&& mHistoryHzb->getWidth() == input.Hzb->getWidth() && mHistoryHzb->getHeight() == input.Hzb->getHeight();
	if (occlusion.Active) {
		occlusion.PreviousHzb = occlusion.History ? mHistoryHzb : nullptr;
		CopyMatrixRows(mHistoryViewProjection, occlusion.PreviousViewProjection);
		CopyMatrixRows(input.ViewProjection, occlusion.ViewProjection);
		occlusion.DebugFlags = debug == VirtualGeometryOcclusionDebug::PHASE1_ONLY ? VG_OCCLUSION_DEBUG_SKIP_POST
			: debug == VirtualGeometryOcclusionDebug::UNSAFE_MIP				   ? VG_OCCLUSION_DEBUG_UNSAFE_MIP
																				   : 0u;
	}
	mFrameViewProjection = input.ViewProjection;
	mFrame = input.Frame;
	mHistoryHzbValid = false;
	const std::string log = std::string("active=") + (occlusion.Active ? "1" : "0") + (reason.empty() ? std::string() : " reason=" + reason)
		+ " debug=" + std::to_string(static_cast<int>(debug));
	if (log != mLoggedOcclusion) {
		std::cout << "VG_OCCLUSION " << log << std::endl;
		mLoggedOcclusion = log;
	}
}

bool VirtualGeometryRenderer::recordOcclusionPost(
	RENDER::Renderer& renderer, const std::shared_ptr<RENDER::TextureInterface>& hzb, PROFILER::GpuStageProfiler* profiler) {
	if (!mGpuFrame.Occlusion.Active || !hzb) {
		return false;
	}
	const auto start = std::chrono::steady_clock::now();
	// This frame's HZB (and the one rebuilt after the post draws, if the pipeline does so) is next frame's history.
	mHistoryHzb = hzb;
	mHistoryViewProjection = mFrameViewProjection;
	mHistoryFrame = mFrame;
	mHistoryHzbValid = true;
	if (!mOcclusionPending) {
		return false;
	}
	mGpuSelection.recordPost(renderer, mGpuFrame, hzb, profiler);
	mStatistics.SelectionDispatches = mGpuSelection.dispatchCount();
	mOcclusionPostDone = true;
	mStatistics.OcclusionPostMilliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	return (mGpuFrame.Occlusion.DebugFlags & VG_OCCLUSION_DEBUG_SKIP_POST) == 0u;
}

void VirtualGeometryRenderer::endFrame() {
	if (mOcclusionPending && !mOcclusionPostDone && !mOcclusionBroken) {
		// Phase 1 may have rejected visible clusters and nothing re-tested them: keep occlusion off from now on.
		std::cerr << "VG_OCCLUSION_POST_MISSED frame=" << mFrame << " (occlusion disabled)" << std::endl;
		mOcclusionBroken = true;
	}
	mOcclusionPending = false;
	mOcclusionPostDone = false;
	mBatches.clear();
	mInstances.clear();
	mCandidates.clear();
	mDrawCount = 0;
	mGpuDrawActive = false;
	mVisibilityActive = false;
}

VirtualGeometrySelectionPath VirtualGeometryRenderer::resolveSelectionPath(
	RENDER::Renderer& renderer, bool clusterPath, std::optional<VirtualGeometrySelectionPath> selectionPath) {
	if (!mEnvironmentPathRead) {
		mEnvironmentPathRead = true;
		if (const char* value = std::getenv("IKIGAI_VG_SELECTION")) {
			mHasEnvironmentPath = ParseSelectionPath(value, mEnvironmentPath);
			if (!mHasEnvironmentPath) {
				std::cerr << "VG_SELECTION_ENV_INVALID IKIGAI_VG_SELECTION=" << value << " (expected cpu, gpu or auto)" << std::endl;
			}
		}
	}
	const auto requested = mHasEnvironmentPath ? mEnvironmentPath : selectionPath.value_or(mSettings.SelectionPath);
	auto path = VirtualGeometrySelectionPath::CPU;
	std::string reason;
	if (!clusterPath) {
		reason = "cluster-path-off";
	}
	else if (requested != VirtualGeometrySelectionPath::CPU) {
		reason = mGpuSelection.unavailableReason(renderer);
		if (reason.empty()) {
			path = VirtualGeometrySelectionPath::GPU;
		}
	}
	const std::string log = std::string("path=") + SelectionPathName(path) + " requested=" + SelectionPathName(requested)
		+ (reason.empty() ? std::string() : " reason=" + reason);
	if (clusterPath && log != mLoggedSelection) {
		std::cout << "VG_SELECTION " << log << std::endl;
		mLoggedSelection = log;
	}
	return path;
}

bool VirtualGeometryRenderer::ensureClusterMaterial() {
	if (mMaterialLoadAttempted) {
		return mClusterPathAvailable;
	}
	mMaterialLoadAttempted = true;
	try {
		mClusterMaterial = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource(ClusterMaterialPath);
	} catch (const std::exception& error) {
		std::cerr << "VG_CLUSTER_MATERIAL_FAIL " << error.what() << std::endl;
	}
	if (!mClusterMaterial || !mClusterMaterial->hasShader()) {
		std::cerr << "VG_CLUSTER_PATH_DISABLED reason=material path=" << ClusterMaterialPath << std::endl;
		mClusterMaterial.reset();
		mClusterPathAvailable = false;
		return false;
	}
	for (const auto& uniform : mClusterMaterial->getShader()->getReflection().mUniforms) {
		if (mClusterMaterial->isEngineUniform(uniform.mName)) {
			continue;
		}
		const auto capture = [&](const std::string& key) {
			if (const auto* value = mClusterMaterial->findUniform(key)) {
				mClusterMaterialDefaults[key] = *value;
			}
		};
		if (uniform.mMembers.empty()) {
			capture(uniform.mName);
		}
		for (const auto& member : uniform.mMembers) {
			capture(uniform.mName + member.mName);
		}
	}
	return true;
}

bool VirtualGeometryRenderer::ensureResolveMaterial(RENDER::Renderer& renderer) {
	if (!mResolveMaterialAttempted) {
		mResolveMaterialAttempted = true;
		try {
			auto descriptor = mClusterMaterial->getDescriptor();
			descriptor.ShaderPath = "/shaders/virtualGeometry/vgResolve.shader";
			auto material = renderer.createMaterial(descriptor);
			if (material && material->hasShader()) {
				mResolveRange = renderer.createUniformBuffer<std::array<uint32_t, 4>>({});
				mResolveMaterial = std::move(material);
			}
		} catch (const std::exception& error) {
			std::cerr << "VG_VISIBILITY_FALLBACK " << error.what() << '\n';
		}
	}
	return bool(mResolveMaterial);
}

void VirtualGeometryRenderer::copySurfaceUniforms(RENDER::MaterialInterface& target, const RENDER::MaterialInterface& surface) {
	// Same parameter mapping as the G-buffer override path in GameRenderer::drawDrawable.
	for (const auto& [key, value] : mClusterMaterialDefaults) {
		target.set(key, value);
	}
	const auto copyUniform = [&](const std::string& key, const std::string& source) {
		const auto* value = surface.findUniform(source);
		if (!value || !target.findUniform(key)) {
			return false;
		}
		target.set(key, *value);
		return true;
	};
	for (const auto& uniform : target.getShader()->getReflection().mUniforms) {
		if (target.isEngineUniform(uniform.mName)) {
			continue;
		}
		if (uniform.mMembers.empty()) {
			if (!copyUniform(uniform.mName, uniform.mName) && uniform.mName == "u_AlbedoMap") {
				copyUniform(uniform.mName, "u_DiffuseMap");
			}
			continue;
		}
		for (const auto& member : uniform.mMembers) {
			const auto key = uniform.mName + member.mName;
			if (!copyUniform(key, key) && !copyUniform(key, member.mName) && member.mName == "u_Albedo") {
				copyUniform(key, "data_UBOu_Diffuse");
			}
		}
	}
}

void VirtualGeometryRenderer::appendFallback(
	const VirtualGeometryInstance& instance, float distance, std::vector<RENDER::RenderChunk>& chunks) const {
	const auto& model = instance.Fallback;
	if (!model || chunks.empty()) {
		return;
	}
	for (const auto& mesh : model->getMeshes()) {
		auto material = ResolveVirtualMeshMaterial(instance.Materials, static_cast<uint32_t>(mesh->getMaterialIndex()));
		if (!material || (!material->getShader() && !material->isDeferred())) {
			continue;
		}
		RENDER::Drawable drawable;
		drawable.prevWorld = instance.PreviousWorld;
		drawable.world = instance.World;
		drawable.mesh = mesh;
		drawable.material = std::move(material);
		drawable.OwnerId = static_cast<int>(instance.InstanceId);
		InsertDrawable(chunks.front(), distance, drawable);
	}
}

void VirtualGeometryRenderer::prepareFrame(RENDER::Renderer& renderer, std::span<const VirtualGeometryInstance> instances,
	const VirtualGeometryFrameInput& input, std::vector<RENDER::RenderChunk>& viewChunks, std::vector<RENDER::RenderChunk>& shadowChunks) {
	const auto start = std::chrono::steady_clock::now();
	auto cpuProfile = PROFILER::Profiler::IsEnabled() ? std::make_unique<PROFILER::ProfilerSpy>("VirtualGeometry::prepareFrame") : nullptr;
	endFrame();
	mStatistics = {};
	if (!mSettings.FreezeLod) {
		mFrozenCuts.clear();
		mFrozenLodViews.clear();
	}
	const bool clusterPath = mSettings.Enabled && input.GeometryStageActive && IsVirtualGeometryGpuPathSupported() && ensureClusterMaterial();
	mMaxDrawIndirectCount = clusterPath ? std::max(1u, renderer.gpuFeatures().MaxDrawIndirectCount) : 1u;
	mActivePath = resolveSelectionPath(renderer, clusterPath, input.SelectionPath);
	bool gpuSelection = mActivePath == VirtualGeometrySelectionPath::GPU;
	const bool visibilityEligible = clusterPath && input.VisibilityRequested && renderer.gpuFeatures().FragmentPrimitiveId && !mSettings.FreezeLod
		&& !input.OcclusionPostStageActive;
	// Use the previous GPU statistics when the readback is ready.
	VirtualGeometryGpuStatistics gpuStatistics;
	uint64_t statisticsFrame = 0;
	// Poll even on the CPU path: completed diagnostics must not occupy tickets across path switches.
	const bool statisticsReady = mGpuSelection.takeStatistics(renderer, gpuStatistics, &statisticsFrame);
	const bool previousGpuStatistics = gpuSelection && statisticsReady && statisticsFrame < input.Frame;
	mGpuFrameRecorded = false;
	if (mStreaming) {
		mStreaming->beginFrame(renderer, input.Frame);
	}

	for (const auto& instance : instances) {
		++mStatistics.Instances;
		const float distance = MATH::Vector3f::Distance(instance.Position, input.View.CameraPosition);
		// Shadow maps, ray tracing and GI see the fallback mesh (clustered shadow views are M6).
		appendFallback(instance, distance, shadowChunks);

		const auto& asset = instance.Asset;
		bool drawClusters = clusterPath && asset && (asset->hasClusterBuffers() || asset->streamsPages());
		bool singleSided = true;
		for (uint32_t slot = 0; drawClusters && slot < asset->materialSlotCount(); ++slot) {
			const auto material = ResolveVirtualMeshMaterial(instance.Materials, slot);
			if (!material || material->isBlendable()) {
				drawClusters = false;
				break;
			}
			singleSided = singleSided && material->isBackfaceCulling();
		}
		if (!drawClusters) {
			++mStatistics.FallbackInstances;
			appendFallback(instance, distance, viewChunks);
			continue;
		}
		++mStatistics.ClusterInstances;
		InstanceCandidate candidate;
		candidate.Materials.reserve(asset->materialSlotCount());
		for (uint32_t slot = 0; slot < asset->materialSlotCount(); ++slot) {
			candidate.Materials.push_back(ResolveVirtualMeshMaterial(instance.Materials, slot));
		}
		candidate.Asset = asset;
		candidate.World = instance.World;
		candidate.PreviousWorld = instance.PreviousWorld;
		candidate.ContinuousHistory = instance.ContinuousHistory;
		candidate.Transform = MakeInstanceTransform(instance.World, singleSided);
		candidate.OwnerId = static_cast<int>(instance.InstanceId);
		candidate.Threshold = instance.ErrorThreshold * mSettings.ThresholdScale;
		candidate.DebugMode = mSettings.DebugOverride != VirtualMeshDebugMode::NONE ? mSettings.DebugOverride : instance.DebugMode;
		if (asset->streamsPages()) {
			if (mSettings.FreezeLod) {
				--mStatistics.ClusterInstances;
				++mStatistics.FallbackInstances;
				appendFallback(instance, distance, viewChunks);
				continue;
			}
			if (mSettings.FrustumCulling && !IsInstanceVisible(asset->header().BoundingSphere, candidate.Transform, input.View)) {
				++mStatistics.InstancesCulled;
				continue;
			}
			if (!mStreaming && !mStreamingInitFailed) {
				try {
					auto streaming = std::make_unique<VirtualGeometryStreaming>(renderer, mSettings.Streaming);
					streaming->beginFrame(renderer, input.Frame);
					mStreaming = std::move(streaming);
				} catch (const std::exception& error) {
					mStreamingInitFailed = true;
					std::cerr << "VG_STREAM_INIT_FAILED " << error.what() << std::endl;
				}
			}
			if (mStreaming) {
				candidate.StreamCut = mStreaming->select(
					renderer, asset, candidate.Transform, input.View, candidate.Threshold, instance.InstanceId, input.ViewId, input.GpuProfiler);
			}
			if (!candidate.StreamCut) {
				--mStatistics.ClusterInstances;
				++mStatistics.FallbackInstances;
				appendFallback(instance, distance, viewChunks);
				continue;
			}
			gpuSelection = false;
			mActivePath = VirtualGeometrySelectionPath::CPU;
		}
		if (visibilityEligible && candidate.DebugMode == VirtualMeshDebugMode::NONE
			&& IsBeyondNearPlane(asset->header().BoundingSphere, candidate.Transform, input)) {
			const auto& buffers = asset->gpuBuffers();
			const bool ready = candidate.StreamCut
				? std::ranges::all_of(candidate.StreamCut->Pages, [](const auto& entry) { return bool(entry.second->resolveStorage()); })
				: buffers.ResolveVertices && buffers.ResolveIndices;
			if (ready && buffers.Clusters && ensureResolveMaterial(renderer)) {
				candidate.VisibilitySlots.reserve(candidate.Materials.size());
				for (const auto& material : candidate.Materials) {
					const bool supported = SupportsVisibilityMaterial(*material);
					candidate.VisibilitySlots.push_back(supported);
					mVisibilityActive |= supported;
				}
			}
		}
		mCandidates.push_back(std::move(candidate));
	}

	if (mVisibilityActive) {
		mStatistics.VisibilityActive = true;
		gpuSelection = false;
		mActivePath = VirtualGeometrySelectionPath::CPU;
	}
	if (gpuSelection) {
		resolveOcclusion(input);
	}
	else {
		mGpuFrame.Occlusion = {};
	}
	if (gpuSelection && !mCandidates.empty() && !buildGpuFrame(renderer, input)) {
		// A GPU limit was exceeded this frame (logged by buildGpuFrame): select on the CPU instead.
		gpuSelection = false;
		mActivePath = VirtualGeometrySelectionPath::CPU;
		mBatches.clear();
		mInstances.clear();
		mGpuFrame.Occlusion = {};
	}
	if (gpuSelection) {
		mStatistics.GpuSelection = true;
		if (!mCandidates.empty()) {
			mGpuSelection.record(renderer, mGpuFrame, input.GpuProfiler);
			mStatistics.BatchedFlatSelection = mGpuSelection.batchedFlatSelection();
			mStatistics.SelectionDispatches = mGpuSelection.dispatchCount();
			uploadFrame(renderer);
			mGpuDrawActive = true;
			mGpuFrameRecorded = true;
			mOcclusionPending = mGpuFrame.Occlusion.Active;
		}
		mStatistics.OcclusionActive = mGpuFrame.Occlusion.Active;
		mStatistics.OcclusionHistory = mGpuFrame.Occlusion.History;
		mStatistics.OccludedCapacity = mGpuFrame.Occlusion.OccludedCapacity;
		if (previousGpuStatistics) {
			applyGpuStatistics(gpuStatistics, static_cast<uint32_t>(std::min<uint64_t>(input.Frame - statisticsFrame, UINT32_MAX)));
		}
		mStatistics.Batches = static_cast<uint32_t>(mBatches.size());
		mStatistics.DrawCapacity = mGpuFrame.DrawCapacity;
		mStatistics.GpuSelectionBytes = mGpuSelection.gpuBytes();
	}
	else {
		// Drop the asset references of an earlier GPU frame (they only serve readGpuSelection).
		mGpuFrame.Assets.clear();
		mGpuFrameRecord.Instances.clear();
		VirtualGeometrySelectionSettings selection;
		selection.FrustumCulling = mSettings.FrustumCulling;
		selection.ConeCulling = mSettings.ConeCulling;
		VirtualGeometrySelectionStatistics selectionStatistics;
		for (const auto& candidate : mCandidates) {
			selectOnCpu(candidate, input, selection, selectionStatistics);
		}
		for (auto it = mBatches.begin(); it != mBatches.end();) {
			it = it->second.Commands.empty() ? mBatches.erase(it) : std::next(it);
		}
		mStatistics.FrustumCulledClusters = selectionStatistics.FrustumCulled;
		mStatistics.ConeCulledClusters = selectionStatistics.ConeCulled;
		mStatistics.Batches = static_cast<uint32_t>(mBatches.size());
		if (clusterPath && !mBatches.empty()) {
			uploadFrame(renderer);
		}
	}
	if (mStreaming) {
		mStatistics.StreamingGpuBytes = mStreaming->gpuBytes();
		mStatistics.StreamingStagingBytes = mStreaming->stagingBytes();
		mStatistics.StreamingStatistics = mStreaming->statistics();
	}
	mStatistics.SelectionMilliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	RENDER::RenderStatistics::Get().recordVirtualGeometry(
		mStatistics.ClusterInstances, mStatistics.FallbackInstances, mStatistics.VisibleClusters, mStatistics.VisibleTriangles);
}

VirtualGeometryRenderer::InstanceGpu VirtualGeometryRenderer::makeInstanceGpu(const InstanceCandidate& candidate) const {
	InstanceGpu gpu;
	gpu.World = ShaderMatrix(candidate.World);
	gpu.PreviousWorld = ShaderMatrix(candidate.PreviousWorld);
	// Shader reads mat3(Normal) = transpose(inverse(mat3(World))); the uploaded matrix is the inverse itself.
	gpu.Normal = candidate.Transform.MaxScale > 0.0f ? MATH::Matrix4f::Inverse(candidate.World) : MATH::Matrix4f::Identity;
	gpu.Params = { static_cast<float>(candidate.DebugMode), 0.0f, 0.0f, 0.0f };
	return gpu;
}

VirtualGeometryRenderer::Batch& VirtualGeometryRenderer::findBatch(const InstanceCandidate& candidate, uint32_t slot, uint32_t page) {
	auto material = candidate.Materials.at(slot);
	const bool visibility = !candidate.VisibilitySlots.empty() && candidate.VisibilitySlots.at(slot);
	const BatchKey key { candidate.Asset.get(), slot, material.get(), page, visibility };
	auto [found, inserted] = mBatches.try_emplace(key);
	if (inserted) {
		found->second.Asset = candidate.Asset;
		if (candidate.StreamCut) {
			found->second.PageLease = candidate.StreamCut->Pages.at(page);
		}
		found->second.Material = std::move(material);
		found->second.Slot = slot;
	}
	return found->second;
}

void VirtualGeometryRenderer::selectOnCpu(const InstanceCandidate& candidate, const VirtualGeometryFrameInput& input,
	const VirtualGeometrySelectionSettings& selection, VirtualGeometrySelectionStatistics& selectionStatistics) {
	const auto& asset = candidate.Asset;
	const auto& instance = candidate.Transform;
	if (mSettings.FrustumCulling && !IsInstanceVisible(asset->header().BoundingSphere, instance, input.View)) {
		++mStatistics.InstancesCulled;
		return;
	}
	mScratchClusters.clear();
	const auto selectCut = [&](std::vector<uint32_t>& selected) {
		if (!mSettings.HierarchyTraversal) {
			SelectLodCut(asset->clusters(), instance, input.View, candidate.Threshold, selected);
			return;
		}
		const auto statistics = SelectHierarchyLodCut(
			asset->hierarchy(), asset->clusters(), instance, input.View, candidate.Threshold, selected, mSettings.HierarchyVisitBudget);
		mStatistics.HierarchyVisitedNodes += statistics.NodesVisited;
		mStatistics.HierarchyLeafTests += statistics.ClustersTested;
		mStatistics.HierarchyFallbacks += statistics.UsedFlatFallback ? 1u : 0u;
	};
	if (candidate.StreamCut) {
		const auto clusters = candidate.StreamCut->Cut->clusters();
		mScratchClusters.assign(clusters.begin(), clusters.end());
	}
	else if (mSettings.FreezeLod) {
		auto& frozen = mFrozenCuts[candidate.OwnerId];
		if (frozen.Asset != asset.get()) {
			frozen.Asset = asset.get();
			frozen.Clusters.clear();
			selectCut(frozen.Clusters);
		}
		mScratchClusters = frozen.Clusters;
	}
	else {
		selectCut(mScratchClusters);
	}
	mStatistics.LodClusters += static_cast<uint32_t>(mScratchClusters.size());
	for (const uint32_t clusterIndex : mScratchClusters) {
		mStatistics.LodTriangles += asset->clusters()[clusterIndex].IndexCount / 3;
	}
	CullClusters(asset->clusters(), instance, input.View, selection, mScratchClusters, selectionStatistics);
	if (mScratchClusters.empty()) {
		return;
	}

	const auto instanceIndex = static_cast<uint32_t>(mInstances.size());
	mInstances.push_back(makeInstanceGpu(candidate));

	// Resolve the batch of every material slot once per instance (map lookups stay out of the cluster loop).
	const auto& clusters = asset->clusters();
	mSlotBatches.assign(asset->materialSlotCount(), nullptr);
	for (uint32_t slot = 0; slot < asset->materialSlotCount(); ++slot) {
		if (!candidate.StreamCut) {
			mSlotBatches[slot] = &findBatch(candidate, slot);
		}
	}
	for (const uint32_t clusterIndex : mScratchClusters) {
		const auto& cluster = clusters[clusterIndex];
		auto& batch = candidate.StreamCut ? findBatch(candidate, cluster.MaterialSlot, asset->pageSource()->metadata().ClusterPages[clusterIndex])
										  : *mSlotBatches[cluster.MaterialSlot];
		RENDER::DrawIndexedIndirectCommand command;
		command.IndexCount = cluster.IndexCount;
		command.InstanceCount = 1;
		command.FirstIndex = cluster.IndexOffset;
		command.VertexOffset = 0;
		command.FirstInstance = 0; // assigned in uploadFrame once batch offsets are known
		batch.Commands.push_back(command);
		batch.Records.push_back({ instanceIndex, clusterIndex, cluster.LodLevel, cluster.GroupId });
		++mStatistics.VisibleClusters;
		mStatistics.VisibleTriangles += cluster.IndexCount / 3;
		++mStatistics.LodHistogram[std::min<uint32_t>(cluster.LodLevel, 7)];
	}
}

bool VirtualGeometryRenderer::buildGpuFrame(RENDER::Renderer& renderer, const VirtualGeometryFrameInput& input) {
	// Instances of one asset must be contiguous: each asset has its own cluster buffer and cluster-cull dispatch.
	std::stable_sort(mCandidates.begin(), mCandidates.end(),
		[](const InstanceCandidate& left, const InstanceCandidate& right) { return left.Asset.get() < right.Asset.get(); });
	auto& frame = mGpuFrame;
	frame.Frame = input.Frame;
	frame.Hierarchy.Enabled = mSettings.HierarchyTraversal;
	frame.BatchedFlatSelection = mSettings.BatchedFlatSelection;
	frame.Hierarchy.QueueCapacity = mSettings.HierarchyQueueCapacity;
	frame.Hierarchy.VisitBudget = mSettings.HierarchyVisitBudget;
	frame.Instances.clear();
	frame.SlotBatches.clear();
	frame.Segments.clear();
	frame.Assets.clear();
	frame.DrawCapacity = 0;
	auto& record = mGpuFrameRecord;
	record.Instances.clear();
	record.View = input.View;
	record.Selection.FrustumCulling = mSettings.FrustumCulling;
	record.Selection.ConeCulling = mSettings.ConeCulling;

	const auto features = renderer.gpuFeatures();
	uint32_t segments = 0;
	for (const auto& candidate : mCandidates) {
		const auto& asset = candidate.Asset;
		const auto instanceIndex = static_cast<uint32_t>(frame.Instances.size());
		if (frame.Assets.empty() || frame.Assets.back().Asset != asset) {
			frame.Assets.push_back({ asset, instanceIndex, 0 });
		}
		auto& assetEntry = frame.Assets.back();
		++assetEntry.InstanceCount;
		mInstances.push_back(makeInstanceGpu(candidate));

		VirtualGeometryInstanceTransform lodTransform = candidate.Transform;
		VirtualGeometryView lodView = input.View;
		lodView.Frustum.reset();
		float threshold = candidate.Threshold;
		if (mSettings.FreezeLod) {
			auto& frozen = mFrozenLodViews[candidate.OwnerId];
			if (frozen.Asset != asset.get()) {
				frozen.Asset = asset.get();
				frozen.Transform = candidate.Transform;
				frozen.View = lodView;
				frozen.Threshold = candidate.Threshold;
			}
			lodTransform = frozen.Transform;
			lodView = frozen.View;
			threshold = frozen.Threshold;
		}

		VirtualGeometryCullInstanceGpu gpu;
		CopyRows(candidate.World, gpu.WorldRows);
		CopyRows(lodTransform.World, gpu.LodRows);
		const auto& bounds = asset->header().BoundingSphere;
		gpu.Bounds[0] = bounds.Center[0];
		gpu.Bounds[1] = bounds.Center[1];
		gpu.Bounds[2] = bounds.Center[2];
		gpu.Bounds[3] = bounds.Radius;
		gpu.LodCamera[0] = lodView.CameraPosition.x;
		gpu.LodCamera[1] = lodView.CameraPosition.y;
		gpu.LodCamera[2] = lodView.CameraPosition.z;
		gpu.LodCamera[3] = lodView.ProjectionScale;
		gpu.Params[0] = threshold;
		gpu.Params[1] = candidate.Transform.MaxScale;
		gpu.Params[2] = lodTransform.MaxScale;
		gpu.Params[3] = lodView.ZNear;
		gpu.AssetDispatch = static_cast<uint32_t>(frame.Assets.size() - 1);
		gpu.VisibleSegment = assetEntry.FirstInstance;
		gpu.SlotBatchBase = static_cast<uint32_t>(frame.SlotBatches.size());
		// Same condition as CullClusters: setting, uniform non-mirrored scale with single-sided materials, perspective.
		const bool coneCulling = mSettings.ConeCulling && candidate.Transform.ConeCulling && !input.View.Orthographic;
		gpu.Flags = (coneCulling ? VG_CULL_INSTANCE_CONE_CULLING : 0u) | (lodView.Orthographic ? VG_CULL_INSTANCE_LOD_ORTHOGRAPHIC : 0u);
		// Phase-1 occlusion tests the pose the previous HZB saw; a new instance (or one after a gap) has none.
		if (frame.Occlusion.History && candidate.ContinuousHistory) {
			gpu.Flags |= VG_CULL_INSTANCE_OCCLUSION_HISTORY;
			CopyRows(candidate.PreviousWorld, gpu.PreviousRows);
			gpu.PreviousParams[0] = MakeInstanceTransform(candidate.PreviousWorld, false).MaxScale;
		}
		gpu.DrawInstance = instanceIndex;
		gpu.ClusterCount = static_cast<uint32_t>(asset->clusters().size());
		gpu.SlotCount = asset->materialSlotCount();
		frame.Instances.push_back(gpu);

		for (uint32_t slot = 0; slot < asset->materialSlotCount(); ++slot) {
			auto& batch = findBatch(candidate, slot);
			if (!batch.Instances) {
				batch.Segment = segments++;
			}
			++batch.Instances;
			frame.SlotBatches.push_back(batch.Segment);
		}

		VirtualGeometryGpuFrameRecord::Instance recorded;
		recorded.OwnerId = candidate.OwnerId;
		recorded.Asset = asset;
		recorded.Transform = candidate.Transform;
		recorded.LodTransform = lodTransform;
		recorded.LodView = lodView;
		recorded.Threshold = threshold;
		record.Instances.push_back(std::move(recorded));
	}

	// Segment capacity: proven per-slot cut bound x instances of the batch (see ComputeSlotCutBounds).
	frame.Segments.assign(segments, {});
	uint64_t drawCapacity = 0;
	for (auto& [key, batch] : mBatches) {
		const uint64_t capacity = uint64_t(batch.Asset->cutBounds().Bound[batch.Slot]) * batch.Instances;
		if (capacity > features.MaxDrawIndirectCount) {
			std::cerr << "VG_SELECTION_GPU_LIMIT segment capacity " << capacity << " exceeds maxDrawIndirectCount" << std::endl;
			return false;
		}
		batch.FirstDraw = static_cast<uint32_t>(drawCapacity);
		batch.DrawCount = static_cast<uint32_t>(capacity);
		frame.Segments[batch.Segment] = { batch.FirstDraw, batch.DrawCount };
		drawCapacity += capacity;
	}
	if (drawCapacity > UINT32_MAX / sizeof(RENDER::DrawIndexedIndirectCommand)) {
		std::cerr << "VG_SELECTION_GPU_LIMIT draw capacity " << drawCapacity << " exceeds the indirect buffer range" << std::endl;
		return false;
	}
	for (const auto& asset : frame.Assets) {
		const uint64_t groupsX = (asset.Asset->clusters().size() + 63) / 64;
		if (asset.InstanceCount > features.MaxComputeWorkGroupCountY || groupsX > features.MaxComputeWorkGroupCountX) {
			std::cerr << "VG_SELECTION_GPU_LIMIT asset " << asset.Asset->path() << " instances=" << asset.InstanceCount
					  << " exceed the compute dispatch limits" << std::endl;
			return false;
		}
	}
	frame.DrawCapacity = static_cast<uint32_t>(drawCapacity);

	if (frame.Occlusion.Active) {
		// Post copies double the draw range; the occluded-cluster list of an asset holds at most its whole cut.
		uint64_t occluded = 0;
		bool fits = drawCapacity * 2 <= UINT32_MAX / sizeof(RENDER::DrawIndexedIndirectCommand);
		for (auto& asset : frame.Assets) {
			uint64_t cut = 0;
			for (uint32_t slot = 0; slot < asset.Asset->materialSlotCount(); ++slot) {
				cut += asset.Asset->cutBounds().Bound[slot];
			}
			const uint64_t capacity = cut * asset.InstanceCount;
			fits = fits && capacity / 64 < features.MaxComputeWorkGroupCountX;
			asset.OccludedBase = static_cast<uint32_t>(std::min<uint64_t>(occluded, UINT32_MAX));
			asset.OccludedCapacity = static_cast<uint32_t>(std::min<uint64_t>(capacity, UINT32_MAX));
			occluded += capacity;
		}
		fits = fits && occluded <= UINT32_MAX / 8;
		if (!fits) {
			std::cerr << "VG_OCCLUSION_GPU_LIMIT occluded list " << occluded << " / draws " << drawCapacity * 2
					  << " exceed the GPU limits: occlusion off this frame" << std::endl;
			frame.Occlusion.Active = false;
			frame.Occlusion.History = false;
			for (auto& gpu : frame.Instances) {
				gpu.Flags &= ~uint32_t(VG_CULL_INSTANCE_OCCLUSION_HISTORY);
			}
		}
		else {
			frame.Occlusion.OccludedCapacity = static_cast<uint32_t>(occluded);
		}
	}
	const auto debug = mHasEnvironmentOcclusionDebug ? mEnvironmentOcclusionDebug : mSettings.OcclusionDebug;
	if (frame.Occlusion.Active && debug == VirtualGeometryOcclusionDebug::PHASE_COLORS) {
		// vgGBuffer.vert paints records from DrawCapacity on (the post range) red.
		float boundary = 0.0f;
		std::memcpy(&boundary, &frame.DrawCapacity, sizeof(boundary));
		for (auto& instance : mInstances) {
			instance.Params = { OcclusionPhaseDebugMode, boundary, 0.0f, 0.0f };
		}
	}

	auto& view = frame.View;
	view = {};
	view.FrustumCulling = mSettings.FrustumCulling && input.View.Frustum ? 1u : 0u;
	if (const auto& frustum = input.View.Frustum) {
		for (size_t plane = 0; plane < frustum->size(); ++plane) {
			const auto& values = (*frustum)[plane];
			std::copy(values.begin(), values.end(), view.Planes[plane]);
		}
	}
	view.Camera[0] = input.View.CameraPosition.x;
	view.Camera[1] = input.View.CameraPosition.y;
	view.Camera[2] = input.View.CameraPosition.z;
	return true;
}

void VirtualGeometryRenderer::applyGpuStatistics(const VirtualGeometryGpuStatistics& statistics, uint32_t latency) {
	mStatistics.GpuStatisticsValid = true;
	mStatistics.GpuStatisticsLatency = latency;
	mStatistics.InstancesCulled = statistics.InstancesCulled;
	mStatistics.LodClusters = statistics.LodClusters;
	mStatistics.LodTriangles = statistics.LodTriangles;
	mStatistics.VisibleClusters = statistics.VisibleClusters;
	mStatistics.VisibleTriangles = statistics.VisibleTriangles;
	mStatistics.FrustumCulledClusters = statistics.FrustumCulled;
	mStatistics.ConeCulledClusters = statistics.ConeCulled;
	mStatistics.OverflowDraws = statistics.Overflow;
	mStatistics.HierarchyVisitedNodes = statistics.HierarchyVisitedNodes;
	mStatistics.HierarchyLeafTests = statistics.HierarchyLeafTests;
	mStatistics.HierarchyQueueOverflow = statistics.HierarchyQueueOverflow;
	mStatistics.HierarchyVisitOverflow = statistics.HierarchyVisitOverflow;
	mStatistics.HierarchyFallbacks = statistics.HierarchyFallbacks;
	for (uint32_t level = 0; level < 8; ++level) {
		mStatistics.LodHistogram[level] = statistics.LodHistogram[level];
	}
	mStatistics.InstancesOccludedPhase1 = statistics.InstancesOccludedMain;
	mStatistics.InstancesRevivedPhase2 = statistics.InstancesRevived;
	mStatistics.ClustersOccludedPhase1 = statistics.ClustersOccludedMain;
	mStatistics.ClustersRevivedPhase2 = statistics.ClustersRevived;
	mStatistics.ClustersPostInstances = statistics.ClustersPostInstances;
	mStatistics.ClustersOccludedPhase2 = statistics.ClustersOccludedPost;
	mStatistics.Phase2Triangles = statistics.PostTriangles;
	mStatistics.OccludedListOverflow = statistics.OccludedListOverflow;
}

void VirtualGeometryRenderer::uploadFrame(RENDER::Renderer& renderer) {
	if (mActivePath == VirtualGeometrySelectionPath::GPU) {
		// Draw commands and records are written by vgClusterCull; only the instance table comes from the CPU.
		if (!mInstanceBuffer || mInstances.size() > mInstanceCapacity) {
			mInstanceCapacity = GrowCapacity(mInstanceCapacity, mInstances.size());
			mInstanceBuffer = renderer.createStorageBuffer(nullptr, mInstanceCapacity, sizeof(InstanceGpu), RENDER::BufferUsage::STORAGE);
		}
		UploadChunked(renderer, mInstanceBuffer, mInstances.data(), mInstances.size() * sizeof(InstanceGpu));
		return;
	}
	auto& commands = mCommandScratch;
	auto& records = mRecordScratch;
	commands.clear();
	records.clear();
	for (auto& [key, batch] : mBatches) {
		batch.FirstDraw = static_cast<uint32_t>(commands.size());
		batch.DrawCount = static_cast<uint32_t>(batch.Commands.size());
		for (size_t i = 0; i < batch.Commands.size(); ++i) {
			auto command = batch.Commands[i];
			// The per-draw index reaches the shader through the instance-rate stream: instance-rate attribute fetch
			// includes FirstInstance on Vulkan and DirectX 12 (SV_InstanceID would not on DX12).
			command.FirstInstance = static_cast<uint32_t>(commands.size());
			commands.push_back(command);
			auto record = batch.Records[i];
			if (key.Visibility) {
				record.LodOrVertexBase = batch.PageLease ? batch.PageLease->vertexWordOffset() : 0u;
				record.GroupOrIndexBase = batch.PageLease ? batch.PageLease->indexWordOffset() : 0u;
			}
			records.push_back(record);
		}
		batch.Commands = {};
		batch.Records = {};
	}
	mDrawCount = static_cast<uint32_t>(commands.size());

	if (!mInstanceBuffer || mInstances.size() > mInstanceCapacity) {
		mInstanceCapacity = GrowCapacity(mInstanceCapacity, mInstances.size());
		mInstanceBuffer = renderer.createStorageBuffer(nullptr, mInstanceCapacity, sizeof(InstanceGpu), RENDER::BufferUsage::STORAGE);
	}
	if (!mIndirectBuffer || mDrawCount > mDrawCapacity) {
		mDrawCapacity = GrowCapacity(mDrawCapacity, mDrawCount);
		mIndirectBuffer = renderer.createStorageBuffer(
			nullptr, mDrawCapacity, sizeof(RENDER::DrawIndexedIndirectCommand), RENDER::BufferUsage::STORAGE | RENDER::BufferUsage::INDIRECT);
		mDrawRecordBuffer = renderer.createStorageBuffer(nullptr, mDrawCapacity, sizeof(DrawRecordGpu), RENDER::BufferUsage::STORAGE);
	}
	if (!mDrawIndexStream || mDrawCount > mDrawIndexCapacity) {
		mDrawIndexCapacity = GrowCapacity(mDrawIndexCapacity, mDrawCount);
		std::vector<uint32_t> identity(mDrawIndexCapacity);
		std::iota(identity.begin(), identity.end(), 0u);
		mDrawIndexStream = RENDER::CreateGpuDrivenVertexBuffer(identity.data(), identity.size(), sizeof(uint32_t));
	}
	UploadChunked(renderer, mInstanceBuffer, mInstances.data(), mInstances.size() * sizeof(InstanceGpu));
	UploadChunked(renderer, mIndirectBuffer, commands.data(), commands.size() * sizeof(RENDER::DrawIndexedIndirectCommand));
	UploadChunked(renderer, mDrawRecordBuffer, records.data(), records.size() * sizeof(DrawRecordGpu));
}

void VirtualGeometryRenderer::drawGeometry(RENDER::Renderer& renderer, const VirtualGeometryDrawBindings& bindings) {
	drawBatches(renderer, bindings, false);
}

void VirtualGeometryRenderer::drawVisibility(RENDER::Renderer& renderer, const VirtualGeometryDrawBindings& bindings,
	const std::shared_ptr<RENDER::ShaderInterface>& shader, const std::shared_ptr<RENDER::FrameBufferInterface>& target) {
	mSoftwareRasterHwCount.reset();
	if (!mVisibilityActive || !shader) {
		return;
	}
	// Only the last batch may contribute a SW suffix: earlier equal-depth winners must keep precedence.
	if (mSettings.SoftwareRaster && !mGpuDrawActive && !mBatches.empty() && target && target->getDepth()
		&& target->getDepth()->getFormat() == RENDER::PixelFormat::DEPTH32_FLOAT && target->getTextures().size() == 1
		&& target->getTextures().front()->getFormat() == RENDER::PixelFormat::RG32_INT && target->getWidth() <= 1920 && target->getHeight() <= 1080
		&& mClusterMaterial->isDepthTest() && mClusterMaterial->isDepthWriting() && mClusterMaterial->getDepthFunc() == RENDER::DepthFunction::LESS) {
		const auto& batch = mBatches.rbegin()->second;
		if (mBatches.rbegin()->first.Visibility && batch.DrawCount && !batch.PageLease && !batch.Material->isBackfaceCulling()) {
			const auto& buffers = batch.Asset->gpuBuffers();
			VirtualGeometrySoftwareRaster::Input input {};
			input.FirstDraw = batch.FirstDraw;
			input.DrawCount = batch.DrawCount;
			input.Width = static_cast<uint32_t>(target->getWidth());
			input.Height = static_cast<uint32_t>(target->getHeight());
			input.Vertices = buffers.ResolveVertices;
			input.Indices = buffers.ResolveIndices;
			input.Clusters = buffers.Clusters;
			input.DrawRecords = mDrawRecordBuffer;
			input.Instances = mInstanceBuffer;
			input.EngineUbo = bindings.EngineUbo;
			renderer.resetFrameBuffer();
			try {
				if (!mSoftwareRaster) {
					mSoftwareRaster = std::make_unique<VirtualGeometrySoftwareRaster>();
				}
				if (mSoftwareRaster->prepare(renderer, input)) {
					mSoftwareRasterHwCount = mSoftwareRaster->countBuffer();
					mSoftwareRasterFirstDraw = batch.FirstDraw;
					mStatistics.SoftwareRasterScheduled = true;
				}
			} catch (const std::exception& error) {
				std::cerr << "VG_SOFTWARE_RASTER_FALLBACK " << error.what() << '\n';
			}
			renderer.setFrameBuffer(target);
			renderer.setViewport({ { 0, 0 }, { float(input.Width), float(input.Height) } });
			renderer.resetScissor();
		}
	}
	if (mSoftwareRaster) {
		mStatistics.SoftwareRasterGpuBytes = mSoftwareRaster->gpuBytes();
	}
	drawBatches(renderer, bindings, false, shader);
	if (mSoftwareRasterHwCount) {
		mSoftwareRaster->merge(renderer);
		mSoftwareRasterHwCount.reset();
	}
}

void VirtualGeometryRenderer::resolveVisibility(
	RENDER::Renderer& renderer, const VirtualGeometryDrawBindings& bindings, const std::shared_ptr<RENDER::TextureInterface>& ids) {
	if (!mVisibilityActive || !mDrawCount) {
		return;
	}
	renderer.resetDepth();
	renderer.resetStencil();
	renderer.resetBlending();
	renderer.setCull(RENDER::CullFace::NONE);
	for (auto next = mBatches.begin(); next != mBatches.end();) {
		const auto& [key, batch] = *next++;
		if (!key.Visibility || !batch.DrawCount) {
			continue;
		}
		// Raster batches use separate IA buffers per page. Resolve can cover a
		// contiguous run of the same material with a single fullscreen draw.
		uint32_t binDrawCount = batch.DrawCount;
		while (next != mBatches.end() && next->first.Visibility && next->second.Asset == batch.Asset && next->second.Material == batch.Material) {
			binDrawCount += next->second.DrawCount;
			++next;
		}
		copySurfaceUniforms(*mResolveMaterial, *batch.Material);
		renderer.setShader(mResolveMaterial->getShader());
		mResolveMaterial->bind(bindings.EmptyTexture, true);
		renderer.setUniformBuffer("engine_UBO", bindings.EngineUbo);
		renderer.setUniformBuffer("engine_Frame", bindings.FrameUbo);
		const std::array<uint32_t, 4> range { batch.FirstDraw, binDrawCount, 0, 0 };
		renderer.updateUniformBuffer(mResolveRange, range);
		renderer.setUniformBuffer("engine_VgResolveRange", mResolveRange);
		renderer.setStorageBuffer(InstanceBufferName, mInstanceBuffer);
		renderer.setStorageBuffer(DrawBufferName, mDrawRecordBuffer);
		const auto& buffers = batch.Asset->gpuBuffers();
		renderer.setStorageBuffer("engine_VgResolveVertices", batch.PageLease ? batch.PageLease->resolveStorage() : buffers.ResolveVertices);
		renderer.setStorageBuffer("engine_VgResolveIndices", batch.PageLease ? batch.PageLease->resolveStorage() : buffers.ResolveIndices);
		renderer.setStorageBuffer("engine_VgResolveClusters", buffers.Clusters);
		renderer.setTexture("engine_VgVisibility", ids);
		renderer.setPrimitiveMode(RENDER::PrimitiveMode::TRIANGLES);
		renderer.draw(3, 0, 1);
		mResolveMaterial->unbind();
		++mStatistics.ResolveBins;
	}
}

void VirtualGeometryRenderer::drawOcclusionPost(RENDER::Renderer& renderer, const VirtualGeometryDrawBindings& bindings) {
	if (!mOcclusionPostDone || !mGpuDrawActive || (mGpuFrame.Occlusion.DebugFlags & VG_OCCLUSION_DEBUG_SKIP_POST) != 0u) {
		return;
	}
	drawBatches(renderer, bindings, true);
}

void VirtualGeometryRenderer::drawBatches(RENDER::Renderer& renderer, const VirtualGeometryDrawBindings& bindings, bool post,
	const std::shared_ptr<RENDER::ShaderInterface>& visibilityShader) {
	if (mBatches.empty() || !mClusterMaterial || (!mDrawCount && !mGpuDrawActive)) {
		return;
	}
	// Post segments: counters after the phase-1 ones, draws after the phase-1 range (VirtualGeometryGpuFrame).
	const uint32_t postDrawOffset = post ? mGpuFrame.DrawCapacity : 0u;
	const uint32_t postSegmentOffset = post ? static_cast<uint32_t>(mGpuFrame.Segments.size()) : 0u;
	const auto& drawRecords = mGpuDrawActive ? mGpuSelection.drawRecordBuffer() : mDrawRecordBuffer;
	const auto& drawIndexStream = mGpuDrawActive ? mGpuSelection.drawIndexStream() : mDrawIndexStream;
	auto* driver = renderer.getDriver();
	const auto shader = visibilityShader ? visibilityShader : mClusterMaterial->getShader();
	const auto visibilityLayout = visibilityShader
		? RENDER::VertexLayout { mLayout.streams, { mLayout.attributes.front(), mLayout.attributes.back() } }
		: RENDER::VertexLayout {};
	const auto& layout = visibilityShader ? visibilityLayout : mLayout;
	constexpr uint32_t meshGroupsPerCluster = 4;
	static_assert(VMeshMaxClusterTriangles == meshGroupsPerCluster * 32u);
	uint32_t meshBatchLimit = 0;
	if (visibilityShader && !mGpuDrawActive && mSettings.MeshShaders) {
		const auto features = renderer.gpuFeatures();
		if (features.MeshShader) {
			meshBatchLimit = features.MaxMeshWorkGroupCountX / meshGroupsPerCluster;
			if (!mMeshVisibilityAttempted) {
				mMeshVisibilityAttempted = true;
				try {
					mMeshVisibilityShader = RESOURCES::ShaderLoader::Create("/shaders/virtualGeometry/vgMeshVisibility.shader");
				} catch (const std::exception& error) {
					std::cerr << "VG_MESH_VISIBILITY_FALLBACK " << error.what() << '\n';
				}
			}
		}
	}
	constexpr uint32_t stride = sizeof(RENDER::DrawIndexedIndirectCommand);
	for (auto& [key, batch] : mBatches) {
		const auto drawCount = batch.DrawCount;
		if (!drawCount || bool(visibilityShader) != key.Visibility) {
			continue;
		}
		if (!visibilityShader) {
			copySurfaceUniforms(*mClusterMaterial, *batch.Material);
		}
		renderer.setDepth({ mClusterMaterial->isDepthTest() ? mClusterMaterial->getDepthFunc() : RENDER::DepthFunction::ALWAYS,
			mClusterMaterial->isDepthWriting() });
		renderer.setCull(batch.Material->isBackfaceCulling() ? RENDER::CullFace::BACK : RENDER::CullFace::NONE);
		renderer.resetBlending();
		// The optional software suffix writes a GPU count for the remaining indexed prefix.
		const bool softwareSuffix = visibilityShader && mSoftwareRasterHwCount && batch.FirstDraw == mSoftwareRasterFirstDraw;
		const bool mesh = meshBatchLimit && mMeshVisibilityShader && !softwareSuffix;
		const auto& activeShader = mesh ? mMeshVisibilityShader : shader;
		const auto& reflected = activeShader->getReflection().mNameToUniforms;
		renderer.setShader(activeShader);
		if (!visibilityShader) {
			mClusterMaterial->bind(bindings.EmptyTexture, true);
		}
		if (reflected.contains("engine_UBO")) {
			renderer.setUniformBuffer("engine_UBO", bindings.EngineUbo);
		}
		if (reflected.contains("engine_Frame")) {
			renderer.setUniformBuffer("engine_Frame", bindings.FrameUbo);
		}
		if (reflected.contains(InstanceBufferName)) {
			renderer.setStorageBuffer(InstanceBufferName, mInstanceBuffer);
		}
		if (reflected.contains(DrawBufferName)) {
			renderer.setStorageBuffer(DrawBufferName, drawRecords);
		}
		const auto& gpu = batch.Asset->gpuBuffers();
		if (mesh) {
			renderer.setStorageBuffer("engine_VgResolveVertices", batch.PageLease ? batch.PageLease->resolveStorage() : gpu.ResolveVertices);
			renderer.setStorageBuffer("engine_VgResolveIndices", batch.PageLease ? batch.PageLease->resolveStorage() : gpu.ResolveIndices);
			renderer.setStorageBuffer("engine_VgResolveClusters", gpu.Clusters);
			for (uint32_t done = 0; done < drawCount;) {
				const uint32_t count = std::min(drawCount - done, meshBatchLimit);
				const uint32_t first = batch.FirstDraw + done;
				renderer.setPushConstant(RENDER::ShaderType::MESH, 0, sizeof(first), &first);
				renderer.execute([driver, groups = count * meshGroupsPerCluster, pageLease = batch.PageLease]() { driver->drawMeshTasks(groups); });
				++mStatistics.MeshShaderCalls;
				done += count;
			}
			continue;
		}
		renderer.execute(
			[driver, layout, vertices = batch.PageLease ? batch.PageLease->vertices() : gpu.Vertices,
				indices = batch.PageLease ? batch.PageLease->indices() : gpu.Indices, pageLease = batch.PageLease, drawIndex = drawIndexStream]() {
				driver->setVertexStreams(layout, { { ClusterVertexBinding, vertices }, { DrawIndexBinding, drawIndex } });
				driver->setIndexBuffer(indices);
			});
		renderer.setPrimitiveMode(RENDER::PrimitiveMode::TRIANGLES);
		if (mGpuDrawActive) {
			// One draw per batch: the GPU wrote the segment and its counter; maxDrawCount is the segment capacity.
			renderer.drawIndexedIndirectCount(mGpuSelection.indirectBuffer(), (size_t(batch.FirstDraw) + postDrawOffset) * stride,
				mGpuSelection.segmentCountBuffer(), (size_t(batch.Segment) + postSegmentOffset) * sizeof(uint32_t), drawCount, stride);
			++mStatistics.IndirectCalls;
			mClusterMaterial->unbind();
			continue;
		}
		if (softwareSuffix) {
			renderer.drawIndexedIndirectCount(mIndirectBuffer, size_t(batch.FirstDraw) * stride, mSoftwareRasterHwCount, 0, drawCount, stride);
			++mStatistics.IndirectCalls;
			continue;
		}
		for (uint32_t done = 0; done < drawCount;) {
			const uint32_t count = std::min(drawCount - done, mMaxDrawIndirectCount);
			renderer.drawIndexedIndirect(mIndirectBuffer, size_t(batch.FirstDraw + done) * stride, count, stride);
			++mStatistics.IndirectCalls;
			done += count;
		}
		if (!visibilityShader) {
			mClusterMaterial->unbind();
		}
	}
	renderer.execute([driver]() { driver->resetVertexStreams(); });
}
}
