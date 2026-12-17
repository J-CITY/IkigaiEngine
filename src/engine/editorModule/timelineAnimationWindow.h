#pragma once
#include <string>

#include "audioClipTrack.h"
#include "editorWindow.h"
#include "utilsModule/animation.h"

#ifdef USE_EDITOR

#include <memory>

namespace IKIGAI {
namespace ANIMATION {
	class Animation;
}
}

namespace IKIGAI::EDITOR {
class TimelineAnimationWindow : public EditorWindow {
	struct Preview;
	std::unique_ptr<Preview> mPreview;
	std::unique_ptr<IKIGAI::ANIMATION::Animation> mAnimation;
	std::weak_ptr<void> mBoundScene;
	AudioClipTrack mAudioTrack;
	int mCurrentFrame = 0;
	std::string mResourcePath;
	bool mDirty = false;

	IKIGAI::ANIMATION::TimelineAnimationDescriptor toDescriptor() const;
	void fromDescriptor(const IKIGAI::ANIMATION::TimelineAnimationDescriptor& desc);
	bool saveToFile(const std::string& path);
	void markDirty();
	void previewFrame(int frame);
	void drawCameraCuts();
	void drawSkeletalClips();
	void drawAudioClips();
	void drawAssetPicker();

public:
	TimelineAnimationWindow();
	void openResource(const std::string& path);
	void stopPreview();
	~TimelineAnimationWindow() override;
	void draw() override;
};
}
#endif
