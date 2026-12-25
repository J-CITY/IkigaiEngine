#pragma once
#ifdef USE_EDITOR
#include "resourceDocument.h"
#include <memory>

namespace IKIGAI::UI {
class ViewHost;
}
namespace IKIGAI::RENDER {
class Renderer;
}
namespace IKIGAI::EDITOR {
namespace SHADER_GRAPH {
	struct Graph;
	struct CompileResult;
}

class ShaderGraphEditor final : public ResourceEditor {
public:
	ShaderGraphEditor();
	~ShaderGraphEditor() override;
	void registerView(UI::ViewHost& host);
	void show();
	void open(std::string path);
	void newGraph(std::string initialPath = {});
	void reload();
	void close();
	void dispatch(ResourceAction action);
	void requestReplace(std::function<void()> action);
	void finishEdits();
	bool focused() const;
	const SHADER_GRAPH::Graph& graph() const;
	const SHADER_GRAPH::CompileResult& compileResult() const;
	void editGraph(SHADER_GRAPH::Graph graph);
	void beginFrame();
	void renderPreview(RENDER::Renderer& renderer);
	void draw();

private:
	struct State;
	std::unique_ptr<State> mState;
	std::string title() const;
	void load(const std::string& path);
	void compile();
	void record();
	void exportMaterial();
	void drawToolbar();
	void drawCanvas();
	void drawProperties();
	void drawDiagnostics();
	void drawPreview();
	void save(const std::string& path, SaveMode mode) override;
	void restored() override;
	void saved() override;
	std::string suggestedPath() const override;
};
}
#endif
