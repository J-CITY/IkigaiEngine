#include "assetDependencyGraph.h"
#include "contentPacks.h"
#ifndef IKIGAI_ASSET_VALIDATOR_STANDALONE
#include "fileSystem/fileSystem.h"
#endif
#include "fileSystem/storage.h"
#include "fileSystem/virtualPath.h"
#include "resourcePackDescriptor.h"
#include "scriptModule/scriptVfsPath.h"
#include "shaderInclude.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <nlohmann/json.hpp>
#include <serdepp/adaptor/nlohmann_json.hpp>

namespace IKIGAI::RESOURCES {
namespace {
	using Json = nlohmann::json;
	using Path = std::filesystem::path;
	using Paths = std::set<std::string>;
	using Files = std::map<std::string, Path>;
	struct ContentPackDescriptor {
		std::string id {};
		std::vector<std::string> platforms {};
		std::vector<std::string> dependencies {};
		template <class Context> static void serde(Context& context, ContentPackDescriptor& value) {
			serde::serde_struct(context, value)
				.field(&ContentPackDescriptor::id, "id")
				.field(&ContentPackDescriptor::platforms, "platforms")
				.field(&ContentPackDescriptor::dependencies, "requires");
		}
	};

	std::ifstream Open(const Path& path) {
		std::ifstream file(path, std::ios::binary);
		if (!file) {
			throw std::runtime_error("Cannot open " + STORAGE::Utf8(path));
		}
		file.exceptions(std::ios::badbit);
		return file;
	}
	bool Platform(const std::string& name) {
		return std::ranges::find(AssetDependencyGraph::Platforms, name) != AssetDependencyGraph::Platforms.end();
	}
	Paths SelectPacks(const std::vector<Path>& roots, const std::string& platform) {
		if (!platform.empty() && !Platform(platform)) {
			throw std::invalid_argument("Unknown platform: " + platform);
		}
		std::map<std::string, ContentPackDescriptor> packs;
		for (const auto& dir : roots) {
			auto document = Json::parse(Open(dir / "pack.json"));
			auto pack = serde::deserialize<ContentPackDescriptor>(document);
			if (pack.id != STORAGE::Utf8(dir.filename()) || !document.at("platforms").is_array() || !document.at("requires").is_array()) {
				throw std::runtime_error("Invalid pack: " + STORAGE::Utf8(dir));
			}
			for (const auto& name : pack.platforms) {
				if (name != "*" && !Platform(name)) {
					throw std::runtime_error(pack.id + ": unknown platform " + name);
				}
			}
			packs.emplace(pack.id, std::move(pack));
		}
		Paths selected;
		Paths visiting;
		const auto visit = [&](const auto& self, const std::string& name) -> void {
			if (selected.contains(name)) {
				return;
			}
			if (!visiting.insert(name).second) {
				throw std::runtime_error("Cycle in pack requirements at " + name);
			}
			for (const auto& dependency : packs.at(name).dependencies) {
				if (!packs.contains(dependency)) {
					throw std::runtime_error(name + " requires absent pack " + dependency);
				}
				self(self, dependency);
			}
			visiting.erase(name);
			selected.insert(name);
		};
		for (const auto& [id, pack] : packs) {
			if (platform.empty() || std::ranges::find(pack.platforms, "*") != pack.platforms.end()
				|| std::ranges::find(pack.platforms, platform) != pack.platforms.end()) {
				visit(visit, id);
			}
		}
		return selected;
	}

	void Add(Paths& targets, const std::string& path) {
		if (!path.empty()) {
			targets.insert(NormalizeVirtualPath(path));
		}
	}

	// Only project resource-bearing fields. Names, tags, script literals and arbitrary
	// strings with file extensions are not file references.
	void References(Json& node, Paths& targets, std::string_view extension, std::string_view parent = {}) {
		if (node.is_array()) {
			for (auto& item : node) {
				References(item, targets, extension, parent);
			}
			return;
		}
		if (!node.is_object()) {
			return;
		}
		static const Paths fields { "Prefab", "RenderPipeline", "ShaderPath", "PbrLayerVariant", "PathModel", "PathSoundSource", "Material",
			"AudioPath", "TexturePath", "TextureAtlasPath", "SkeletalPath", "SkeletalPlayablePath", "EffectPath", "NormalMap", "EmissionMap",
			"AlbedoMap", "OrmMap", "HeightMap", "MaskMap", "ScriptPath", "FontPath", "PhysicsMaterialPath", "ProxyModel", "OverrideMaterial",
			"SdfAtlas" };
		static const Paths assetFields { "Model", "Mesh", "ShadowModel", "InteriorMaterial", "Definition", "AtlasPath", "SkelPath", "Manifest",
			"Graph", "GraphPath", "ImpostorAtlas", "Font", "Animations", "Diagnostic", "Catalog", "AlphaTexture", "Texture", "Actions", "Clip",
			"Supports", "Skeleton", "SkeletonPath", "PathAnimation", "Program", "SettingsAsset", "Resource", "pipeline" };
		const bool hasFilePath = node.contains("ModelRendererType") || node.contains("LODModelRendererType") || parent == "ModelRendererType"
			|| parent == "Textures" || parent == "Clips" || extension == ".stategraph";
		const bool lua = node.contains("ScriptComponentType") || parent == "ScriptComponentType";
		const bool script = lua || node.contains("IkigaiScriptComponentType") || parent == "IkigaiScriptComponentType";
		for (auto& [key, value] : node.items()) {
			if (script && key == "Parameters") {
				continue;
			}
			if (script && key == "Path") {
				const auto path = serde::deserialize<std::string>(value);
				if (!path.empty()) {
					Add(targets, lua ? SCRIPTING::LuaScriptVfsPath(path) : SCRIPTING::IkigaiScriptVfsPath(path));
				}
				continue;
			}
			if (value.is_string() && (assetFields.contains(key) || (parent == "Nodes" && extension == ".blendspace1d"))
				&& value.get_ref<const std::string&>().starts_with("/")) {
				Add(targets, serde::deserialize<std::string>(value));
			}
			else if (fields.contains(key) || (key == "hapticPattern" && extension == ".input") || (key == "Path" && hasFilePath)
				|| (key == "path" && parent == "controller") || (key == "Texture" && node.contains("Sprite2DComponentType"))) {
				if (value.is_string()) {
					Add(targets, serde::deserialize<std::string>(value));
				}
				else if (key == "Prefab" || key == "ShaderPath" || key == "PathModel") {
					throw std::runtime_error(key + " must be a string");
				}
			}
			else if (key == "PathTexture" || key == "StreamMips" || (key == "Materials" && value.is_array())) {
				if (!value.is_array()) {
					throw std::runtime_error(key + " must be an array");
				}
				for (auto& item : value) {
					Add(targets, serde::deserialize<std::string>(item));
				}
			}
			else if (key == "Materials" && extension == ".json" && value.is_object()) {
				for (const auto& [path, settings] : value.items()) {
					Add(targets, path);
				}
			}
			else if (key == "Uniforms" && extension == ".mat" && value.is_object()) {
				for (auto& [name, uniform] : value.items()) {
					if (uniform.is_string()) {
						Add(targets, serde::deserialize<std::string>(uniform));
					}
				}
			}
			else if (key == "Paths" && extension == ".shader" && value.is_object()) {
				for (auto& [stage, path] : value.items()) {
					Add(targets, serde::deserialize<std::string>(path));
				}
			}
			else if ((key == "Paths" || key == "Shaders") && value.is_array()) {
				for (auto& item : value) {
					if (item.contains("Path")) {
						Add(targets, serde::deserialize<std::string>(item.at("Path")));
					}
				}
			}
			else if (value.is_structured()) {
				References(value, targets, extension, key);
			}
		}
	}

	using Locate = std::function<Path(const std::string&)>;
	Json Resolve(const std::string& source, const Locate& locate, Paths& targets) {
		std::string path = source;
		Paths visited;
		std::vector<Json> patches;
		while (true) {
			if (!visited.insert(path).second) {
				return {};
			}
			const auto file = locate(path);
			if (file.empty()) {
				return {};
			}
			auto data = Json::parse(Open(file), nullptr, true, true);
			if (data.contains("##parent")) {
				const auto parent = serde::deserialize<std::string>(data.at("##parent"));
				if (!parent.empty()) {
					if (path == source) {
						Add(targets, parent);
					}
					path = NormalizeVirtualPath(parent);
					patches.push_back(std::move(data.at("##patch")));
					continue;
				}
			}
			for (auto it = patches.rbegin(); it != patches.rend(); ++it) {
				data = data.patch(*it);
			}
			return data;
		}
	}
	void Scan(const std::string& path, const Locate& locate, Paths& targets) {
		const auto file = locate(path);
		auto extension = STORAGE::Utf8(file.extension());
		std::ranges::transform(extension, extension.begin(),
			[](char character) { return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character; });
		static const Paths sources { ".glsl", ".comp", ".vert", ".frag", ".geom", ".tesc", ".tese", ".rgen", ".rmiss", ".rchit", ".rahit", ".rcall",
			".rint" };
		if (sources.contains(extension)) {
			auto input = Open(file);
			std::string line;
			while (std::getline(input, line)) {
				if (auto child = ShaderInclude(path, line)) {
					Add(targets, *child);
				}
			}
			return;
		}
		static const Paths descriptors { ".json", ".pack", ".mat", ".model", ".texture", ".sound", ".shader", ".stategraph", ".animation",
			".blendspace1d", ".spinegraph", ".gltf", ".input", ".haptic", ".pcg" };
		if (!descriptors.contains(extension)) {
			return;
		}
		auto document = Resolve(path, locate, targets);
		if (document.is_null()) {
			return;
		}
		if (extension == ".pack") {
			auto pack = serde::deserialize<ResourcePackDef>(document);
			for (const auto& dependency : pack.packs) {
				Add(targets, dependency);
			}
			for (const auto& [type, items] : pack.resources) {
				for (const auto& item : items) {
					if (item.method == "memory") {
						continue;
					}
					if (item.method != "file" && item.method != "resource") {
						throw std::runtime_error("Invalid preload method: " + item.method);
					}
					Add(targets, item.path);
				}
			}
		}
		else if (extension == ".pcg") {
			auto& nodes = document.at("Nodes");
			if (!nodes.is_array()) {
				throw std::runtime_error("Nodes must be an array");
			}
			for (auto& node : nodes) {
				for (const char* key : { "PrefabPath", "ModelPath" }) {
					if (node.contains(key)) {
						Add(targets, serde::deserialize<std::string>(node.at(key)));
					}
				}
			}
		}
		else if (extension == ".gltf") {
			for (const char* table : { "buffers", "images" }) {
				if (!document.contains(table)) {
					continue;
				}
				for (auto& entry : document.at(table)) {
					if (!entry.contains("uri")) {
						continue;
					}
					const auto uri = serde::deserialize<std::string>(entry.at("uri"));
					if (!uri.empty() && !uri.starts_with("data:")) {
						Add(targets, STORAGE::Utf8((std::filesystem::u8path(path).parent_path() / std::filesystem::u8path(uri)).lexically_normal()));
					}
				}
			}
		}
		else {
			References(document, targets, extension);
		}
	}
}
#ifndef IKIGAI_ASSET_VALIDATOR_STANDALONE
AssetDependencyGraph AssetDependencyGraph::scanLive(FileSystem& files, const std::string& root) {
	AssetDependencyGraph graph;
	Files native;
	const Locate locate = [&](const std::string& path) {
		auto [it, added] = native.try_emplace(path);
		if (added) {
			if (auto file = files.getAbsolutePath(path)) {
				it->second = std::filesystem::u8path(*file);
			}
		}
		return it->second;
	};
	std::vector<std::string> pending { NormalizeVirtualPath(root) };
	Paths visited;
	while (!pending.empty()) {
		const auto path = std::move(pending.back());
		pending.pop_back();
		if (!visited.insert(path).second || locate(path).empty()) {
			continue;
		}
		auto& targets = graph.mDependencies[path];
		try {
			Scan(path, locate, targets);
		} catch (const std::exception& error) {
			graph.mIssues.push_back({ AssetIssueKind::Invalid, path, error.what() });
		}
		pending.insert(pending.end(), targets.begin(), targets.end());
	}
	graph.validate({});
	return graph;
}
#endif
AssetDependencyGraph AssetDependencyGraph::scanProject(const std::string& projectRoot, const std::string& platform) {
	return scanProjectWithOutputs(projectRoot, platform, {});
}
AssetDependencyGraph AssetDependencyGraph::scanProjectWithOutputs(
	const std::string& projectRoot, const std::string& platform, const std::vector<std::string>& expectedOutputs) {
	AssetDependencyGraph graph;
	const auto root = std::filesystem::u8path(projectRoot);
	const auto packs = ContentPackRoots(STORAGE::Utf8(root / ""));
	const auto selected = SelectPacks(packs, platform);
	Files files;
	Paths excluded;
	const auto mount = [&](const Path& dir, bool enabled) {
		if (!std::filesystem::is_directory(dir)) {
			throw std::runtime_error("Missing asset directory: " + STORAGE::Utf8(dir));
		}
		for (auto it = std::filesystem::recursive_directory_iterator(dir); it != std::filesystem::recursive_directory_iterator(); ++it) {
			const auto& file = it->path();
			if (it->is_symlink() || STORAGE::Utf8(file.filename()).starts_with(".")) {
				it.disable_recursion_pending();
				continue;
			}
			if (!it->is_regular_file() || file == dir / "pack.json") {
				continue;
			}
			const auto path = NormalizeVirtualPath(STORAGE::Utf8(file.lexically_relative(dir)));
			if (!enabled) {
				excluded.insert(path);
				continue;
			}
			if (auto previous = files.find(path); previous != files.end()) {
				// The runtime mounts game assets last, including the project's input actions.
				const bool inputOverride
					= path == "/Configs/input.input" && dir == root / "assets/game" && previous->second == root / "assets/engine/Configs/input.input";
				graph.mIssues.push_back(
					{ AssetIssueKind::Duplicate, path, STORAGE::Utf8(previous->second) + " / " + STORAGE::Utf8(file), inputOverride });
			}
			files[path] = file;
		}
	};
	mount(root / "assets/engine", true);
	for (const auto& pack : packs) {
		mount(pack, selected.contains(STORAGE::Utf8(pack.filename())));
	}
	if (std::filesystem::exists(root / "assets/game")) {
		mount(root / "assets/game", true);
	}
	const Locate locate = [&](const std::string& path) {
		const auto found = files.find(path);
		return found == files.end() ? Path {} : found->second;
	};
	for (const auto& [path, file] : files) {
		try {
			Scan(path, locate, graph.mDependencies[path]);
		} catch (const std::exception& error) {
			graph.mIssues.push_back({ AssetIssueKind::Invalid, path, error.what() });
		}
	}
	for (const auto& path : expectedOutputs) {
		graph.mDependencies.try_emplace(NormalizeVirtualPath(path));
	}
	graph.validate(excluded);
	return graph;
}
}
