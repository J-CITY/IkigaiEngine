#include "virtualMeshAsset.h"
#include "virtualGeometryModule/runtime/virtualMeshPageSource.h"

#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/backends/interface/indexBufferInterface.h"
#include "renderModule/backends/interface/meshInterface.h"
#include "renderModule/backends/interface/modelInterface.h"
#include "renderModule/backends/interface/storageBufferInterface.h"
#include "renderModule/backends/interface/vertexBufferInterface.h"
#include "renderModule/backends/meshFactory.h"
#include "virtualGeometryModule/format/vmeshEncoding.h"

#include <iostream>
#include <stdexcept>
#include <unordered_map>

namespace IKIGAI::VG {
namespace {
	VMeshData StreamedAssetData(const std::shared_ptr<const VirtualMeshPageSource>& source) {
		if (!source) {
			throw std::invalid_argument("Streamed asset requires a page source");
		}
		auto data = source->metadata().FallbackData;
		data.Clusters = source->metadata().Clusters;
		return data;
	}

	struct TriangleRange {
		uint32_t MaterialSlot = 0;
		uint32_t IndexOffset = 0;
		uint32_t IndexCount = 0;
	};

	MATH::Vector3f ToVector(const VMeshFloat3& value) {
		return { value.X, value.Y, value.Z };
	}

	Vertex DecodeVertex(const VMeshVertex& source) {
		const auto normal = ToVector(DecodeNormal(source.Normal));
		const auto tangent = DecodeTangent(source.Tangent);
		const auto tangentVector = ToVector(tangent.Tangent);
		const auto bitangent = MATH::Vector3f::Cross(normal, tangentVector) * tangent.BitangentSign;
		return Vertex(
			{ source.Position[0], source.Position[1], source.Position[2] }, { source.Uv[0], source.Uv[1] }, normal, tangentVector, bitangent);
	}
}

bool IsVirtualGeometryGpuPathSupported() {
	auto* driver = RENDER::DriverInterface::Get();
	if (!driver) {
		return false;
	}
	const auto backend = RENDER::DriverInterface::settings.backend;
	if (backend != RENDER::RenderSettings::Backend::VULKAN && backend != RENDER::RenderSettings::Backend::DIRECTX12) {
		return false;
	}
	const auto features = driver->gpuFeatures();
	return features.DrawIndirect && features.BufferUsageFlags && features.MaxDrawIndirectCount > 0;
}

VirtualMeshAsset::VirtualMeshAsset(std::string path, const VMeshData& data, bool createClusterBuffersFlag,
	std::shared_ptr<const VirtualMeshPageSource> pageSource, bool visibilityBuffers)
	: mPath(std::move(path))
	, mPageSource(std::move(pageSource))
	, mHeader(data.Header)
	, mClusters(data.Clusters) {
	for (const auto& cluster : mClusters) {
		if (cluster.LodLevel == 0) {
			mLeafTriangleCount += cluster.IndexCount / 3;
		}
	}
	mCutBounds = ComputeSlotCutBounds(mClusters, mHeader.MaterialSlotCount);
	mHierarchy = BuildVirtualGeometryHierarchy(mClusters);
	createFallbackModel(data);
	if (createClusterBuffersFlag) {
		createClusterBuffers(data, visibilityBuffers);
	}
}

VirtualMeshAsset::VirtualMeshAsset(std::string path, std::shared_ptr<const VirtualMeshPageSource> source, bool visibilityBuffers)
	: VirtualMeshAsset(std::move(path), StreamedAssetData(source), false, source) {
	mStreamsPages = true;
	// Only the immutable page-local cluster table stays resident. The pool supplies
	// vertices and indices from the exact same leased pages used for rasterization.
	if (visibilityBuffers && IsVirtualGeometryGpuPathSupported() && RENDER::DriverInterface::Get()->gpuFeatures().FragmentPrimitiveId) {
		try {
			mGpu.Clusters = RENDER::DriverInterface::Get()->createStorageBuffer(
				mClusters.data(), mClusters.size(), sizeof(VMeshCluster), RENDER::BufferUsage::STORAGE);
			if (mGpu.Clusters) {
				mGpuBytes = mClusters.size() * sizeof(VMeshCluster);
			}
		} catch (const std::exception& error) {
			std::cerr << "VG_STREAM_VISIBILITY_FALLBACK " << mPath << ": " << error.what() << '\n';
		}
	}
}

bool VirtualMeshAsset::streamsPages() const {
	return mStreamsPages;
}
VirtualMeshAsset::~VirtualMeshAsset() = default;

const std::string& VirtualMeshAsset::path() const {
	return mPath;
}

const std::shared_ptr<const VirtualMeshPageSource>& VirtualMeshAsset::pageSource() const {
	return mPageSource;
}

const VMeshHeader& VirtualMeshAsset::header() const {
	return mHeader;
}

const std::vector<VMeshCluster>& VirtualMeshAsset::clusters() const {
	return mClusters;
}

const VirtualGeometryHierarchy& VirtualMeshAsset::hierarchy() const {
	return mHierarchy;
}

uint32_t VirtualMeshAsset::materialSlotCount() const {
	return mHeader.MaterialSlotCount;
}

uint32_t VirtualMeshAsset::leafTriangleCount() const {
	return mLeafTriangleCount;
}

uint32_t VirtualMeshAsset::fallbackTriangleCount() const {
	return mFallbackTriangleCount;
}

bool VirtualMeshAsset::hasClusterBuffers() const {
	return mGpu.Vertices && mGpu.Indices;
}

const VirtualMeshGpuBuffers& VirtualMeshAsset::gpuBuffers() const {
	return mGpu;
}

const std::shared_ptr<RENDER::ModelInterface>& VirtualMeshAsset::fallbackModel() const {
	return mFallbackModel;
}

size_t VirtualMeshAsset::gpuBytes() const {
	return mGpuBytes;
}

const VirtualGeometrySlotCutBounds& VirtualMeshAsset::cutBounds() const {
	return mCutBounds;
}

void VirtualMeshAsset::createFallbackModel(const VMeshData& data) {
	// Fallback ranges are optional in the format; the coarsest DAG level (root clusters) is an equivalent
	// crack-free representation when the cooker did not emit them.
	std::vector<TriangleRange> ranges;
	for (const auto& range : data.FallbackRanges) {
		ranges.push_back({ range.MaterialSlot, range.IndexOffset, range.IndexCount });
	}
	if (ranges.empty()) {
		for (const auto& cluster : data.Clusters) {
			if (cluster.Flags & VMESH_CLUSTER_ROOT) {
				ranges.push_back({ cluster.MaterialSlot, cluster.IndexOffset, cluster.IndexCount });
			}
		}
	}
	std::vector<std::shared_ptr<RENDER::MeshInterface>> meshes;
	for (uint32_t slot = 0; slot < data.Header.MaterialSlotCount; ++slot) {
		std::vector<Vertex> vertices;
		std::vector<unsigned> indices;
		std::unordered_map<uint32_t, unsigned> remap;
		for (const auto& range : ranges) {
			if (range.MaterialSlot != slot) {
				continue;
			}
			if (uint64_t(range.IndexOffset) + range.IndexCount > data.Indices.size() || range.IndexCount % 3 != 0) {
				throw std::runtime_error("Virtual mesh fallback range exceeds the index section: " + mPath);
			}
			for (uint32_t i = 0; i < range.IndexCount; ++i) {
				const uint32_t source = data.Indices[range.IndexOffset + i];
				if (source >= data.Vertices.size()) {
					throw std::runtime_error("Virtual mesh fallback index exceeds the vertex section: " + mPath);
				}
				const auto [found, inserted] = remap.try_emplace(source, static_cast<unsigned>(vertices.size()));
				if (inserted) {
					vertices.push_back(DecodeVertex(data.Vertices[source]));
				}
				indices.push_back(found->second);
			}
		}
		if (indices.empty()) {
			continue;
		}
		mFallbackTriangleCount += static_cast<uint32_t>(indices.size() / 3);
		if (auto mesh = RENDER::CreateMesh(vertices, indices, slot)) {
			meshes.push_back(std::move(mesh));
		}
	}
	mFallbackModel = RENDER::CreateEmptyModel(mPath);
	if (!mFallbackModel) {
		return;
	}
	mFallbackModel->setMeshes(meshes);
	std::vector<std::string> names;
	for (uint32_t slot = 0; slot < data.Header.MaterialSlotCount; ++slot) {
		names.push_back("slot" + std::to_string(slot));
	}
	mFallbackModel->setMaterialNames(names);
	if (!meshes.empty()) {
		mFallbackModel->computeBoundingSphere();
	}
}

void VirtualMeshAsset::createClusterBuffers(const VMeshData& data, bool visibilityBuffers) {
	auto* driver = RENDER::DriverInterface::Get();
	if (!driver || data.Vertices.empty() || data.Indices.empty()) {
		return;
	}
	mGpu.Vertices = RENDER::CreateGpuDrivenVertexBuffer(data.Vertices.data(), data.Vertices.size(), sizeof(VMeshVertex));
	mGpu.Indices = RENDER::CreateGpuDrivenIndexBuffer(data.Indices.data(), data.Indices.size());
	mGpu.Clusters = driver->createStorageBuffer(data.Clusters.data(), data.Clusters.size(), sizeof(VMeshCluster), RENDER::BufferUsage::STORAGE);
	if (!mHierarchy.Nodes.empty()) {
		mGpu.HierarchyNodes = driver->createStorageBuffer(
			mHierarchy.Nodes.data(), mHierarchy.Nodes.size(), sizeof(VirtualGeometryHierarchyNode), RENDER::BufferUsage::STORAGE);
		mGpu.HierarchyClusters
			= driver->createStorageBuffer(mHierarchy.ClusterIds.data(), mHierarchy.ClusterIds.size(), sizeof(uint32_t), RENDER::BufferUsage::STORAGE);
	}
	mGpuBytes = data.Vertices.size() * sizeof(VMeshVertex) + data.Indices.size() * sizeof(uint32_t) + data.Clusters.size() * sizeof(VMeshCluster);
	mGpuBytes += mHierarchy.bytes();
	if (visibilityBuffers) {
		static_assert(sizeof(VMeshVertex) == 7 * sizeof(uint32_t));
		mGpu.ResolveVertices
			= driver->createStorageBuffer(data.Vertices.data(), data.Vertices.size() * 7, sizeof(uint32_t), RENDER::BufferUsage::STORAGE);
		mGpu.ResolveIndices = driver->createStorageBuffer(data.Indices.data(), data.Indices.size(), sizeof(uint32_t), RENDER::BufferUsage::STORAGE);
		mGpuBytes += data.Vertices.size() * sizeof(VMeshVertex) + data.Indices.size() * sizeof(uint32_t);
	}
}
}
