#pragma once
#ifdef USE_EDITOR
#include <string>

namespace IKIGAI::EDITOR {
namespace SHADER_GRAPH {
	struct CompileResult;
}

// Exports to fresh VFS paths. Caller must validate the current GPU preview before publishing.
std::string ExportShaderGraph(const SHADER_GRAPH::CompileResult& result, const std::string& materialPath);
}
#endif
