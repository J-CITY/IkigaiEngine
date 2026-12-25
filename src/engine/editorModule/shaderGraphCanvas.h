#pragma once
#ifdef USE_EDITOR
#include <cstdint>
#include <functional>
#include <memory>

namespace IKIGAI::EDITOR {
namespace SHADER_GRAPH {
	struct Graph;
}

class ShaderGraphCanvas {
public:
	using Change = std::function<void(const char*)>;

	ShaderGraphCanvas();
	~ShaderGraphCanvas();
	void reset();
	void selectNode(uint32_t id);
	void finishEdits(SHADER_GRAPH::Graph& graph, const Change& changed);
	void drawCanvas(SHADER_GRAPH::Graph& graph, const Change& changed, bool editable = true);
	void drawProperties(SHADER_GRAPH::Graph& graph, const Change& changed, bool editable = true);

private:
	struct Impl;
	std::unique_ptr<Impl> mImpl;
};
}
#endif
