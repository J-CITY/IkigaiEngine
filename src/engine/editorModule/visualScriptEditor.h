#pragma once

#if defined(USE_EDITOR) && USE_IKIGAI_SCRIPT && USE_JSON_VIEWS && !defined(OCULUS)
#include "nodeGraphEditor.h"
#include "resourceDocument.h"
#include <functional>
#include <memory>

namespace IKIGAI::UI {
class ViewHost;
}

namespace IKIGAI::EDITOR {
class VisualScriptEditor final : public ResourceEditor {
public:
	using AttachHandler = std::function<void(const std::string& scriptPath)>;

	VisualScriptEditor();
	~VisualScriptEditor() override;
	void registerView(UI::ViewHost& host);
	void open(std::string path);
	void newGraph(std::string path = {});
	void draw();
	bool visible() const;
	void setVisible(bool value);
	bool focused() const;
	bool busy() const;
	void showBreakpoint();
	void dispatch(ResourceAction action);
	void setAttachHandler(AttachHandler handler);
	static std::string requireExportedScript(const std::string& graphVfsPath);

private:
	struct State;
	std::unique_ptr<State> mState;
	NodeGraphEditor mCanvas {};
	UI::ViewHost* mHost = nullptr;
	AttachHandler mAttachHandler {};
	std::string mPath = "/scripts/initialize.ikgraph";
	bool mVisible = false;
	bool mFocusRequested = false;

	bool editable() const;
	bool compilable() const;
	void requestOpen(const std::string& path, bool reload = false);
	void load(const std::string& path);
	void refresh();
	void record(ResourceDocument::Json graph, unsigned gesture = 0);
	void drawCanvas();
	void drawInspector();
	void drawDiagnostics();
	void drawSource();
	void compile();
	void exportScript();
	void pollExport();
	void attach();
	void save(const std::string& path, SaveMode mode) override;
	void restored() override;
	void saved() override;
	std::string suggestedPath() const override;
};
}
#endif
