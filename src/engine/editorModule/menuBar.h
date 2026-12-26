#pragma once
#include "editorWindow.h"
#ifdef USE_EDITOR
#include "sceneModule/sceneLoading.h"
#include "taskModule/backgroundTicket.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
namespace IKIGAI::EDITOR {
struct DemoCatalog;

class MenuBar : public EditorWindow {
public:
	virtual ~MenuBar() override = default;
	void draw() override;
	std::function<void()> beforeSceneWrite {};
	std::function<void()> showParticles {};
	void requestNew();
	void requestOpen(std::string path = {});
	void requestSave(bool saveAs = false);
	void requestClose();
	bool finishFrame(bool sceneShortcuts = true);
	[[nodiscard]] bool hasPendingAction() const {
		return mSaveRequested || mAction != Action::None || mDialog != Dialog::None;
	}

private:
	enum class Action { None, New, Open, Close };
	enum class Dialog { None, Open, SaveAs, Unsaved, Overwrite, Error };
	Action mAction = Action::None;
	Dialog mDialog = Dialog::None;
	bool mSaveRequested = false;
	std::string mPath;
	std::string mNextScene;
	std::string mError;
	SCENE_SYSTEM::SceneLoadHandle mLoad;
	void replaceScene();
	void confirmReplacement();
	void save(const std::string& path);
	void cancel();
	bool mRayTracingAvailable = false;
	void updateDemoAvailability(bool opened);
	std::shared_ptr<const DemoCatalog> mCatalog {};
	std::shared_ptr<DemoCatalog> mPending {};
	std::optional<TASK::BackgroundTicket> mScan {};
	std::optional<uint64_t> mContentGeneration {};
};
}

#endif
