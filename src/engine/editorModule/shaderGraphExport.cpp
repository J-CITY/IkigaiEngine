#include "shaderGraphExport.h"

#ifdef USE_EDITOR
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/serviceManager.h"
#include "shaderGraph.h"
#include <array>
#include <stdexcept>
#include <utility>

namespace IKIGAI::EDITOR {
std::string ExportShaderGraph(const SHADER_GRAPH::CompileResult& result, const std::string& materialPath) {
	if (!result.succeeded() || result.vertexSource.empty() || result.fragmentSource.empty()) {
		throw std::runtime_error("Fix graph compilation before exporting.");
	}
	const auto path = RESOURCES::FileSystem::normalizePath(materialPath);
	if (!path.ends_with(".mat") || path.size() <= 5 || path[path.size() - 5] == '/') {
		throw std::runtime_error("Choose a new .mat virtual path for the generated assets.");
	}
	const auto stem = path.substr(0, path.size() - 4);
	RENDER::ShaderResource shader {};
	shader.path = stem + ".shader";
	const auto vertexPath = stem + ".vert.glsl";
	const auto fragmentPath = stem + ".frag.glsl";
	shader.setPaths({ { RENDER::ShaderType::VERTEX, vertexPath }, { RENDER::ShaderType::FRAGMENT, fragmentPath } });
	RENDER::MaterialResource material = result.material;
	material.path = path;
	material.ShaderPath = shader.path;
	material.NeedFileWatch = true;
	const std::array<std::pair<std::string, std::string>, 4> outputs { {
		{ vertexPath, result.vertexSource },
		{ fragmentPath, result.fragmentSource },
		{ shader.path, serde::serialize<nlohmann::json>(shader).dump(2) },
		{ path, RESOURCES::MaterialLoader::Serialize(material).dump(2) },
	} };
	auto& files = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
	const auto mountLock = files.lockGeneration(files.generation());
	if (!mountLock.owns_lock()) {
		throw std::runtime_error("Resource mounts changed during export. Try again.");
	}
	for (const auto& output : outputs) {
		if (files.isValid(output.first)) {
			throw std::runtime_error("Export destination already exists: " + output.first + ". Choose a new material path.");
		}
	}
	for (const auto& [name, value] : material.Uniforms) {
		const auto* texture = std::get_if<std::string>(&value);
		if (texture && !texture->empty() && !files.isFileExist(*texture)) {
			throw std::runtime_error("Missing graph texture " + name + ": " + *texture);
		}
	}
	std::string published;
	try {
		// Publish stages first, then the shader descriptor, then the material which refers to it.
		// Each file uses the VFS atomic writer. Never replace existing user resources.
		for (const auto& [target, bytes] : outputs) {
			if (files.isValid(target)) {
				throw std::runtime_error("Export destination appeared during export: " + target);
			}
			files.writeTextAtomic(target, bytes).get();
			published += "\n" + target;
		}
	} catch (const std::exception& error) {
		std::string message = "Export failed: " + std::string(error.what());
		if (!published.empty()) {
			message += "\nFiles already published:" + published + "\nChoose another destination for a complete export.";
		}
		throw std::runtime_error(message);
	}
	return path;
}
}
#endif
