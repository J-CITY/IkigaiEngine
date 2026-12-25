#pragma once
#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "imguiViewsModule/view.h"
#include "renderModule/renderGraph/renderGraphCompiler.h"
#include "resourceDocument.h"
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace IKIGAI::UI {
class ViewHost;
}
namespace IKIGAI::EDITOR {
class RenderPipelineEditor final : public UI::Controller, public ResourceEditor {
public:
	RenderPipelineEditor();
	static std::shared_ptr<RenderPipelineEditor> registerView(UI::ViewHost& host);
	~RenderPipelineEditor() override = default;
	bool openResource(const std::string& path);
	void newGraph(std::string suggested = {});
	void drawWindow(UI::ViewHost& host);
	void drawSections();
	void drawCanvas();
	void drawDetails();
	void drawSchedule();
	void validate();
	void beginFrame();
	bool finishEdits();
	void handle(ResourceAction action);

private:
	using Json = nlohmann::json;
	struct Canvas;
	std::shared_ptr<Canvas> mCanvas {};
	void resetCanvas();
	void save(const std::string& path, SaveMode mode) override;
	void restored() override;
	void saved() override;
	std::string suggestedPath() const override;
	void load(const std::string& path);
	void reload();
	enum class ApplyMode { Settings, Graph };
	void requestApply(ApplyMode mode);
	void record(Json next, unsigned gesture = 0);
	void select(const std::string& section, std::optional<size_t> index = {}, bool focus = true);
	void syncSelection();
	void locateError();
	void add(const std::string& section);
	void drawForm();
	void drawPreview();
	void drawPlan();
	void drawProfiler();
	void inspect(const Json& source);
	const Json& source() const;
	Json* selectedValue(Json& data) const;
	const Json* selectedValue(const Json& data) const;
	static Json& array(Json& data, const std::string& section);
	static const Json& entries(const Json& data, const std::string& section);
	static std::string field(const Json& data, const char* key, std::string fallback = {});
	static bool flag(const Json& data, const char* key, bool fallback = false);
	static std::string name(const Json& item, size_t index);
	static std::string uniqueName(const Json& data, const std::string& section, std::string base);
	static bool explicitGraph(const Json& data);
	std::string mPathInput {};
	std::string mSuggestion {};
	std::string mSection = "Pipeline";
	std::optional<size_t> mIndex {};
	std::string mEditText {};
	std::string mFilter {};
	std::string mError {};
	std::string mApplyPath {};
	ApplyMode mApplyMode = ApplyMode::Settings;
	std::vector<std::string> mPassNames {};
	RENDER::GRAPH::Plan mPlan {};
	int mBackend = 0;
	int mLinkAccess = 0;
	int mLinkVersion = 1;
	bool mJsonChanged = false;
	bool mVisible = false;
	bool mFocusNode = false;
	bool mLayout = false;
	bool mFit = false;
};
}
#endif
