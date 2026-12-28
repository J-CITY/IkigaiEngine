#pragma once
#ifdef USE_EDITOR
#include <memory>

namespace IKIGAI::RENDER {
class Renderer;
class ShaderInterface;
}
namespace IKIGAI::EDITOR {
class MaterialEditor;

class ShaderPreview {
public:
	ShaderPreview();
	~ShaderPreview();
	void setShader(std::shared_ptr<RENDER::ShaderInterface> shader, const MaterialEditor& editor);
	void reset();
	void beginFrame();
	void draw();
	void render(RENDER::Renderer& renderer);

private:
	struct State;
	std::unique_ptr<State> mState;
};
}
#endif
