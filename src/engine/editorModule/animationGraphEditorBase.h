#pragma once
#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "animationGraphCanvas.h"
#include "imguiViewsModule/view.h"
#include "resourceDocument.h"
#include <optional>
#include <string>
#include <vector>

namespace IKIGAI::UI {
class ViewHost;
}
namespace IKIGAI::EDITOR {
class AnimationGraphEditorBase : public UI::Controller, public ResourceEditor {
	friend class AnimationGraphCanvas;

public:
	bool openResource(const std::string& path);
	void drawWindow(UI::ViewHost& host, const std::string& path);
	void drawGraph();
	void connect(const std::string& source, const std::string& target);
	void removeTransition(const std::string& source, size_t index);

protected:
	using Json = nlohmann::json;
	AnimationGraphEditorBase(std::string prefix, std::string extension);
	bool hasDocument() const;
	void record(Json next, bool layoutOnly = false);
	void drawParameters();
	void drawTransitions();
	void drawStateActions();
	void drawPose(const std::vector<ImVec2>& points, const std::vector<int>& parents);
	void selectState(const std::string& name);
	void selectTransition(size_t index);
	virtual Json newGraph() const = 0;
	virtual void compile(const Json& graph) = 0;
	virtual void invalidate() = 0;
	virtual void startPreview() = 0;
	virtual void selectionChanged() { }
	virtual void onSaved() { }
	std::string mSelectedState {};
	std::optional<size_t> mSelectedTransition {};
	std::string mNewStateName {};
	std::string mActiveState {};
	bool mPaused = false;
	bool mPreviewDrawn = false;

private:
	AnimationGraphCanvas mCanvas {};
	std::string mExtension {};
	std::string mNewParameterName {};
	std::string mParameterType = "float";
	std::string mInput {};
	std::string mWhenText {};
	bool mVisible = false;
	bool mSkeletal = false;
	void validate(const Json& graph);
	void replace(std::string path, Json next, std::optional<std::string> source);
	void reload();
	void save(const std::string& path, SaveMode mode) override;
	std::string suggestedPath() const override;
	void restored() override;
	void saved() override;
};
}
#endif
