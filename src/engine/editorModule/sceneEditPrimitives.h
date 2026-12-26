#pragma once
#include "coreModule/ecs/componentCatalog.h"
#include "sceneModule/scene.h"
namespace IKIGAI::EDITOR {
struct SceneSelection {
	std::vector<int> ids {};
	int anchor = -1;
	void restore() const;
};
SceneSelection CaptureSceneSelection();
struct RangeSnapshot {
	SCENE_SYSTEM::DOCUMENT::Expanded document {};
	std::vector<int> roots {};
	std::unordered_set<int> members {};
	std::weak_ptr<void> source {};
	std::vector<int> selected {};
};
struct ObjectPosition {
	int id = 0;
	std::size_t index = 0;
	int sibling = 0;
	bool operator==(const ObjectPosition&) const = default;
};
RangeSnapshot CaptureRoots(SCENE_SYSTEM::Scene& scene, const std::vector<std::shared_ptr<ECS::Object>>& roots, bool deleting);
std::vector<ObjectPosition> CapturePositions(SCENE_SYSTEM::Scene& scene, const RangeSnapshot& snapshot);
void CheckEditable(const ECS::Object& object, const ECS::ComponentCatalog::Record* record);
std::shared_ptr<ECS::Object> InsertObjectAt(SCENE_SYSTEM::Scene& scene, const std::shared_ptr<ECS::Object>& parent, int sibling,
	const std::string& name, const std::shared_ptr<ECS::Object>& reference = {}, bool after = false,
	const ECS::ComponentCatalog::Record* script = nullptr);
}
