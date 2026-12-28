#pragma once
#ifdef USE_EDITOR
#include "shaderDocuments.h"
#include <memory>

namespace IKIGAI::RENDER {
class Renderer;
class GameRendererInterface;
}
namespace IKIGAI::EDITOR {
class MaterialEditor;
class ShaderEditor {
public:
	explicit ShaderEditor(MaterialEditor& material);
	~ShaderEditor();
	void show();
	void open(std::string path);
	void draw();
	void beginFrame();
	void applyPending(RENDER::Renderer& renderer, RENDER::GameRendererInterface& game, bool canApply);
	void renderPreview(RENDER::Renderer& renderer);
	bool focused() const;
	std::function<void(const std::string&)> inspect {};
	ShaderDocuments documents {};

private:
	struct State;
	std::unique_ptr<State> mState;
};
}
#endif
