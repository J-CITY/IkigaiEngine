#pragma once
#ifdef USE_EDITOR
#include <memory>
#include <string>

namespace IKIGAI::RENDER {
class Renderer;
}
namespace IKIGAI::EDITOR {
namespace SHADER_GRAPH {
	struct CompileResult;
}

class ShaderGraphPreview {
public:
	ShaderGraphPreview();
	~ShaderGraphPreview();
	void beginFrame(bool visible);
	void draw();
	void render(RENDER::Renderer& renderer, const SHADER_GRAPH::CompileResult& result);
	void invalidate();
	void reset();
	bool currentReady() const;
	const std::string& error() const;

private:
	struct State;
	std::unique_ptr<State> mState;
};
}
#endif
