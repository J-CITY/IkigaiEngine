#pragma once

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "animationGraphEditorBase.h"
#include "skeletalModule/stateGraphRuntime.h"
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace IKIGAI::EDITOR {
class SkeletalAnimationEditor final : public AnimationGraphEditorBase {
public:
	SkeletalAnimationEditor();
	bool openResource(const std::string& path);
	void save();
	void reload();
	void drawAssets();
	void drawGraph();
	void drawDetails();
	void drawPreview();

private:
	void onDocumentChanged() override;
	void selectState(const std::string& name);
	void selectClip(const std::string& name);
	void selectTransition(size_t index);
	std::string mSelectedState;
	std::string mSelectedClip;
	std::string mNewStateName;
	std::string mNodeText;
	std::string mWhenText;
	std::optional<size_t> mSelectedTransition;
	std::shared_ptr<const SKELETON::StateGraphDefinition> mCompiled;
};
}
#endif
