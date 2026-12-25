#pragma once
#ifdef USE_EDITOR
#include "resourceDocument.h"
#if USE_LUA || USE_IKIGAI_SCRIPT
#include "scriptInspector.h"
#endif

namespace IKIGAI::UI {
class ViewHost;
}

namespace IKIGAI::EDITOR {
class PrefabSourceEditor final : public ResourceEditor {
public:
	void registerView(UI::ViewHost& host);
	void draw();
	void open(std::string path);
	bool visible() const;
	void setVisible(bool visible);
	bool focused() const;

private:
	void openDocument(std::string path);
	void load(const std::string& path);
	void reload();
	void reloadInstances();
	void validate();
	void drawToolbar();
	void drawHierarchy();
	void drawFields();
	void drawSource();
	void save(const std::string& path, SaveMode mode) override;
	std::string suggestedPath() const override;
	void restored() override;
	void saved() override;
	std::string title() const;

	UI::ViewHost* mHost = nullptr;
	bool mVisible = false;
	bool mShowSource = false;
	int mSelected = 0;
	std::string mInput {};
	std::string mDraft {};
#if USE_LUA || USE_IKIGAI_SCRIPT
	ScriptInspectorState mScriptInspector {};
#endif
};
}
#endif
