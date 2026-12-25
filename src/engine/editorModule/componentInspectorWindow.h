#pragma once
#include "coreModule/ecs/components/materialRenderer.h"
#include "editorWindow.h"
#include <memory>

#ifdef USE_EDITOR
#if USE_LUA || USE_IKIGAI_SCRIPT
#include "scriptInspector.h"
#endif
namespace IKIGAI {
namespace ECS {
	class Object;
	class ComponentBase;
}
}

namespace IKIGAI::EDITOR {

void DrawMaterialWidget(ECS::MaterialRenderer::MaterialList& materials);

class ComponentInspectorWindow : public EditorWindow {
public:
	virtual ~ComponentInspectorWindow() override = default;
	void draw() override;
	void drawContents();
	std::string filter;

private:
	std::string mComponentName;
	std::string mError;
	uint64_t mLastRevision = 0;
	unsigned mEditingField = 0;
	std::shared_ptr<std::string> mTextDraft;
	std::weak_ptr<void> mScene;
#if USE_LUA || USE_IKIGAI_SCRIPT
	ScriptInspectorState mScriptInspector {};
#endif
	void drawObjectInfo(std::shared_ptr<ECS::Object> selectObject);
	void drawAddComponent(std::shared_ptr<ECS::Object> selectObject);
	void drawComponent(std::shared_ptr<ECS::Object> selectObject, UTILS::WeakPtr<ECS::ComponentBase> component, const std::string& compName,
		const std::string& typeIdName, const std::string& iconStr);
};
}
#endif
