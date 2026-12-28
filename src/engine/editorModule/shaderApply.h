#pragma once

#ifdef USE_EDITOR
#include "shaderCompiler.h"

namespace IKIGAI::RENDER {
class GameRendererInterface;
}
namespace IKIGAI::EDITOR {
struct ShaderApplyResult {
	size_t instances = 0;
	size_t variants = 0;
	std::shared_ptr<RENDER::ShaderInterface> preview {};
	std::unordered_set<std::string> sources {};
	std::vector<ShaderIssue> errors {};
	std::string warning {};
};

// Owner-thread frame boundary only. No descriptor or source writes.
ShaderApplyResult ApplyShaderProgram(RENDER::Renderer& renderer, RENDER::GameRendererInterface& game, const std::string& program, unsigned layers,
	const std::string& activeSource, ShaderBuffers buffers, const std::vector<std::string>& changedSources);
}
#endif
