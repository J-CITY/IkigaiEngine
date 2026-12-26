#pragma once
#include "../commandHistory.h"
#include "coreModule/ecs/components/pointLight.h"
#include "ecsModule/world.h"
#include "editorApi.h"
#include <functional>

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::EDITOR {
class RemoteCommand : public ICommand {
protected:
	EditorOwner mOwner {};
	std::string mEntryId {};
	RemoteCommand(EditorOwner owner, std::string entryId);

public:
	bool ownedBy(const EditorOwner& owner) const;
	const std::string& entryId() const;
};
// Only a verified history restoration can rebind a command to a recreated instance.
// External objectRef and propertyRef tokens keep their original generations.
struct SceneBinding {
	std::weak_ptr<ECS::Object> object {};
	ECS::ComponentHandle<ECS::PointLight> light {};
};
using BoundObject = std::shared_ptr<SceneBinding>;
using ObjectPtr = std::shared_ptr<ECS::Object>;
using RememberObject = std::function<std::string(const ObjectPtr&)>;
class SceneCommands {
	struct Preview;
	std::shared_ptr<Preview> mPreview {};

public:
	EditorResult apply(SCENE_SYSTEM::SceneManager& manager, CommandHistory& history, const EditorOwner& owner, const SceneEdit& edit,
		const ObjectPtr& target, const RememberObject& remember, const std::string& previewId);
};
LocalTransform snapshotTransform(const ECS::Object& object);
std::optional<EditorError> stepEditorHistory(
	CommandHistory& history, HistoryDirection direction, const EditorOwner& owner, const std::string& entryId);
}
