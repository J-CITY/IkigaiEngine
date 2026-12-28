#pragma once
#ifdef USE_EDITOR
#include "renderModule/backends/interface/resourceStruct.h"
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace IKIGAI::RENDER {
class Renderer;
class ShaderInterface;
}

namespace IKIGAI::EDITOR {
using ShaderBuffers = std::unordered_map<std::string, std::string>;

struct ShaderIssue {
	std::string stage {};
	std::string path {};
	int line = 0;
	std::string message {};
};

struct ShaderBuild {
	std::shared_ptr<RENDER::ShaderInterface> shader {};
	std::vector<ShaderIssue> errors {};
	std::size_t stages = 0;
};

struct ShaderProgram {
	RENDER::ShaderResource resource {};
	std::vector<RENDER::RayTracingShader> stages {};
	std::string error {};
	bool binary = false;
};

bool IsShaderSource(const std::string& extension);
ShaderProgram ReadShaderProgram(const std::string& path);
ShaderBuild CompileShaderProgram(
	RENDER::Renderer& renderer, const ShaderProgram& program, unsigned layers, ShaderBuffers& buffers, bool stageOnly = false);

class ShaderCatalog {
public:
	void refresh();
	void index(const std::string& program);
	void updateIncludes(const ShaderBuffers& buffers);
	std::vector<std::string> users(const std::string& source) const;
	std::vector<std::string> includes(const std::string& program) const;
	std::map<std::string, ShaderProgram> programs {};
	std::vector<std::string> sources {};

private:
	std::map<std::string, std::vector<std::string>> mIncludes {};
	std::unordered_set<std::string> mDrafts {};
	void scan(const std::string& folder);
	void readIncludes(const std::string& path, const std::string* text = nullptr);
};
}
#endif
