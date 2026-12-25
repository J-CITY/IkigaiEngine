#pragma once
#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "nodeGraphEditor.h"
#include "resourceDocument.h"

#include <memory>

namespace IKIGAI::UI {
class ViewHost;
}

namespace IKIGAI::EDITOR {
namespace PCG {
	struct Graph;
}

class PcgEditor final : public ResourceEditor {
public:
	PcgEditor();
	~PcgEditor() override;
	void registerView(UI::ViewHost& host);
	void open(std::string path);
	void newGraph(std::string path = {});
	void draw();
	bool visible() const;
	void setVisible(bool value);
	bool focused() const;
	void dispatch(ResourceAction action);

private:
	struct GraphState;
	void load(const std::string& path);
	void requestOpen(std::string path);
	void requestNew(std::string path);
	void refresh();
	void graphChanged();
	void evaluatePreview();
	void drawSurfaceBinding();
	void drawScenePreview();
	void record(PCG::Graph graph, unsigned gesture = 0);
	void drawCanvas();
	void drawInspector();
	void drawPreview();
	void drawDiagnostics();
	void bake();
	std::string bakeBlockReason() const;
	bool editable() const;
	void save(const std::string& path, SaveMode mode) override;
	void restored() override;
	void saved() override;
	std::string suggestedPath() const override;

	std::unique_ptr<GraphState> mGraph;
	NodeGraphEditor mCanvas {};
	UI::ViewHost* mHost = nullptr;
	std::string mPath = "/procedural.pcg";
	bool mVisible = false;
};
}
#endif
