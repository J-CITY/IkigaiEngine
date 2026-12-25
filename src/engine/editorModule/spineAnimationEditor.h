#pragma once
#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "animationGraphEditorBase.h"
#include <memory>

namespace IKIGAI::ECS {
class SpineComponent;
class SpineStateGraph;
}
namespace IKIGAI::RENDER::SPINE {
class SpineController;
}
namespace IKIGAI::EDITOR {
class SpineAnimationEditor final : public AnimationGraphEditorBase {
public:
	SpineAnimationEditor();
	~SpineAnimationEditor() override;
	void drawAssets();
	void drawDetails();
	void drawPreview();

private:
	Json newGraph() const override;
	void compile(const Json& graph) override;
	void invalidate() override;
	void startPreview() override;
	void onSaved() override;
	ECS::SpineComponent* selectedComponent() const;
	std::unique_ptr<RENDER::SPINE::SpineController> mController {};
	std::unique_ptr<ECS::SpineStateGraph> mRuntime {};
};
}
#endif
