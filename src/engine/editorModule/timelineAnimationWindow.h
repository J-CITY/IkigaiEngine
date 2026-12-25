#pragma once
#ifdef USE_EDITOR
#include "audioClipTrack.h"
#include "editorWindow.h"
#include "resourceDocument.h"
#include "timelineKeys.h"
#include <memory>

namespace IKIGAI::UI {
class ViewHost;
}
namespace IKIGAI::EDITOR {
class TimelineAnimationWindow final : public EditorWindow, public ResourceEditor {
public:
	TimelineAnimationWindow();
	~TimelineAnimationWindow() override;
	void registerView(UI::ViewHost& host);
	void show();
	void openResource(const std::string& path);
	bool isPreviewing() const;
	void stopPreview();
	void draw() override;
	bool focused() const;

private:
	struct Preview;
	ANIMATION::TimelineAnimationDescriptor mDraft {};
	TimelineKeys mKeys {};
	std::unique_ptr<ANIMATION::Animation> mAnimation {};
	std::unique_ptr<Preview> mPreview {};
	UI::ViewHost* mHost = nullptr;
	AudioClipTrack mAudioTrack {};
	std::string mInput {};
	std::string mSelectedRange {};
	int mCurrentFrame = 0;
	bool mDrawn = false;
	void save(const std::string& path, SaveMode mode) override;
	std::string suggestedPath() const override;
	void restored() override;
	void saved() override;
	std::string title() const;
	void load(const std::string& path);
	void newAnimation();
	void close();
	void markDirty();
	void previewFrame(int frame);
	void togglePlay();
	void tickPreview();
	const ANIMATION::TimelineRangeDescriptor* selectedRange() const;
	void jumpToRangeStart();
	void addRange();
	void removeRange();
	void drawRanges();
	void drawCameraCuts();
	void drawSkeletalClips();
	void drawAudioClips();
	void drawAssetPicker();
	void drawTransport();
	void drawTracks();
	void drawToolbar();
	void command(const std::string& action);
};
}
#endif
