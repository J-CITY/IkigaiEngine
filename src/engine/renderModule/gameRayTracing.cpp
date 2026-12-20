#include "backends/interface/storageBufferInterface.h"
#include "backends/interface/uniformBufferInterface.h"
#include "gameRenderer.h"
#include "instanceBatch.h"
#include "render.h"
#include "renderGraph/computeStage.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/shaderManager.h"
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <set>
#include <unordered_map>

namespace IKIGAI::RENDER {
namespace {
	constexpr size_t RayAlbedoCapacity = 64;
	constexpr size_t RayInstanceCapacity = 4096;
	// Secondary hits have one albedo texture and scalar BRDF factors. A full
	// linear layer replaces the base, while detail only changes the primary
	// surface's normal and roughness. Never flatten a partial or masked blend.
	const PbrLayerDescriptor* raySurfaceLayer(const MaterialInterface& material) {
		const auto& layers = material.pbrLayers();
		const PbrLayerDescriptor* surface = nullptr;
		for (const auto& layer : layers.Layers) {
			if (!layer.Enabled || layer.Weight == 0.f || layer.BlendMode == PbrBlendMode::Detail) {
				continue;
			}
			if (layer.BlendMode != PbrBlendMode::Linear || layer.Weight != 1.f || !layer.MaskMap.empty()) {
				throw UnsupportedRayTracing("Ray tracing requires a full unmasked PBR layer: " + material.getPath());
			}
			surface = &layer;
		}
		const auto& mapping = surface ? surface->Mapping : layers.Mapping;
		if (mapping.Projection != PbrProjection::UV || mapping.Parallax != PbrParallaxMode::None) {
			throw UnsupportedRayTracing("Ray tracing requires plain UV mapping: " + material.getPath());
		}
		return surface;
	}

	uint32_t rayCoverage(const MaterialInterface& material) {
		const auto& layers = material.pbrLayers();
		// RTInstances.z uses zero for legacy providers and one for opaque surfaces.
		if (layers.AlphaMode == PbrAlphaMode::Opaque) {
			const auto shader = material.getShader();
			return shader && shader->supportsPbrLayers() ? 1u : 0u;
		}
		const float cutoff = layers.AlphaMode == PbrAlphaMode::Masked ? layers.AlphaCutoff : 0.001f;
		return std::bit_cast<uint32_t>(cutoff) + 1u;
	}

	using RaySceneClock = std::chrono::steady_clock;
	double elapsedMilliseconds(RaySceneClock::time_point start) {
		return std::chrono::duration<double, std::milli>(RaySceneClock::now() - start).count();
	}

	bool AppendDdgiBounds(std::vector<DdgiDirtyBounds>& bounds, const BoundingSphere& sphere, MATH::Matrix4f world) {
		if (!std::isfinite(sphere.radius) || sphere.radius <= 0.f) {
			return false;
		}
		DdgiDirtyBounds box;
		for (int axis = 0; axis < 3; ++axis) {
			const float x = world(axis, 0);
			const float y = world(axis, 1);
			const float z = world(axis, 2);
			const float center = x * sphere.position.x + y * sphere.position.y + z * sphere.position.z + world(axis, 3);
			const float extent = std::hypot(x, y, z) * sphere.radius;
			box.Min[axis] = center - extent;
			box.Max[axis] = center + extent;
			if (!std::isfinite(box.Min[axis]) || !std::isfinite(box.Max[axis])) {
				return false;
			}
		}
		bounds.push_back(box);
		return true;
	}

	void hashBytes(uint64_t& hash, const void* ptr, size_t size) {
		const auto* bytes = static_cast<const uint8_t*>(ptr);
		for (size_t i = 0; i < size; ++i) {
			hash ^= bytes[i];
			hash *= 1099511628211ull;
		}
	}
	// Emissive radiance (linear RGB, HDR) is packed into lanes that were unused so the 160 byte std430 stride stays compatible with
	// existing readers: Properties = { roughness, metallic, emissive.r, emissive.g }, UV2 = { u, v, emissive.b, 0 }.
	struct TriangleData {
		MATH::Vector4f P0, P1, P2, N0, N1, N2, Albedo, Properties, UV01, UV2;
	};
	static_assert(sizeof(TriangleData) == 160);
	struct SkinVertex {
		MATH::Vector4f Position, Normal, UV;
		std::array<int32_t, 4> BoneIds;
		MATH::Vector4f Weights;
	};
	struct DeformedVertex {
		MATH::Vector4f Position, Normal, UV;
	};
	struct TriangleUniform {
		MATH::Matrix4f World;
		MATH::Vector4f Albedo, Properties, UVTransform, Emissive;
	};
	static_assert(sizeof(SkinVertex) == 80 && sizeof(DeformedVertex) == 48 && sizeof(TriangleUniform) == 128);
	void dispatchCompute(DriverInterface& driver, const std::shared_ptr<RayTracingProgram>& program, uint32_t count,
		std::map<std::string, std::vector<RayTracingResource>> bindings, const std::array<uint32_t, 4>& options) {
		RayTracingDispatch dispatch;
		dispatch.Program = program;
		dispatch.Extent = { count, 1, 1 };
		dispatch.Bindings = std::move(bindings);
		dispatch.PushConstants.resize(sizeof(options));
		std::memcpy(dispatch.PushConstants.data(), options.data(), sizeof(options));
		RenderStatistics::Get().recordDispatch();
		driver.dispatchComputeProgram(dispatch);
	}
}

std::shared_ptr<RayTracingProgram> LoadRayTracingProgram(Renderer& renderer, const std::string& path) {
	return renderer.getDriver()->createRayTracingProgram(RESOURCES::ShaderLoader::LoadProgramResource(path));
}

struct GameRenderer::RayScene {
	struct GeometrySource {
		std::shared_ptr<MeshInterface> Mesh;
		std::shared_ptr<StorageBufferInterface> Vertices, TriangleIndices;
		std::shared_ptr<VertexBufferInterface> RigidVertices;
		uint32_t VertexCount = 0, TriangleCount = 0;
	};
	struct MeshEntry {
		std::shared_ptr<MeshInterface> Mesh;
		std::shared_ptr<AccelerationStructure> AS;
		std::shared_ptr<VertexBufferInterface> DeformedBuffer;
		std::shared_ptr<GeometrySource> Source;
		uint64_t PoseHash = 0;
	};
	using Key = std::pair<const MeshInterface*, const SKELETON::AnimOffset*>;
	std::map<Key, MeshEntry> Meshes;
	std::map<const MeshInterface*, std::shared_ptr<GeometrySource>> Sources;
	std::shared_ptr<RayTracingProgram> SkinProgram, TriangleProgram;
	std::vector<RayTracingInstance> Instances;
	std::vector<uint64_t> DdgiPoseHashes;
	size_t DroppedInstances = 0;
	size_t DroppedTextures = 0;
};

void GameRenderer::prepareRayTracingScene(const std::vector<RenderChunk>& chunks) {
	auto& renderer = *mContext.render;
	if (!renderer.getDriver()->rayTracingCapabilities().AccelerationStructure) {
		throw UnsupportedRayTracing("RT scene extraction is unavailable on this backend");
	}
	if (!mRayScene) {
		mRayScene = std::make_shared<RayScene>();
		mRayScene->SkinProgram
			= renderer.getDriver()->createComputeProgram(RESOURCES::ShaderLoader::LoadProgramResource("/shaders/raytracing/skinVertices.shader"));
		mRayScene->TriangleProgram
			= renderer.getDriver()->createComputeProgram(RESOURCES::ShaderLoader::LoadProgramResource("/shaders/raytracing/buildTriangles.shader"));
	}
	mRaySceneChanged = false;
	mRenderPipeline->mHistory.beginFrame();
	auto& ddgi = mRenderPipeline->mDdgiScroll;
	ddgi.DirtyBounds.clear();
	ddgi.ResetForMotion = false;
	const bool trackDdgiMotion = mRenderPipeline->mDescriptor.ScreenProbes.DdgiProbeBudget > 0;
	std::vector<uint64_t> ddgiPoseHashes;
	if (!mRayWhite) {
		TextureResource white;
		white.width = white.height = 1;
		white.channels = 4;
		white.colorData = { 255, 255, 255, 255 };
		white.useMipmap = false;
		mRayWhite = renderer.createTexture(white);
	}
	std::vector<std::shared_ptr<TextureInterface>> albedoMaps;
	std::unordered_map<const TextureInterface*, uint32_t> albedoSlots;
	size_t droppedInstances = 0;
	size_t droppedTextures = 0;
	// Three independent change classes: topology (what exists), material (how it
	// shades) and dynamic motion (poses and transforms). Only the first two drop
	// temporal history; motion is reported as a "scene moved" signal instead.
	uint64_t topologyHash = 1469598103934665603ull;
	uint64_t materialHash = 1469598103934665603ull;
	uint64_t dynamicHash = 1469598103934665603ull;
	uint32_t triangleCount = 0;
	std::vector<std::array<uint32_t, 4>> offsets;
	struct TriangleBatch {
		std::shared_ptr<VertexBufferInterface> Vertices;
		std::shared_ptr<RayScene::GeometrySource> Source;
		TriangleUniform Uniform;
		uint32_t Base;
	};
	std::vector<TriangleBatch> batches;
	std::vector<RayTracingInstance> instances;
	std::set<RayScene::Key> active;
	unsigned skinned = 0, builds = 0, refits = 0, skinDispatches = 0;
	auto visit = [&](const auto& drawables) {
		for (const auto& [distance, drawable] : drawables) {
			const auto mesh = drawable.mesh;
			if (!mesh || mesh->rayTracingVertices().empty()) {
				continue;
			}
			if (instances.size() >= RayInstanceCapacity) {
				++droppedInstances;
				continue;
			}
			auto albedoMap = mRayWhite;
			const auto* layer = drawable.material ? raySurfaceLayer(*drawable.material) : nullptr;
			const auto coverage = drawable.material ? rayCoverage(*drawable.material) : 0u;
			if (layer) {
				if (!layer->AlbedoMap.empty()) {
					const auto index = layer - drawable.material->pbrLayers().Layers.data();
					const auto name = "pbr_Layer" + std::to_string(index) + "AlbedoMap";
					const auto* texture = std::get_if<std::shared_ptr<TextureInterface>>(drawable.material->findUniform(name));
					if (!texture || !*texture) {
						throw UnsupportedRayTracing("Missing ray tracing albedo: " + drawable.material->getPath());
					}
					albedoMap = *texture;
				}
			}
			else if (drawable.material) {
				for (const auto* name : { "u_AlbedoMap", "u_DiffuseMap" }) {
					if (auto* value = std::get_if<std::shared_ptr<TextureInterface>>(drawable.material->findUniform(name)); value && *value) {
						albedoMap = *value;
						break;
					}
				}
			}
			if (albedoSlots.size() >= RayAlbedoCapacity && !albedoSlots.contains(albedoMap.get())) {
				++droppedTextures;
				continue;
			}
			const auto [slot, inserted] = albedoSlots.try_emplace(albedoMap.get(), static_cast<uint32_t>(albedoMaps.size()));
			if (inserted) {
				albedoMaps.push_back(albedoMap);
			}
			if (!mesh->morphTargets().empty()) {
				throw UnsupportedRayTracing("Ray tracing does not support morph target geometry");
			}
			const auto* pose = skinningPose(drawable);
			RayScene::Key key { mesh.get(), pose ? drawable.mAnimOffset : nullptr };
			active.insert(key);
			uint64_t poseHash = 1469598103934665603ull;
			if (pose) {
				hashBytes(poseHash, pose->Current.data(), sizeof(pose->Current));
				++skinned;
			}
			auto found = mRayScene->Meshes.find(key);
			if (found == mRayScene->Meshes.end()) {
				found = mRayScene->Meshes.emplace(key, RayScene::MeshEntry {}).first;
			}
			auto& entry = found->second;
			entry.Mesh = mesh;
			if (!entry.Source) {
				auto& source = mRayScene->Sources[mesh.get()];
				if (!source) {
					source = std::make_shared<RayScene::GeometrySource>();
					source->Mesh = mesh;
					std::vector<SkinVertex> input;
					std::vector<DeformedVertex> rigid;
					for (const auto& vertex : mesh->rayTracingVertices()) {
						const MATH::Vector4f p { vertex.position.x, vertex.position.y, vertex.position.z, 1 },
							n { vertex.normal.x, vertex.normal.y, vertex.normal.z, 0 }, uv { vertex.texCoord.x, vertex.texCoord.y, 0, 0 };
						std::array<int32_t, 4> boneIds {};
						for (size_t j = 0; j < 4; ++j) {
							boneIds[j] = static_cast<int32_t>(vertex.m_BoneIDs[j]);
						}
						input.push_back({ p, n, uv, boneIds, vertex.m_Weights });
						rigid.push_back({ p, n, uv });
					}
					source->VertexCount = static_cast<uint32_t>(input.size());
					source->Vertices = renderer.createStorageBuffer(input.data(), input.size(), sizeof(SkinVertex));
					source->RigidVertices = renderer.getDriver()->createRayTracingVertexBuffer(rigid.data(), rigid.size(), sizeof(DeformedVertex));
					std::vector<std::array<uint32_t, 4>> indices;
					const auto& original = mesh->rayTracingIndices();
					const auto count = original.empty() ? input.size() : original.size();
					for (size_t i = 0; i + 2 < count; i += 3) {
						const std::array<uint32_t, 4> row { original.empty() ? static_cast<uint32_t>(i) : original[i],
							original.empty() ? static_cast<uint32_t>(i + 1) : original[i + 1],
							original.empty() ? static_cast<uint32_t>(i + 2) : original[i + 2], 0 };
						for (size_t j = 0; j < 3; ++j) {
							if (row[j] >= input.size()) {
								throw std::runtime_error("RT triangle index exceeds vertex count");
							}
						}
						indices.push_back(row);
					}
					source->TriangleCount = static_cast<uint32_t>(indices.size());
					if (indices.empty()) {
						throw std::runtime_error("RT mesh needs triangle geometry");
					}
					source->TriangleIndices = renderer.createStorageBuffer(indices.data(), indices.size(), sizeof(indices[0]));
				}
				entry.Source = source;
			}
			if (pose && (!entry.DeformedBuffer || entry.PoseHash != poseHash)) {
				if (!entry.DeformedBuffer) {
					entry.DeformedBuffer
						= renderer.getDriver()->createRayTracingVertexBuffer(nullptr, entry.Source->VertexCount, sizeof(DeformedVertex));
				}
				dispatchCompute(*renderer.getDriver(), mRayScene->SkinProgram, entry.Source->VertexCount,
					{ { "0:0", { entry.Source->Vertices } }, { "0:1", { pose->CurrentUbo } }, { "0:2", { entry.DeformedBuffer } } },
					{ entry.Source->VertexCount, 0, 0, 0 });
				++skinDispatches;
				entry.PoseHash = poseHash;
				if (entry.AS) {
					renderer.getDriver()->refitBottomLevelAS(entry.AS);
					++refits;
				}
			}
			if (!entry.AS) {
				RayTracingGeometry geometry;
				geometry.Vertices = pose ? entry.DeformedBuffer : entry.Source->RigidVertices;
				geometry.Indices = mesh->rayTracingIndexBuffer();
				geometry.VertexCount = entry.Source->VertexCount;
				geometry.VertexStride = sizeof(DeformedVertex);
				geometry.IndexCount = static_cast<uint32_t>(mesh->getIndexCount());
				geometry.Opaque = false;
				entry.AS = renderer.getDriver()->createBottomLevelAS({ geometry }, pose != nullptr);
				++builds;
			}
			MATH::Vector4f albedo { .7f, .7f, .7f, 1 };
			float roughness = .5f, metallic = 0;
			MATH::Vector2f tiling { 1, 1 }, offset { 0, 0 };
			const auto emissive = drawable.material ? drawable.material->emissive().radiance() : MATH::Vector3f { 0, 0, 0 };
			if (layer) {
				albedo = layer->Color;
				roughness = layer->Roughness;
				metallic = layer->Metallic;
				tiling = layer->Tiling;
				offset = layer->Offset;
			}
			else if (drawable.material) {
				for (const auto* name : { "data_UBOu_Albedo", "data_UBOu_Diffuse", "u_Diffuse" }) {
					if (auto* v = std::get_if<MATH::Vector4f>(drawable.material->findUniform(name))) {
						albedo = *v;
						break;
					}
				}
				if (auto* v = std::get_if<float>(drawable.material->findUniform("data_UBOu_Roughness"))) {
					roughness = *v;
				}
				if (auto* v = std::get_if<float>(drawable.material->findUniform("data_UBOu_Metallic"))) {
					metallic = *v;
				}
				if (auto* v = std::get_if<MATH::Vector2f>(drawable.material->findUniform("data_UBOu_TextureTiling"))) {
					tiling = *v;
				}
				if (auto* v = std::get_if<MATH::Vector2f>(drawable.material->findUniform("data_UBOu_TextureOffset"))) {
					offset = *v;
				}
			}
			const auto* identity = mesh.get();
			hashBytes(topologyHash, &identity, sizeof(identity));
			hashBytes(topologyHash, &key.second, sizeof(key.second));
			hashBytes(dynamicHash, &poseHash, sizeof(poseHash));
			hashBytes(dynamicHash, &drawable.world, sizeof(drawable.world));
			albedo.x *= drawable.tint.x;
			albedo.y *= drawable.tint.y;
			albedo.z *= drawable.tint.z;
			hashBytes(materialHash, &albedo, sizeof(albedo));
			hashBytes(materialHash, &emissive, sizeof(emissive));
			hashBytes(materialHash, &roughness, sizeof(roughness));
			hashBytes(materialHash, &metallic, sizeof(metallic));
			const auto* textureIdentity = albedoMap.get();
			const auto revision = albedoMap->getRevision();
			hashBytes(materialHash, &textureIdentity, sizeof(textureIdentity));
			hashBytes(materialHash, &revision, sizeof(revision));
			hashBytes(materialHash, &tiling, sizeof(tiling));
			hashBytes(materialHash, &offset, sizeof(offset));
			hashBytes(materialHash, &coverage, sizeof(coverage));
			offsets.push_back({ triangleCount, slot->second + 1, coverage, 0 });
			batches.push_back({ pose ? entry.DeformedBuffer : entry.Source->RigidVertices, entry.Source,
				{ MATH::Matrix4f::Transpose(drawable.world), albedo, { roughness, metallic, 0, 0 }, { tiling.x, tiling.y, offset.x, offset.y },
				{ emissive.x, emissive.y, emissive.z, 0 } },
				triangleCount });
			triangleCount += entry.Source->TriangleCount;
			RayTracingInstance instance;
			instance.BottomLevel = found->second.AS;
			instance.Transform = drawable.world;
			instance.CustomIndex = static_cast<uint32_t>(instances.size());
			instances.push_back(std::move(instance));
			if (trackDdgiMotion) {
				ddgiPoseHashes.push_back(pose ? poseHash : 0);
			}
		}
	};
	std::vector<std::pair<float, Drawable>> stableDrawables;
	for (const auto& chunk : chunks) {
		for (const auto* list : { &chunk.opaqueDrawablesForward, &chunk.opaqueDrawablesDeferred }) {
			for (const auto& item : *list) {
				if (item.second.instances) {
					for (const auto& transform : item.second.instances->transforms()) {
						auto single = item.second;
						single.instances.reset();
						single.world = transform.World;
						single.prevWorld = transform.PreviousWorld;
						single.tint = transform.Tint;
						stableDrawables.emplace_back(0, std::move(single));
					}
				}
				else {
					stableDrawables.emplace_back(0, item.second);
				}
			}
		}
	}
	std::sort(stableDrawables.begin(), stableDrawables.end(), [](const auto& a, const auto& b) {
		if (a.second.mesh.get() != b.second.mesh.get()) {
			return std::less<const MeshInterface*> {}(a.second.mesh.get(), b.second.mesh.get());
		}
		if (a.second.material.get() != b.second.material.get()) {
			return std::less<const MaterialInterface*> {}(a.second.material.get(), b.second.material.get());
		}
		if (a.second.mAnimOffset != b.second.mAnimOffset) {
			return std::less<const SKELETON::AnimOffset*> {}(a.second.mAnimOffset, b.second.mAnimOffset);
		}
		return std::memcmp(&a.second.world, &b.second.world, sizeof(a.second.world)) < 0;
	});
	visit(stableDrawables);
	if (mRayScene->DroppedInstances != droppedInstances || mRayScene->DroppedTextures != droppedTextures) {
		std::cout << "RAY_TRACING_BUDGET dropped_instances=" << droppedInstances << " dropped_texture=" << droppedTextures << "\n";
		mRayScene->DroppedInstances = droppedInstances;
		mRayScene->DroppedTextures = droppedTextures;
	}
	for (auto i = mRayScene->Meshes.begin(); i != mRayScene->Meshes.end();) {
		if (!active.contains(i->first)) {
			i = mRayScene->Meshes.erase(i);
		}
		else {
			++i;
		}
	}
	for (auto i = mRayScene->Sources.begin(); i != mRayScene->Sources.end();) {
		const bool used = std::any_of(active.begin(), active.end(), [&](const auto& key) { return key.first == i->first; });
		if (!used) {
			i = mRayScene->Sources.erase(i);
		}
		else {
			++i;
		}
	}
	// The geometry table is an optional default provider. Custom programs can
	// bind their own buffers instead; it is not part of trace dispatch semantics.
	const bool topologyChanged = topologyHash != mRayTopologyHash || !mRayTriangles;
	const bool materialChanged = materialHash != mRayMaterialHash;
	const bool dynamicChanged = dynamicHash != mRayDynamicHash;
	if (trackDdgiMotion && dynamicChanged && !topologyChanged && !materialChanged) {
		const auto& previous = mRayScene->Instances;
		const auto& previousPoses = mRayScene->DdgiPoseHashes;
		ddgi.ResetForMotion = previous.size() != instances.size() || previousPoses.size() != instances.size();
		for (size_t i = 0; i < instances.size() && !ddgi.ResetForMotion; ++i) {
			const auto& oldWorld = previous[i].Transform;
			const auto& newWorld = instances[i].Transform;
			const bool moved = std::memcmp(&oldWorld, &newWorld, sizeof(oldWorld)) != 0;
			if (!moved && previousPoses[i] == ddgiPoseHashes[i]) {
				continue;
			}
			const auto& bounds = batches[i].Source->Mesh->getBoundingSphere();
			ddgi.ResetForMotion = previousPoses[i] != 0 || ddgiPoseHashes[i] != 0 || ddgi.DirtyBounds.size() >= 128
				|| !AppendDdgiBounds(ddgi.DirtyBounds, bounds, oldWorld) || !AppendDdgiBounds(ddgi.DirtyBounds, bounds, newWorld);
		}
	}
	mRayScene->DdgiPoseHashes = std::move(ddgiPoseHashes);
	if (topologyChanged || materialChanged || dynamicChanged) {
		mRaySceneChanged = topologyChanged || materialChanged;
		const auto tableStart = RaySceneClock::now();
		if (offsets.empty()) {
			offsets.resize(1);
		}
		TriangleData empty {};
		mRayTriangles = renderer.createStorageBuffer(triangleCount ? nullptr : &empty, std::max<uint32_t>(1, triangleCount), sizeof(TriangleData));
		for (const auto& batch : batches) {
			auto uniform = renderer.createUniformBuffer<TriangleUniform>(batch.Uniform);
			dispatchCompute(*renderer.getDriver(), mRayScene->TriangleProgram, batch.Source->TriangleCount,
				{ { "0:0", { batch.Vertices } }, { "0:1", { batch.Source->TriangleIndices } }, { "0:2", { uniform } }, { "0:3", { mRayTriangles } } },
				{ batch.Source->VertexCount, batch.Source->TriangleCount, batch.Base, 0 });
		}
		mRayInstances = renderer.createStorageBuffer(offsets.data(), offsets.size(), sizeof(offsets[0]));
		const double tableCpuMs = elapsedMilliseconds(tableStart);
		if (topologyChanged) {
			mRayTopLevels.clear();
		}
		mRayScene->Instances = std::move(instances);
		mRayTopologyHash = topologyHash;
		mRayMaterialHash = materialHash;
		mRayDynamicHash = dynamicHash;
		const auto tlasStart = RaySceneClock::now();
		size_t tlasRefits = 0;
		if (dynamicChanged) {
			for (auto& [key, top] : mRayTopLevels) {
				auto updated = mRayScene->Instances;
				for (auto& instance : updated) {
					instance.HitGroupOffset = static_cast<uint32_t>(std::stoul(key));
				}
				renderer.getDriver()->refitTopLevelAS(top, updated);
				++tlasRefits;
			}
		}
		const double tlasCpuMs = elapsedMilliseconds(tlasStart);
		const auto textureCount = albedoMaps.size();
		mRayAlbedoMaps = std::move(albedoMaps);
		mRayAlbedoMaps.resize(RayAlbedoCapacity, mRayWhite);
		auto& history = mRenderPipeline->mHistory;
		if (topologyChanged) {
			history.invalidate(HistoryReason::SceneTopology);
		}
		else if (dynamicChanged) {
			history.invalidate(HistoryReason::SceneDynamicPose);
		}
		if (materialChanged) {
			history.invalidate(HistoryReason::SceneMaterial);
		}
		std::cout << "RAY_TRACING_SCENE instances=" << mRayScene->Instances.size() << " triangles=" << triangleCount << " skinned=" << skinned
				  << " blas_builds=" << builds << " blas_refits=" << refits << " tlas_refits=" << tlasRefits << " skin_compute=" << skinDispatches
				  << " triangle_compute=" << batches.size() << " textures=" << textureCount << " dropped_instances=" << droppedInstances
				  << " dropped_texture=" << droppedTextures << " table_cpu_ms=" << tableCpuMs << " tlas_refit_cpu_ms=" << tlasCpuMs << "\n";
	}
}

void GameRenderer::runRayTracingStage(PipelineStage& stage) {
	const auto& desc = stage.mDescriptor;
	if (!stage.mRayTracingProgram) {
		for (const auto& [output, input] : desc.Bypass) {
			mRenderPipeline->mTextures.at(output) = mRenderPipeline->mTextures.at(input);
		}
		return;
	}
	auto dispatch = buildProgramDispatch(stage);
	auto& renderer = *mContext.render;
	if (desc.Draw == DrawContent::COMPUTE) {
		renderer.dispatchRayQueries(std::move(dispatch));
		if (mRenderPipeline->mDescriptor.SurfaceCache && stage.mName == SurfaceCacheRelightStageName) {
			std::cout << "GI5_SURFACE_RELIGHT frame=" << mFrameCount << " cards=" << mRenderPipeline->mDescriptor.SurfaceCache->Gpu.State[0] << "\n";
		}
	}
	else {
		renderer.traceRays(std::move(dispatch));
	}
	stage.mExecuted = true;
	if (mFrameCount == 0) {
		std::cout << (desc.Draw == DrawContent::COMPUTE ? "Pipeline ray query: " : "Pipeline ray trace: ") << stage.mName << "\n";
	}
}

RayTracingDispatch GameRenderer::buildProgramDispatch(PipelineStage& stage) {
	const auto& desc = stage.mDescriptor;
	RayTracingDispatch dispatch;
	dispatch.Program = stage.mRayTracingProgram;
	dispatch.Extent = { static_cast<uint32_t>(desc.LaunchX), static_cast<uint32_t>(desc.LaunchY), static_cast<uint32_t>(desc.LaunchZ) };
	if (!desc.LaunchTexture.empty()) {
		const auto& target = mRenderPipeline->mTextures.at(desc.LaunchTexture);
		dispatch.Extent = { static_cast<uint32_t>(target->getWidth()), static_cast<uint32_t>(target->getHeight()),
			static_cast<uint32_t>(std::max<size_t>(1, target->getDepth())) };
	}
	dispatch.RaygenRecord = static_cast<uint32_t>(desc.RaygenRecord);
	for (int b : desc.PushConstants) {
		if (b < 0 || b > 255) {
			throw std::runtime_error("RT PushConstants must contain bytes");
		}
		dispatch.PushConstants.push_back(static_cast<uint8_t>(b));
	}
	if (stage.mCompute && !stage.mCompute->AsyncImageProgramBindings.empty()) {
		for (const auto& binding : stage.mCompute->AsyncImageProgramBindings) {
			if (binding.Texture) {
				dispatch.Bindings[binding.Name].push_back(*binding.Texture);
			}
			else {
				dispatch.Bindings[binding.Name].push_back(binding.Buffer);
			}
		}
		return dispatch;
	}
	auto& renderer = *mContext.render;
	auto rayFrame = renderer.createUniformBuffer<RayFrameData>(rayFrameData());
	auto resource = [&](const std::string& source) -> RayTracingResource {
		if (source == "@Scene") {
			if (!mRayScene) {
				throw std::runtime_error("No RT scene snapshot");
			}
			const auto key = std::to_string(desc.HitGroupOffset);
			if (!mRayTopLevels.contains(key)) {
				auto instances = mRayScene->Instances;
				for (auto& instance : instances) {
					instance.HitGroupOffset = static_cast<uint32_t>(desc.HitGroupOffset);
				}
				const auto start = RaySceneClock::now();
				mRayTopLevels[key] = renderer.getDriver()->createTopLevelAS(instances, true);
				std::cout << "RAY_TRACING_TLAS instances=" << instances.size() << " build_cpu_ms=" << elapsedMilliseconds(start) << "\n";
			}
			return mRayTopLevels.at(key);
		}
		if (source == "@Triangles") {
			return mRayTriangles;
		}
		if (source == "@Instances") {
			return mRayInstances;
		}
		if (source == "@RayFrame") {
			return rayFrame;
		}
		if (source == "engine_UBO") {
			return mEngineUbo;
		}
		if (source == "engine_Frame") {
			return mFrameUbo;
		}
		if (source == "engine_Lights") {
			return mRayLightSSBO;
		}
		if (source == "@VisibleLights") {
			return mLightSSBO;
		}
		if (source == "engine_CurrentShadow") {
			return mCurrentShadowUbo;
		}
		if (source.rfind("AS:", 0) == 0) {
			return mRenderPipeline->mAccelerationStructures.at(source.substr(3));
		}
		if (mRenderPipeline->mAccelerationStructures.contains(source)) {
			return mRenderPipeline->mAccelerationStructures.at(source);
		}
		if (mRenderPipeline->mTextures.contains(source)) {
			return mRenderPipeline->mTextures.at(source);
		}
		if (mRenderPipeline->mStorageBuffers.contains(source)) {
			return mRenderPipeline->mStorageBuffers.at(source);
		}
		if (mRenderPipeline->mUniformBuffers.contains(source)) {
			return mRenderPipeline->mUniformBuffers.at(source);
		}
		throw std::runtime_error("Unknown RT pipeline binding: " + source);
	};
	// Array bindings use comma-separated resource names; each element resolves
	// to a strong reference in the submitted immutable dispatch snapshot.
	for (const auto& [name, sources] : desc.Bindings) {
		if (sources == "@AlbedoMaps") {
			for (const auto& texture : mRayAlbedoMaps) {
				dispatch.Bindings[name].push_back(texture);
			}
			continue;
		}
		size_t begin = 0;
		do {
			const auto end = sources.find(',', begin);
			dispatch.Bindings[name].push_back(resource(sources.substr(begin, end == std::string::npos ? end : end - begin)));
			if (end == std::string::npos) {
				break;
			}
			begin = end + 1;
		} while (true);
	}
	return dispatch;
}
}
