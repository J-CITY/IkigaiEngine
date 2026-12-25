#pragma once
#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "animationGraphEditorBase.h"
#include "skeletalModule/stateGraphRuntime.h"

namespace IKIGAI::EDITOR {
class SkeletalAnimationEditor final : public AnimationGraphEditorBase {
public:
	SkeletalAnimationEditor();
	void drawAssets();
	void drawDetails();
	void drawPreview();

private:
	Json newGraph() const override;
	void compile(const Json& graph) override;
	void invalidate() override;
	void startPreview() override;
	void selectionChanged() override;
	void selectClip(const std::string& name);
	void drawLayers();
	void drawBlend(Json& node, const Json& document, bool& changed);
	std::string mSelectedClip {};
	std::string mNewClip {};
	std::string mNodeText {};
	std::string mLastEvent {};
	float mYaw = .35f;
	std::shared_ptr<const SKELETON::StateGraphDefinition> mCompiled {};
	std::unique_ptr<SKELETON::StateGraphRuntime> mRuntime {};
};
}
#endif
