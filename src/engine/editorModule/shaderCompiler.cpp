#include "shaderCompiler.h"
#ifdef USE_EDITOR
#include "renderModule/backends/interface/shaderInterface.h"
#include "renderModule/render.h"
#include "resourceDocument.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/jsonLoader.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/shaderInclude.h"
#include "resourceModule/shaderManager.h"
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <set>
#include <sstream>

namespace IKIGAI::EDITOR {
namespace {
	using namespace RENDER;
	using namespace RESOURCES;

	void report(ShaderBuild& result, const std::string& stage, const std::string& path, const ShaderSourceContext& context, const std::string& log) {
		std::istringstream stream(log);
		std::string message;
		const auto before = result.errors.size();
		while (std::getline(stream, message)) {
			// glslang reports flattened stage lines as "ERROR: 0:<line>: ...".
			constexpr std::string_view prefix = "ERROR: 0:";
			const auto position = message.find(prefix);
			if (position == std::string::npos) {
				continue;
			}
			unsigned number = 0;
			const auto parsed = std::from_chars(message.data() + position + prefix.size(), message.data() + message.size(), number);
			if (parsed.ec != std::errc {} || !number || number > context.lines.size()) {
				continue;
			}
			const auto& at = context.lines[number - 1];
			const auto start = message.find_first_not_of(": ", parsed.ptr - message.data());
			result.errors.push_back({ stage, at.path, at.line, start == std::string::npos ? message : message.substr(start) });
		}
		if (before == result.errors.size()) {
			result.errors.push_back({ stage, path, 0, log.empty() ? "GLSL compilation failed" : log });
		}
	}

	std::vector<std::string> reachable(const ShaderProgram& program, const std::map<std::string, std::vector<std::string>>& edges) {
		std::vector<std::string> files;
		std::unordered_set<std::string> visited;
		for (const auto& stage : program.stages) {
			if (!stage.Path.empty() && visited.insert(stage.Path).second) {
				files.push_back(stage.Path);
			}
		}
		for (size_t i = 0; i < files.size(); ++i) {
			if (const auto it = edges.find(files[i]); it != edges.end()) {
				for (const auto& child : it->second) {
					if (visited.insert(child).second) {
						files.push_back(child);
					}
				}
			}
		}
		return files;
	}
}

bool IsShaderSource(const std::string& extension) {
	static const std::set<std::string> extensions { ".glsl", ".vert", ".frag", ".geom", ".tesc", ".tese", ".mesh", ".comp", ".rgen", ".rchit",
		".rahit", ".rmiss", ".rcall", ".rint" };
	return extensions.contains(extension);
}

ShaderProgram ReadShaderProgram(const std::string& path) {
	ShaderProgram item;
	try {
		auto data = UTILS::FromJsonStr<ShaderResource>(ResourceDocument::read(path), path);
		if (data.isErr()) {
			throw std::runtime_error(data.unwrapErr().text);
		}
		item.resource = data.unwrap();
		item.resource.path = path;
		item.binary = item.resource.useBinary;
		// getProgramResource rejects binary modules. Their paths are still useful for inspection.
		if (item.binary) {
			for (const auto& [type, file] : item.resource.getPaths()) {
				auto& stage = item.stages.emplace_back();
				stage.Name = ShaderResource::toStr.at(type);
				stage.Stage = type;
				stage.Path = file;
			}
		}
		else {
			item.stages = item.resource.getProgramResource().Shaders;
		}
		for (auto& stage : item.stages) {
			if (!ShaderResource::toStr.contains(stage.Stage)) {
				throw std::invalid_argument("Invalid shader stage: " + stage.Name);
			}
			if (!stage.Path.empty()) {
				stage.Path = FileSystem::normalizePath(stage.Path);
				item.binary |= stage.Path.ends_with(".spv");
			}
			else if (stage.Source.empty()) {
				throw std::invalid_argument("Missing source for " + stage.Name);
			}
		}
	} catch (const std::exception& error) {
		item.error = error.what();
	}
	return item;
}

ShaderBuild CompileShaderProgram(Renderer& renderer, const ShaderProgram& program, unsigned layers, ShaderBuffers& buffers, bool stageOnly) {
	ShaderBuild result;
	auto resource = program.resource;
	if (program.binary || !program.error.empty() || program.stages.empty() || layers > 3 || (layers && !resource.supportsPbrLayers)) {
		result.errors.push_back({ "Program", resource.path, 0,
			program.binary			 ? "Binary program is read-only"
			: !program.error.empty() ? program.error
									 : "Invalid shader stages or PBR layer count" });
		return result;
	}
	resource.compiledPbrLayerCount = layers;
	std::unordered_set<std::string> dependencies { resource.path };
	for (const auto& stage : program.stages) {
		const auto& label = stage.Name.empty() ? ShaderResource::toStr.at(stage.Stage) : stage.Name;
		ShaderSourceContext context { buffers };
		auto source = stage.Source;
		if (source.empty()) {
			try {
				source = ShaderLoader::ResolveStage(resource, stage.Path, dependencies, &context);
			} catch (const std::exception& error) {
				result.errors.push_back({ label, context.reading.path, context.reading.line, error.what() });
				continue;
			}
		}
		try {
			if (stage.Language != "GLSL" || stage.EntryPoint != "main" || source.starts_with("\x03\x02\x23\x07")
				|| source.find('\0') != std::string::npos) {
				throw std::invalid_argument("Expected GLSL source with a main entry point");
			}
			const bool metal = DriverInterface::settings.backend == RenderSettings::Backend::METAL;
			auto spirv = CompileGlslToSpirv(stage.Stage, source, {}, metal && resource.bindingMode == ShaderBindingMode::Bound);
			if (spirv.empty()) {
				throw std::runtime_error("Compiler returned no SPIR-V");
			}
			++result.stages;
			resource.spirvSources.emplace(stage.Stage, std::move(spirv));
		} catch (const std::exception& error) {
			report(result, label, stage.Path, context, error.what());
		}
	}
	// Named ray tracing/compute modules are assembled by their render graph step, not a raster program.
	if (!result.errors.empty() || stageOnly || !resource.Shaders.empty()) {
		return result;
	}
	try {
		result.shader = renderer.createShader(resource);
		if (!result.shader) {
			throw std::runtime_error("Backend could not create the shader");
		}
		result.shader->mSourceDependencies = std::move(dependencies);
	} catch (const std::exception& error) {
		result.errors.push_back({ "Backend", resource.path, 0, error.what() });
	}
	return result;
}

void ShaderCatalog::refresh() {
	programs.clear();
	sources.clear();
	mIncludes.clear();
	mDrafts.clear();
	scan("/shaders");
	std::ranges::sort(sources);
}

void ShaderCatalog::scan(const std::string& folder) {
	for (const auto& entry : ServiceManager::Get<FileSystem>().listLiveDirectory(folder)) {
		if (entry.isDirectory) {
			scan(entry.path);
		}
		else if (entry.path.ends_with(".shader")) {
			index(entry.path);
		}
		else if (IsShaderSource(std::filesystem::path(entry.path).extension().string())) {
			sources.push_back(entry.path);
		}
	}
}

void ShaderCatalog::index(const std::string& path) {
	auto& program = programs[path];
	program = ReadShaderProgram(path);
	if (program.error.empty() && !program.binary) {
		for (const auto& stage : program.stages) {
			if (!stage.Path.empty() && stage.Language == "GLSL" && !mIncludes.contains(stage.Path)) {
				readIncludes(stage.Path);
			}
		}
	}
}

void ShaderCatalog::readIncludes(const std::string& path, const std::string* text) {
	auto& children = mIncludes[path];
	children.clear();
	try {
		std::istringstream input(text ? *text : ResourceDocument::read(path));
		std::string line;
		while (std::getline(input, line)) {
			if (const auto child = ShaderInclude(path, line)) {
				children.push_back(FileSystem::normalizePath(*child));
			}
		}
	} catch (const std::exception&) {
		// Keep the program selectable. ResolveStage diagnoses unreadable sources when compiling it.
	}
	for (const auto& child : children) {
		if (!mIncludes.contains(child)) {
			readIncludes(child);
		}
	}
}

void ShaderCatalog::updateIncludes(const ShaderBuffers& buffers) {
	for (const auto& path : mDrafts) {
		if (!buffers.contains(path)) {
			readIncludes(path);
		}
	}
	mDrafts.clear();
	for (const auto& [path, text] : buffers) {
		readIncludes(path, &text);
		mDrafts.insert(path);
	}
}

std::vector<std::string> ShaderCatalog::users(const std::string& source) const {
	std::vector<std::string> result;
	for (const auto& [path, program] : programs) {
		const auto files = reachable(program, mIncludes);
		if (std::ranges::find(files, source) != files.end()) {
			result.push_back(path);
		}
	}
	return result;
}

std::vector<std::string> ShaderCatalog::includes(const std::string& program) const {
	const auto& item = programs.at(program);
	auto files = reachable(item, mIncludes);
	std::erase_if(files, [&](const auto& path) { return std::ranges::any_of(item.stages, [&](const auto& stage) { return stage.Path == path; }); });
	return files;
}
}
#endif
