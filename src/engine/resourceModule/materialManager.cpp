#include "materialManager.h"
#include "fileWatcher.h"
#include "renderModule/render.h"
#include "serviceManager.h"
#include "shaderManager.h"
#include "textureManager.h"
#include "utilsModule/assertion.h"
#include <fstream>
#include <renderModule/backends/interface/driverInterface.h>
#include <renderModule/backends/interface/materialInterface.h>
#include <resourceModule/fileSystem/fileSystem.h>

namespace IKIGAI::RESOURCES {
namespace {
	using Json = nlohmann::json;

	// Compare typed values, including implicit defaults. Emit one operation per changed field.
	// Generic json::diff may remove and reinsert siblings when a new key sorts before them.
	void appendOverrides(Json& operations, const Json& raw, const Json& parent, const Json& draft, const Json::json_pointer& path) {
		if (parent == draft) {
			return;
		}
		if (parent.is_object() && draft.is_object() && raw.is_object()) {
			for (const auto& [key, value] : parent.items()) {
				if (!draft.contains(key) && raw.contains(key)) {
					operations.push_back({ { "op", "remove" }, { "path", (path / key).to_string() } });
				}
			}
			for (const auto& [key, value] : draft.items()) {
				if (parent.contains(key) && parent.at(key) == value) {
					continue;
				}
				if (!parent.contains(key) || !raw.contains(key)) {
					operations.push_back({ { "op", "add" }, { "path", (path / key).to_string() }, { "value", value } });
				}
				else {
					appendOverrides(operations, raw.at(key), parent.at(key), value, path / key);
				}
			}
			return;
		}
		if (parent.is_array() && draft.is_array() && raw.is_array() && raw.size() == parent.size() && parent.size() == draft.size()) {
			// Layer slots have explicit index semantics. A change in another slot must not invalidate the instance.
			for (size_t index = 0; index < draft.size(); ++index) {
				appendOverrides(operations, raw.at(index), parent.at(index), draft.at(index), path / index);
			}
			return;
		}
		operations.push_back({ { "op", "replace" }, { "path", path.to_string() }, { "value", draft } });
	}
}

ResourcePtr<RENDER::MaterialInterface> MaterialLoader::CreateInstance(RENDER::MaterialInterface& source) {
	auto descriptor = source.getDescriptor();
	descriptor.NeedFileWatch = false;
	return ServiceManager::Get<RENDER::Renderer>().createMaterial(descriptor);
}

nlohmann::json MaterialLoader::Serialize(const RENDER::MaterialResource& descriptor) {
	descriptor.PbrLayers.validate(descriptor.path);
	descriptor.Emissive.validate(descriptor.path);
	descriptor.Deformation.validate();
	auto draft = serde::serialize<Json>(descriptor);
	draft.erase(UTILS::PARENT_KEY);
	if (descriptor.parentPath.empty()) {
		return draft;
	}
	const auto path = FileSystem::normalizePath(descriptor.parentPath);
	if (!path.ends_with(".mat")) {
		throw std::invalid_argument("Material parent must be a .mat file: " + path);
	}
	std::vector<std::string> ancestors;
	auto resolved = UTILS::JsonDetail::ReadResolvedJson(path, &ancestors);
	if (resolved.isErr()) {
		throw std::runtime_error(resolved.unwrapErr().text);
	}
	const auto target = FileSystem::normalizePath(descriptor.path);
	if (target == path || std::ranges::find(ancestors, target) != ancestors.end()) {
		throw std::invalid_argument("Cycle in material inheritance: " + target);
	}
	const auto raw = resolved.unwrap();
	auto input = raw;
	const auto parent = serde::deserialize<RENDER::MaterialResource>(input);
	if (parent.ShaderPath != descriptor.ShaderPath || parent.PbrLayers.Layers.size() != descriptor.PbrLayers.Layers.size()) {
		throw std::invalid_argument("Material instances must keep the parent shader and layer layout");
	}
	auto baseline = serde::serialize<Json>(parent);
	baseline.erase(UTILS::PARENT_KEY);
	auto operations = Json::array();
	appendOverrides(operations, raw, baseline, draft, Json::json_pointer {});
	return Json { { UTILS::PARENT_KEY, path }, { UTILS::PATCH_KEY, std::move(operations) } };
}

nlohmann::json MaterialLoader::ResetOperations(const RENDER::MaterialResource& descriptor, const RENDER::MaterialResource& parent) {
	const auto current = serde::serialize<Json>(descriptor);
	auto inherited = serde::serialize<Json>(parent);
	inherited[UTILS::PARENT_KEY] = descriptor.parentPath;
	auto operations = Json::array();
	appendOverrides(operations, current, current, inherited, Json::json_pointer {});
	return operations;
}

COROUTINE::Task<ResourcePtr<RENDER::MaterialInterface>> MaterialLoader::createResourceTask(
	std::string path, ELoadingType, std::shared_ptr<ResourceLoadControl> control) {
	control->check();
	if (auto ready = getResource(path)) {
		co_return ready;
	}
	auto candidate = BeginConfigLoad(path);
	if (!candidate.descriptor) {
		auto file = ServiceManager::Get<FileSystem>().getFile(path, FileMode::READ);
		if (!file || !file->isValid()) {
			throw std::runtime_error("Missing material: " + path);
		}
		auto bytes = co_await file->readAllTask(control);
		ParseConfigCandidate(candidate, std::string(bytes.begin(), bytes.end()), path);
	}
	const auto& descriptor = *candidate.descriptor;
	descriptor.PbrLayers.validate(path);
	std::vector<std::shared_ptr<void>> dependencies;
	dependencies.push_back(co_await ServiceManager::Get<ShaderLoader>().loadResourceTask(descriptor.ShaderPath));
	for (const auto& [name, value] : descriptor.Uniforms) {
		control->check();
		if (const auto texture = std::get_if<std::string>(&value); texture && !texture->empty()) {
			dependencies.push_back(co_await ServiceManager::Get<TextureLoader>().loadResourceTask(
				*texture, texture->ends_with(".texture") ? ELoadingType::RESOURCE : ELoadingType::FILE));
		}
	}
	for (const auto& layer : descriptor.PbrLayers.Layers) {
		for (const auto* texture : { &layer.AlbedoMap, &layer.NormalMap, &layer.OrmMap, &layer.HeightMap, &layer.MaskMap }) {
			control->check();
			if (texture->empty()) {
				continue;
			}
			if (!ServiceManager::Get<FileSystem>().isFileExist(*texture)) {
				throw std::runtime_error("Missing PbrLayers texture in " + path + ": " + *texture);
			}
			dependencies.push_back(co_await ServiceManager::Get<TextureLoader>().loadResourceTask(
				*texture, texture->ends_with(".texture") ? ELoadingType::RESOURCE : ELoadingType::FILE));
		}
	}
	control->check();
	co_await COROUTINE::NextFrame();
	control->check();
	auto material = ServiceManager::Get<RENDER::Renderer>().createMaterial(descriptor, nullptr, createCacheDeleter(path));
	if (!material) {
		throw std::runtime_error("Cannot create material: " + path);
	}
	if (!PublishConfig(path, candidate)) {
		throw ResourceLoadCancelled();
	}
	auto published = registerResource(path, std::move(material), control.get());
	addFileWatchSubscribe(path, { path }, published);
	co_return published;
}

ResourcePtr<RENDER::MaterialInterface> MaterialLoader::Create(
	const std::string& path, UTILS::IAllocator* allocator, RENDER::MaterialDeleter deleter) {
	auto& render = ServiceManager::Get<RENDER::Renderer>();
	return render.createMaterial(LoadConfig(path), allocator, deleter);
}

ResourcePtr<RENDER::MaterialInterface> MaterialLoader::createFromResource(const std::string& path) {
	if (auto resource = getResource(path)) {
		return resource;
	}

	const auto key = NormalizePath(path);
	const auto candidate = ReadConfigCandidate(key);
	auto& renderer = ServiceManager::Get<RENDER::Renderer>();
	if (auto resource = renderer.createMaterial(*candidate.descriptor, nullptr, createCacheDeleter(key)); resource && PublishConfig(key, candidate)) {
		addFileWatchSubscribe(key, { key }, resource);
		return registerResource(key, resource);
	}
	return nullptr;
}

ResourcePtr<RENDER::MaterialInterface> MaterialLoader::createResource(const std::string& path) {
	return createFromResource(path);
}

ResourcePtr<RENDER::MaterialInterface> MaterialLoader::createResource(const std::string& path, ELoadingType type) {
	return createResource(path, type, std::any());
}

ResourcePtr<RENDER::MaterialInterface> MaterialLoader::createResource(const std::string& path, ELoadingType type, std::any data) {
	if (type == ELoadingType::RESOURCE) {
		return createFromResource(path);
	}
	// MEMORY and FILE not supported for Material directly in this context without JSON
	return createFromResource(path);
}

bool MaterialLoader::reloadResource(std::weak_ptr<RENDER::MaterialInterface> weakRes, const std::string& path) {
	if (auto mat = weakRes.lock()) {
		const auto candidate = ReadConfigCandidate(path, true);
		auto replacement = ServiceManager::Get<RENDER::Renderer>().createMaterial(*candidate.descriptor);
		if (!replacement || !commitResourceReload(path, mat, path, candidate, [&]() noexcept { return mat->adoptReloadedMaterial(*replacement); })) {
			return false;
		}
		addFileWatchSubscribe(path, { path }, mat);
		return true;
	}
	return false;
}

}
