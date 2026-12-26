#pragma once
#include "editorApi.h"
namespace IKIGAI::ECS {
class Object;
}
namespace IKIGAI::EDITOR {
struct LightEdit {
	std::shared_ptr<ECS::Object> object {};
	float before = 0.0f;
	float value = 0.0f;
};
std::optional<EditorError> applyLightEdits(SCENE_SYSTEM::SceneManager& manager, CommandHistory& history, std::span<const LightEdit> edits,
	const EditorOwner& owner, const std::string& entryId);

WriteAccess lightWriteAccess(SCENE_SYSTEM::SceneManager& manager, const ECS::Object& object);
std::optional<EditorError> changeIntensity(SCENE_SYSTEM::SceneManager& manager, CommandHistory& history, const std::shared_ptr<ECS::Object>& object,
	float before, float value, bool continueGesture);
}
