#include "lightingBakeScene.h"

#ifdef USE_EDITOR
#include "../../../3rd/stb/stb_image_write.h"
#include "coreModule/ecs/components/ambientLight.h"
#include "coreModule/ecs/components/ambientSphereLight.h"
#include "coreModule/ecs/components/batchComponent.h"
#include "coreModule/ecs/components/characterMotorComponent.h"
#include "coreModule/ecs/components/destructibleMeshComponent.h"
#include "coreModule/ecs/components/environmentComponent.h"
#include "coreModule/ecs/components/facialAnimationComponent.h"
#include "coreModule/ecs/components/foliageComponent.h"
#include "coreModule/ecs/components/ikigaiScriptComponent.h"
#include "coreModule/ecs/components/materialRenderer.h"
#include "coreModule/ecs/components/modelRenderer.h"
#include "coreModule/ecs/components/physics2dComponent.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/physicsComponent.h"
#include "coreModule/ecs/components/pointLight.h"
#include "coreModule/ecs/components/propertyAnimationComponent.h"
#include "coreModule/ecs/components/rectLight.h"
#include "coreModule/ecs/components/reflectionProbeComponent.h"
#include "coreModule/ecs/components/scriptComponent.h"
#include "coreModule/ecs/components/skeletalAnimationComponent.h"
#include "coreModule/ecs/components/skeletalComponent.h"
#include "coreModule/ecs/components/spotLight.h"
#include "coreModule/ecs/components/surfaceComponent.h"
#include "coreModule/ecs/components/vehicleComponent.h"
#include "coreModule/ecs/components/virtualMeshRenderer.h"
#include "coreModule/ecs/systems/environmentSystem.h"
#include "renderModule/backends/interface/meshInterface.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/fileSystem/storage.h"
#include "resourceModule/jsonLoader.h"
#include "resourceModule/modelManager.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/scene.h"
#include "sceneModule/sceneStreaming.h"
#include "utilsModule/stringUtils.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <span>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace IKIGAI::EDITOR {
namespace {
	using namespace RESOURCES;
	using MATH::Vector3f;
	using RENDER::MaterialInterface;
	using RENDER::ModelInterface;
	using RENDER::TextureInterface;

	bool finite(const Vector3f& v) {
		return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
	}

	void captureEnvironment(SCENE_SYSTEM::Scene& scene, LightingBakeScene& result) {
		auto* environment = ECS::EnvironmentSystem::active(scene);
		if (!environment) {
			return;
		}
		const auto& settings = environment->effectiveSettings();
		auto json = UTILS::ToJsonStr(settings);
		if (json.isErr()) {
			throw std::runtime_error(json.unwrapErr().text);
		}
		result.Environment = json.unwrap();
		// Approximate the sky with the analytic ambient in environmentCloudLighting.glsl.
		ENVIRONMENT::Runtime runtime;
		runtime.update(settings, 0);
		const auto daylight = runtime.gpu().CloudShape.w;
		result.World = Vector3f { .001f, .002f, .006f } * (1.f - daylight) + Vector3f { .36f, .48f, .68f } * daylight;
	}

	template <class T> void captureLight(ECS::Object& owner, const char* type, LightingBakeScene& result) {
		const auto component = owner.getComponent<T>();
		if (!component) {
			return;
		}
		const auto& transform = *owner.tryGetTransform();
		const auto& data = component->getData();
		LightingBakeLight light;
		light.Id = owner.getIDInt();
		light.Name = owner.getName();
		light.Type = type;
		light.Position = transform.getWorldPosition();
		light.Direction = transform.getWorldForward();
		light.Color = data.color;
		light.Intensity = data.intensity;
		if (data.type == RENDER::Light::Type::SPOT) {
			light.Angle = MATH::TO_RADIANS(data.outerCutoff * 2.f);
		}
		if (data.type == RENDER::Light::Type::RECTANGLE) {
			light.Width = data.rectangleWidth;
			light.Height = data.rectangleHeight;
			light.Right = transform.getWorldRight();
		}
		if (!finite(light.Position) || !finite(light.Direction) || !finite(light.Color) || !std::isfinite(light.Intensity)
			|| !std::isfinite(light.Angle) || !std::isfinite(light.Width) || !std::isfinite(light.Height)) {
			throw std::runtime_error("Non-finite light parameters on " + light.Name);
		}
		if (light.Type == "Ambient") {
			result.Ambient += light.Color * light.Intensity;
		}
		result.Lights.push_back(std::move(light));
	}

	void captureLighting(ECS::Object& owner, LightingBakeScene& result) {
		if (!owner.getIsActive() || !owner.tryGetTransform()) {
			return;
		}
		captureLight<ECS::DirectionalLight>(owner, "Sun", result);
		captureLight<ECS::PointLight>(owner, "Point", result);
		captureLight<ECS::SpotLight>(owner, "Spot", result);
		captureLight<ECS::RectLight>(owner, "Rect", result);
		captureLight<ECS::AmbientLight>(owner, "Ambient", result);
		captureLight<ECS::AmbientSphereLight>(owner, "Ambient", result);
		if (auto probe = owner.getComponent<ECS::ReflectionProbeComponent>(); probe && owner.getIsVisible()) {
			const auto& settings = probe->getDescriptor();
			result.Reflections.push_back({ owner.getIDInt(), owner.getName(), owner.tryGetTransform()->getWorldPosition(), settings.HalfExtent,
				settings.Sphere, settings.BlendDistance, settings.Intensity, settings.Priority, settings.Atlas });
		}
	}

	std::string exclusion(ECS::Object& owner) {
		if (!owner.getIsActive()) {
			return "Inactive object";
		}
		if (!owner.getIsVisible()) {
			return "Hidden object";
		}
		if (owner.getName() == "Skybox") {
			return "Skybox";
		}
		if (owner.getComponent<ECS::SkeletalComponent>() || owner.getComponent<ECS::SkeletalAnimationComponent>()
			|| owner.getComponent<ECS::FacialAnimationComponent>()) {
			return "Skeletal or facial animation";
		}
		for (auto* current = &owner; current; current = current->getParent().get()) {
			if (current->getComponent<ECS::PropertyAnimationComponent>()) {
				return "Animated transform in hierarchy";
			}
#if USE_PHYSICS_3D
			if (const auto body = current->getComponent<ECS::PhysicsComponent>(); body && body->body && body->body->hasFiniteMass()) {
				return "Dynamic rigid body in hierarchy";
			}
			if (const auto body = current->getComponent<ECS::Physics3DComponent>(); body && body->getBodyMode() != 0) {
				return "Dynamic rigid body in hierarchy";
			}
			if (current->getComponent<ECS::SoftBody3DComponent>() || current->getComponent<ECS::Cloth3DComponent>()
				|| current->getComponent<ECS::CharacterMotorComponent>() || current->getComponent<ECS::VehicleComponent>()
				|| current->getComponent<ECS::DestructibleMeshComponent>()) {
				return "Dynamic or deformable geometry";
			}
#endif
#if USE_PHYSICS_2D
			if (current->getComponent<ECS::SoftBody2DComponent>()) {
				return "Deformable 2D body";
			}
			if (const auto body = current->getComponent<ECS::Physics2DComponent>(); body && body->getBodyMode() != 0) {
				return "Dynamic 2D body in hierarchy";
			}
#endif
#if USE_LUA
			if (current->getComponent<ECS::ScriptComponent>()) {
				return "Scripted object in hierarchy";
			}
#endif
#if USE_IKIGAI_SCRIPT
			if (current->getComponent<ECS::IkigaiScriptComponent>()) {
				return "Scripted object in hierarchy";
			}
#endif
		}
		return {};
	}

	void captureTransform(ECS::Object& owner, LightingBakeObject& object) {
		auto* transform = owner.tryGetTransform();
		if (!transform) {
			object.Excluded = "Missing transform";
			return;
		}
		auto world = transform->getWorldMatrix();
		const auto rotation = transform->getWorldRotation();
		object.Position = transform->getWorldPosition();
		object.Rotation = { rotation.x, rotation.y, rotation.z, rotation.w };
		object.Min = object.Max = object.Position;
		if (!finite(object.Position) || !std::isfinite(rotation.x) || !std::isfinite(rotation.y) || !std::isfinite(rotation.z)
			|| !std::isfinite(rotation.w)) {
			throw std::runtime_error("Non-finite world transform on " + object.Name);
		}
		// getWorldScale() returns unsigned column lengths. Recover the signs and
		// reject shear that could not be reproduced by the exported TRS.
		auto basis = MATH::QuaternionF::ToMatrix4(rotation);
		for (unsigned column = 0; column < 3; ++column) {
			float scale = 0.f;
			for (unsigned row = 0; row < 3; ++row) {
				scale += world(row, column) * basis(row, column);
			}
			if (!std::isfinite(scale) || std::abs(scale) < 1e-7f) {
				object.Excluded = "Invalid or singular world transform";
				return;
			}
			object.Scale[column] = scale;
			for (unsigned row = 0; row < 3; ++row) {
				if (std::abs(world(row, column) - basis(row, column) * scale) > 1e-4f * std::abs(scale)) {
					object.Excluded = "Sheared world transform";
					return;
				}
			}
		}
	}

	std::vector<uint8_t> readBytes(const std::string& path) {
		auto file = ServiceManager::Get<FileSystem>().getFile(path);
		if (!file || !file->isValid()) {
			throw std::runtime_error("Missing asset " + path);
		}
		return file->read();
	}

	ImportedModel importForBake(const std::string& path) {
		std::string source = path;
		auto flags = ModelLoader::getDefaultFlag();
		if (path.ends_with(".model")) {
			auto descriptor = UTILS::FromJson<RENDER::ModelResource>(path);
			if (descriptor.isErr()) {
				throw std::runtime_error(descriptor.unwrapErr().text);
			}
			const auto config = descriptor.unwrap();
			source = config.pathModel;
			flags = ModelParserFlags::NONE;
			for (const auto flag : config.flags) {
				flags |= flag;
			}
		}
		ImportedModel data;
		if (!AssimpParser::ImportModel(source, readBytes(source), flags, data)) {
			throw std::runtime_error("Cannot read geometry from " + source);
		}
		return data;
	}

	struct TextureInput {
		std::string file {};
		Vector3f multiplier { 1.f, 1.f, 1.f };
	};

	TextureInput captureTexture(const TextureInterface& texture, const std::filesystem::path& directory) {
		auto path = texture.getPath();
		if (path == "/__pbr_neutral_white__") {
			return {};
		}
		if (path.empty() || texture.getType() != RENDER::TextureType::TEXTURE_2D) {
			throw std::runtime_error("Albedo texture has no exportable 2D source");
		}
		std::vector<uint8_t> pixels;
		if (path.ends_with(".texture")) {
			auto descriptor = UTILS::FromJson<RENDER::TextureResource>(path);
			if (descriptor.isErr()) {
				throw std::runtime_error(descriptor.unwrapErr().text);
			}
			auto resource = descriptor.unwrap();
			if (resource.pathTexture.size() == 1) {
				path = resource.pathTexture.front();
			}
			else if (resource.width > 0 && resource.height > 0 && resource.width <= 8192 && resource.height <= 8192
				&& (resource.channels == 3 || resource.channels == 4)
				&& resource.colorData.size() == static_cast<size_t>(resource.width) * resource.height * resource.channels) {
				if (resource.width == 1 && resource.height == 1) {
					const auto channel = [&](size_t i) { return std::pow(resource.colorData[i] / 255.f, 2.2f); };
					return { {}, { channel(0), channel(1), channel(2) } };
				}
				const auto append = [](void* context, void* data, int length) {
					auto& out = *static_cast<std::vector<uint8_t>*>(context);
					const auto* bytes = static_cast<const uint8_t*>(data);
					out.insert(out.end(), bytes, bytes + length);
				};
				if (!stbi_write_png_to_func(append, &pixels, resource.width, resource.height, resource.channels, resource.colorData.data(),
						resource.width * resource.channels)) {
					throw std::runtime_error("Cannot encode albedo texture " + path);
				}
				path += ".png";
			}
			else {
				throw std::runtime_error("Unsupported albedo texture " + path);
			}
		}
		const auto extension = UTILS::ToLower(std::filesystem::path(path).extension().string());
		if (extension != ".png" && extension != ".jpg" && extension != ".jpeg" && extension != ".tga" && extension != ".hdr" && extension != ".exr") {
			throw std::runtime_error("Unsupported albedo image " + path);
		}
		if (pixels.empty()) {
			pixels = readBytes(path);
		}
		if (pixels.empty()) {
			throw std::runtime_error("Empty albedo image " + path);
		}
		TextureInput result;
		result.file = "albedo_" + STORAGE::Sha256(pixels) + extension;
		if (!directory.empty()) {
			STORAGE::WriteAtomic(directory / result.file, pixels);
		}
		return result;
	}

	template <class T> const T* uniform(const MaterialInterface& material, const char* name) {
		const auto* value = material.findUniform(name);
		return value ? std::get_if<T>(value) : nullptr;
	}

	struct Capture {
		const std::filesystem::path& directory;
		std::unordered_map<const TextureInterface*, TextureInput> textures {};
		std::unordered_map<const ModelInterface*, ImportedModel> imports {};

		void material(const MaterialInterface& surface, LightingBakeMesh& mesh) {
			mesh.Material = surface.getPath();
			if (surface.isBlendable() || surface.pbrLayers().AlphaMode != RENDER::PbrAlphaMode::Opaque) {
				throw std::runtime_error("Transparent or masked material " + mesh.Material);
			}
			if (!surface.pbrLayers().Layers.empty()) {
				throw std::runtime_error("Layered material " + mesh.Material);
			}
			if (surface.deformation().Mode != RENDER::DeformationMode::None || surface.getGPUInstances() != 1) {
				throw std::runtime_error("Deforming or instanced material " + mesh.Material);
			}
			if (const auto* color = uniform<MATH::Vector4f>(surface, "data_UBOu_Albedo")) {
				mesh.Albedo = { color->x, color->y, color->z };
			}
			else if (const auto* color = uniform<MATH::Vector4f>(surface, "data_UBOu_Diffuse")) {
				mesh.Albedo = { color->x, color->y, color->z };
			}
			mesh.Emission = surface.emissive().radiance();
			if (const auto* emissive = uniform<MATH::Vector4f>(surface, "data_UBOu_EmissiveColor")) {
				mesh.Emission = { emissive->x, emissive->y, emissive->z };
			}
			if (const auto* tiling = uniform<MATH::Vector2f>(surface, "data_UBOu_TextureTiling")) {
				mesh.Tiling = *tiling;
			}
			if (const auto* offset = uniform<MATH::Vector2f>(surface, "data_UBOu_TextureOffset")) {
				mesh.Offset = *offset;
			}
			const auto* albedo = uniform<std::shared_ptr<TextureInterface>>(surface, "u_AlbedoMap");
			if (!albedo) {
				albedo = uniform<std::shared_ptr<TextureInterface>>(surface, "u_DiffuseMap");
			}
			if (albedo && *albedo) {
				const auto* texture = albedo->get();
				auto it = textures.find(texture);
				if (it == textures.end()) {
					it = textures.emplace(texture, captureTexture(*texture, directory)).first;
				}
				mesh.Albedo = mesh.Albedo * it->second.multiplier;
				mesh.Texture = it->second.file;
			}
			if (!finite(mesh.Albedo) || !finite(mesh.Emission) || !std::isfinite(mesh.Tiling.x) || !std::isfinite(mesh.Tiling.y)
				|| !std::isfinite(mesh.Offset.x) || !std::isfinite(mesh.Offset.y)) {
				throw std::runtime_error("Non-finite material settings " + mesh.Material);
			}
		}

		void geometry(ModelInterface& model, size_t index, const MATH::Matrix4f& world, LightingBakeObject& object, LightingBakeMesh& mesh) {
			const auto& runtime = *model.getMeshes().at(index);
			std::span<const Vertex> vertices = runtime.rayTracingVertices();
			std::span<const unsigned> indices = runtime.rayTracingIndices();
			// Vulkan may discard CPU geometry. Use the same importer and check against the
			// live mesh before trusting the asset, without uploading anything to the GPU.
			if (vertices.empty() || indices.empty()) {
				auto found = imports.find(&model);
				if (found == imports.end()) {
					found = imports.emplace(&model, importForBake(object.Model)).first;
				}
				const auto& imported = found->second;
				if (imported.Meshes.size() != model.getMeshes().size() || imported.Meshes[index].MaterialIndex != runtime.getMaterialIndex()) {
					throw std::runtime_error("Geometry differs from the loaded model " + object.Model);
				}
				vertices = imported.Meshes[index].Vertices;
				indices = imported.Meshes[index].Indices;
			}
			if (vertices.size() < 3 || indices.empty() || indices.size() % 3 || vertices.size() != runtime.getVertexCount()
				|| indices.size() != runtime.getIndexCount() || vertices.size() > UINT32_MAX || indices.size() > UINT32_MAX
				|| std::ranges::any_of(indices, [&](unsigned i) { return i >= vertices.size(); })) {
				throw std::runtime_error("Invalid triangle data for " + object.Model);
			}
			mesh.Vertices = static_cast<unsigned>(vertices.size());
			mesh.Indices = static_cast<unsigned>(indices.size());
			mesh.File = std::to_string(object.Id) + "_" + std::to_string(index) + ".bin";
			mesh.HasUv2 = true;
			// Serialize the explicit wire format rather than the renderer's padded vertex ABI.
			using Record = std::array<float, 10>;
			static_assert(std::endian::native == std::endian::little && sizeof(Record) == 40 && sizeof(unsigned) == 4);
			std::vector<uint8_t> bytes(vertices.size() * sizeof(Record) + indices.size_bytes());
			auto* output = bytes.data();
			bool first = index == 0;
			for (const auto& vertex : vertices) {
				const bool hasUv2 = vertex.m_Weights.w < 0.f;
				mesh.HasUv2 &= hasUv2;
				const Record record { vertex.position.x, vertex.position.y, vertex.position.z, vertex.normal.x, vertex.normal.y, vertex.normal.z,
					vertex.texCoord.x, vertex.texCoord.y, hasUv2 ? vertex.m_Weights.x : 0.f, hasUv2 ? vertex.m_Weights.y : 0.f };
				if (!std::ranges::all_of(record, [](float value) { return std::isfinite(value); })) {
					throw std::runtime_error("Non-finite vertex in " + object.Model);
				}
				std::memcpy(output, record.data(), sizeof(record));
				output += sizeof(record);
				const auto position = world * vertex.position;
				if (!finite(position)) {
					throw std::runtime_error("Non-finite world vertex in " + object.Model);
				}
				if (first) {
					object.Min = object.Max = position;
					first = false;
				}
				for (unsigned axis = 0; axis < 3; ++axis) {
					object.Min[axis] = std::min(object.Min[axis], position[axis]);
					object.Max[axis] = std::max(object.Max[axis], position[axis]);
				}
			}
			std::memcpy(output, indices.data(), indices.size_bytes());
			mesh.Fingerprint = STORAGE::Sha256(bytes);
			if (!directory.empty()) {
				STORAGE::WriteAtomic(directory / mesh.File, bytes);
			}
		}

		void model(ECS::Object& owner, ModelInterface& model, LightingBakeObject& object) {
			const auto renderer = owner.getComponent<ECS::MaterialRenderer>();
			const auto& meshes = model.getMeshes();
			if (!renderer || meshes.empty()) {
				throw std::runtime_error(renderer ? "Empty model" : "Missing MaterialRenderer");
			}
			if (model.getBoneCounter() || !model.morphAnimations().empty()) {
				throw std::runtime_error("Skinned or animated model");
			}
			const auto& slots = renderer->getMaterials();
			const auto& world = owner.tryGetTransform()->getWorldMatrix();
			for (size_t index = 0; index < meshes.size(); ++index) {
				const auto& source = meshes[index];
				if (!source || !source->morphTargets().empty()) {
					throw std::runtime_error("Missing mesh or morph targets");
				}
				const auto slot = source->getMaterialIndex();
				if (slot >= slots.size() || !slots[slot]) {
					throw std::runtime_error("Missing material in slot " + std::to_string(slot));
				}
				auto& mesh = object.Meshes.emplace_back();
				mesh.Slot = static_cast<int>(slot);
				material(*slots[slot], mesh);
				geometry(model, index, world, object, mesh);
			}
		}
	};

	std::string unsupportedGeometry(ECS::Object& owner) {
		if (owner.getComponent<ECS::ModelLODRenderer>()) {
			return "LOD model";
		}
		if (owner.getComponent<ECS::VirtualMeshRenderer>()) {
			return "Virtual mesh";
		}
		if (owner.getComponent<ECS::SurfaceComponent>() || owner.getComponent<ECS::ChunkModelRenderer>()) {
			return "Procedural terrain";
		}
		if (owner.getComponent<ECS::FoliageComponent>()) {
			return "Generated foliage";
		}
		return {};
	}

	std::string lightmapExclusion(const SCENE_SYSTEM::Scene& scene, ECS::Object& owner) {
		if (scene.prefabFor(owner.getIDInt())) {
			return "Prefab instance";
		}
		if (scene.streaming() && scene.streaming()->owns(owner)) {
			return "Streamed object";
		}
		for (auto* current = &owner; current; current = current->getParent().get()) {
			if (current->getComponent<ECS::BatchComponent>()) {
				return "Batched geometry";
			}
		}
		return {};
	}
}

LightingBakeScene CaptureLightingBakeScene(SCENE_SYSTEM::Scene& scene, const std::filesystem::path& directory) {
	LightingBakeScene result;
	captureEnvironment(scene, result);
	Capture capture { directory };
	std::unordered_set<int> ids;
	for (const auto& item : scene.getObjects()) {
		if (!item || !item->isAlive()) {
			continue;
		}
		auto& owner = *item;
		if (!ids.insert(owner.getIDInt()).second) {
			throw std::runtime_error("Duplicate scene object id " + std::to_string(owner.getIDInt()));
		}
		captureLighting(owner, result);
		const auto renderer = owner.getComponent<ECS::ModelRenderer>();
		const auto unsupported = unsupportedGeometry(owner);
		if (!renderer && unsupported.empty()) {
			continue;
		}
		auto& object = result.Objects.emplace_back();
		object.Id = owner.getIDInt();
		object.Name = owner.getName();
		object.Excluded = exclusion(owner);
		captureTransform(owner, object);
		if (!renderer) {
			object.Excluded = unsupported;
			if (auto virtualMesh = owner.getComponent<ECS::VirtualMeshRenderer>()) {
				object.Model = virtualMesh->getPath();
			}
			continue;
		}
		const auto model = renderer->getModel();
		if (!model) {
			object.Excluded = "Missing model";
			continue;
		}
		object.Model = model->getPath();
		if (!object.Excluded.empty()) {
			continue;
		}
		object.LightmapExcluded = lightmapExclusion(scene, owner);
		try {
			capture.model(owner, *model, object);
		} catch (const std::system_error&) {
			throw;
		} catch (const std::runtime_error& error) {
			object.Excluded = error.what();
			object.Meshes.clear();
		}
	}
	return result;
}
}
#endif
