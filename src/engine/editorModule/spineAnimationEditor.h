#pragma once

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "animationGraphEditorBase.h"
#include <optional>

namespace IKIGAI::ECS {
class SpineComponent;
}

namespace IKIGAI::EDITOR {
class SpineAnimationEditor final : public AnimationGraphEditorBase {
public:
	SpineAnimationEditor();
	bool openResource(const std::string& path);
	void reload();
	void save();
	void drawAssets();
	void drawGraph();
	void drawDetails();
	void drawPreview();

private:
	void onDocumentChanged() override;
	void selectState(const std::string& name);
	ECS::SpineComponent* selectedComponent() const;
	std::string mSelectedState;
	std::string mNewStateName;
	std::string mNewParameterName;
	std::optional<size_t> mSelectedTransition;
};
}
#endif
