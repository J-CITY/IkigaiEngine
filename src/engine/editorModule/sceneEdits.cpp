#include "sceneEdits.h"
#include "sceneEditPrimitives.h"
#ifdef USE_EDITOR
#include "coreModule/ecs/componentCatalog.h"
#include "coreModule/ecs/components/transform.h"
#include "prefabEditor.h"
#include "sceneModule/sceneObjectDescriptor.h"
#include <algorithm>
#include <optional>
#include <unordered_set>

namespace IKIGAI::EDITOR {
namespace {
	std::shared_ptr<ECS::Object> Find(SCENE_SYSTEM::Scene& scene, int id) {
		auto object = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
		if (!object || !object->isAlive()) {
			throw std::runtime_error("The edited object no longer exists");
		}
		return object;
	}
	template <typename T, typename Setter> void Change(ECS::Object& object, const char* label, T before, T after, Setter setter) {
		if (before == after || PREFABS::Locked(object)) {
			return;
		}
		auto apply = [id = object.getIDInt(), setter](
						 T value) { return [id, setter, value](SCENE_SYSTEM::Scene& scene) { std::invoke(setter, *Find(scene, id), value); }; };
		EditorRender::GlobalState.mCommandHistory.addCommand(std::make_unique<PREFABS::Command>(label, apply(after), apply(before)));
	}
}
void CheckEditable(const ECS::Object& object, const ECS::ComponentCatalog::Record* record) {
	if (!record) {
		throw std::runtime_error("Choose a registered component");
	}
	if (record->type == typeid(ECS::TransformComponent)) {
		throw std::runtime_error("Transform is required");
	}
	if (PREFABS::Member(object)) {
		throw std::runtime_error("Unpack the prefab to change its components");
	}
}
void SetSelection(std::vector<int> ids) {
	auto& state = EditorRender::GlobalState;
	auto& scene = PREFABS::Manager().getCurrentScene();
	std::unordered_set<int> seen;
	std::unordered_set<int> live;
	if (ids.size() > 1) {
		for (const auto& object : scene.getObjects()) {
			if (object->isAlive()) {
				live.insert(object->getIDInt());
			}
		}
	}
	std::erase_if(ids, [&](int id) {
		if (id <= 0 || !seen.insert(id).second) {
			return true;
		}
		if (!live.empty()) {
			return !live.contains(id);
		}
		auto object = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
		return !object || !object->isAlive();
	});
	state.mSelectObject = ids.empty() ? nullptr : Find(scene, ids.back());
	state.mSelectionAnchor = ids.empty() ? -1 : ids.back();
	state.mSelection = std::move(ids);
}

SceneSelection CaptureSceneSelection() {
	const auto& state = EditorRender::GlobalState;
	return { state.mSelection, state.mSelectionAnchor };
}
void SceneSelection::restore() const {
	SetSelection(ids);
	EditorRender::GlobalState.mSelectionAnchor = anchor;
}
void SyncSelection() {
	auto& state = EditorRender::GlobalState;
	auto& scene = PREFABS::Manager().getCurrentScene();
	if (!state.mSelectObject) {
		if (!state.mSelection.empty()) {
			SetSelection({});
		}
		return;
	}
	if (state.mSelection.empty() || state.mSelection.back() != state.mSelectObject->getIDInt()) {
		SetSelection({ state.mSelectObject->getIDInt() });
		return;
	}
	if (state.mSelection.size() == 1 && state.mSelectObject->isAlive() && scene.getObjectIndex(*state.mSelectObject)) {
		return;
	}
	const int anchor = state.mSelectionAnchor;
	SetSelection(state.mSelection);
	if (IsSelected(anchor)) {
		state.mSelectionAnchor = anchor;
	}
}

bool IsSelected(int id) {
	const auto& selected = EditorRender::GlobalState.mSelection;
	return std::ranges::find(selected, id) != selected.end();
}

void SelectObject(int id, bool toggle, bool extend, std::span<const int> visible) {
	auto& state = EditorRender::GlobalState;
	const int anchor = state.mSelectionAnchor;
	auto ids = state.mSelection;
	if (extend && !visible.empty()) {
		auto start = std::ranges::find(visible, anchor);
		auto end = std::ranges::find(visible, id);
		if (start != visible.end() && end != visible.end()) {
			if (!toggle) {
				ids.clear();
			}
			if (end < start) {
				std::swap(start, end);
			}
			ids.insert(ids.end(), start, end + 1);
			std::erase(ids, id);
			ids.push_back(id);
			SetSelection(std::move(ids));
			state.mSelectionAnchor = anchor;
			return;
		}
	}
	if (toggle && IsSelected(id)) {
		std::erase(ids, id);
	}
	else {
		if (!toggle && !extend) {
			ids.clear();
		}
		std::erase(ids, id);
		ids.push_back(id);
	}
	SetSelection(std::move(ids));
}

std::vector<std::shared_ptr<ECS::Object>> SelectionRoots() {
	auto& scene = PREFABS::Manager().getCurrentScene();
	const auto& ids = EditorRender::GlobalState.mSelection;
	const std::unordered_set<int> selected(ids.begin(), ids.end());
	std::vector<std::shared_ptr<ECS::Object>> roots;
	if (ids.size() == 1) {
		roots.push_back(EditorRender::GlobalState.mSelectObject);
		return roots;
	}
	if (ids.empty()) {
		return roots;
	}
	for (const auto& node : scene.getObjects()) {
		if (!selected.contains(node->getIDInt())) {
			continue;
		}
		auto parent = node->getParent();
		while (parent && !selected.contains(parent->getIDInt())) {
			parent = parent->getParent();
		}
		if (!parent) {
			roots.push_back(node);
		}
	}
	return roots;
}

namespace Doc = SCENE_SYSTEM::DOCUMENT;
RangeSnapshot CaptureRoots(SCENE_SYSTEM::Scene& scene, const std::vector<std::shared_ptr<ECS::Object>>& roots, bool deleting) {
	RangeSnapshot result;
	result.source = scene.lifetime;

	for (const auto& root : roots) {
		if (PREFABS::Locked(*root)) {
			throw std::runtime_error("Select the prefab root or unpack it first");
		}
		result.roots.push_back(root->getIDInt());
	}
	if (result.roots.empty()) {
		throw std::runtime_error("Select an object first");
	}
	// Scene serialization is parent-first. A shared ID set handles overlapping subtrees.
	result.members.insert(result.roots.begin(), result.roots.end());
	auto objects = scene.serializeObjects();
	for (auto& object : objects) {
		const int id = Doc::Id(object.at("Id"));
		if (!result.members.contains(id) && !result.members.contains(object.value("ParentId", -1))) {
			continue;
		}
		if (const auto* streaming = scene.streaming(); streaming && streaming->owns(*Find(scene, id))) {
			throw std::runtime_error("Streamed objects must be edited in their source prefab");
		}
		result.members.insert(id);
		result.document.objects.push_back(std::move(object));
	}
	if (deleting) {
		for (auto& object : objects) {
			if (object.is_null()) {
				continue;
			}
			Doc::References(object, [&](const auto& value, const char* field) {
				if (value != 0 && value != -1 && result.members.contains(Doc::Id(value))) {
					throw std::runtime_error("Cannot delete: " + object.at("Name").get<std::string>() + " refers to the selection via " + field);
				}
			});
		}
	}
	for (const auto& instance : scene.prefabInstances) {
		if (result.members.contains(Doc::Id(instance.entry.at("Id")))) {
			result.document.instances.push_back(instance);
		}
	}
	return result;
}
namespace {
	RangeSnapshot CaptureSelection(SCENE_SYSTEM::Scene& scene, bool deleting) {
		auto snapshot = CaptureRoots(scene, SelectionRoots(), deleting);
		snapshot.selected = EditorRender::GlobalState.mSelection;
		return snapshot;
	}
	std::optional<RangeSnapshot> clipboard;

	void InsertSnapshot(RangeSnapshot snapshot, const char* label) {
		auto& scene = PREFABS::Manager().getCurrentScene();
		auto& state = EditorRender::GlobalState;
		Doc::IdMap ids;
		// External IDs are meaningful only in the original scene. Remap rejects
		// unresolved references before any command can mutate the destination.
		if (snapshot.source.lock() == scene.lifetime) {
			for (const auto& object : scene.getObjects()) {
				ids.emplace(object->getIDInt(), object->getIDInt());
			}
		}
		for (const auto& object : snapshot.document.objects) {
			ids[Doc::Id(object.at("Id"))] = static_cast<int>(ECS::Entity::create().getUniqueId());
		}
		for (auto& object : snapshot.document.objects) {
			if (std::ranges::find(snapshot.roots, Doc::Id(object.at("Id"))) != snapshot.roots.end()) {
				object["Name"] = object.at("Name").get<std::string>() + " Copy";
			}
			const int parent = object.value("ParentId", -1);
			if (parent > 0 && !ids.contains(parent)) {
				throw std::runtime_error("The original parent is missing. Copy the parent with its children.");
			}
			Doc::Remap(object, ids);
		}
		for (auto& instance : snapshot.document.instances) {
			Doc::RemapInstance(instance, ids);
		}
		for (auto& id : snapshot.roots) {
			id = ids.at(id);
		}
		auto copies = std::move(snapshot.selected);
		for (auto& id : copies) {
			id = ids.at(id);
		}
		state.mCommandHistory.addCommand(std::make_unique<PREFABS::Command>(
			label,
			[document = std::move(snapshot.document), copies](auto& target) {
				target.appendDocument(document);
				SetSelection(copies);
			},
			[roots = std::move(snapshot.roots), previous = state.mSelection](auto& target) {
				for (int id : roots) {
					target.destroySubtree(id);
				}
				SetSelection(previous);
			}));
	}

}

void CopySelection() {
	clipboard = CaptureSelection(PREFABS::Manager().getCurrentScene(), false);
}

bool CanPasteSelection() {
	return clipboard.has_value();
}

void PasteSelection() {
	if (clipboard) {
		InsertSnapshot(*clipboard, "Paste selection");
	}
}

void DuplicateSelection() {
	InsertSnapshot(CaptureSelection(PREFABS::Manager().getCurrentScene(), false), "Duplicate selection");
}

std::vector<ObjectPosition> CapturePositions(SCENE_SYSTEM::Scene& scene, const RangeSnapshot& snapshot) {

	std::vector<ObjectPosition> positions;
	for (const auto& object : scene.getObjects()) {
		if (!snapshot.members.contains(object->getIDInt())) {
			continue;
		}
		int sibling = 0;
		if (auto parent = object->getParent()) {
			auto children = parent->getChildren();
			sibling = static_cast<int>(std::ranges::find(children, object) - children.begin());
		}
		positions.push_back({ object->getIDInt(), scene.getObjectIndex(*object).value(), sibling });
	}
	return positions;
}
void DeleteSelection() {
	auto& scene = PREFABS::Manager().getCurrentScene();
	auto snapshot = CaptureSelection(scene, true);
	auto positions = CapturePositions(scene, snapshot);
	auto& state = EditorRender::GlobalState;
	state.mCommandHistory.addCommand(std::make_unique<PREFABS::Command>(
		"Delete selection",
		[roots = std::move(snapshot.roots)](auto& target) {
			for (int id : roots) {
				target.destroySubtree(id);
			}
			SetSelection({});
		},
		[document = std::move(snapshot.document), positions = std::move(positions), previous = state.mSelection](auto& target) {
			target.appendDocument(document);
			for (const auto& pos : positions) {
				target.restoreObjectPosition(pos.id, pos.index, pos.sibling);
			}
			SetSelection(previous);
		}));
}

void SetSelectionFlag(bool activeFlag, bool value) {
	auto& state = EditorRender::GlobalState;
	auto& scene = PREFABS::Manager().getCurrentScene();
	std::vector<int> changed;
	for (int id : state.mSelection) {
		auto object = Find(scene, id);
		if (PREFABS::Locked(*object)) {
			throw std::runtime_error("Selection contains a locked object");
		}
		if ((activeFlag ? object->getIsSelfActive() : object->getIsSelfVisible()) != value) {
			changed.push_back(id);
		}
	}
	if (changed.empty()) {
		return;
	}
	auto apply = [changed, activeFlag](bool enabled) {
		return [changed, activeFlag, enabled](auto& target) {
			for (int id : changed) {
				auto object = Find(target, id);
				if (activeFlag) {
					object->setActive(enabled);
				}
				else {
					object->setVisible(enabled);
				}
			}
		};
	};
	state.mCommandHistory.addCommand(
		std::make_unique<PREFABS::Command>(activeFlag ? "Selection activity" : "Selection visibility", apply(value), apply(!value)));
}

void RenameObject(ECS::Object& object, std::string name) {
	Change(object, "Rename object", object.getName(), name, &ECS::Object::setName);
}
void SetObjectTag(ECS::Object& object, std::string tag) {
	Change(object, "Change tag", object.getTag(), tag, &ECS::Object::setTag);
}
void SetObjectActive(ECS::Object& object, bool active) {
	Change(object, "Change active", object.getIsSelfActive(), active, &ECS::Object::setActive);
}
void SetObjectVisible(ECS::Object& object, bool visible) {
	Change(object, "Change visibility", object.getIsSelfVisible(), visible, &ECS::Object::setVisible);
}

std::shared_ptr<ECS::Object> InsertObjectAt(SCENE_SYSTEM::Scene& scene, const std::shared_ptr<ECS::Object>& parent, int sibling,
	const std::string& name, const std::shared_ptr<ECS::Object>& reference, bool after, const ECS::ComponentCatalog::Record* script) {
	if (parent && PREFABS::Member(*parent)) {
		throw std::runtime_error("Cannot insert into a prefab");
	}
	auto object = reference ? (after ? scene.createObjectAfter(reference->getID(), name) : scene.createObjectBefore(reference->getID(), name))
		: script			? scene.createObject(name, "SceneScript")
							: scene.createObject(name);
	try {
		if (script) {
			script->create(*object);
		}
		if (parent) {
			object->setParentInPos(parent, sibling);
		}
	} catch (...) {
		scene.destroySubtree(object->getIDInt());
		throw;
	}
	return object;
}
static void InsertSceneObject(InsertObject placement, int anchor, const ECS::ComponentCatalog::Record* script) {
	auto& scene = PREFABS::Manager().getCurrentScene();
	auto reference = placement == InsertObject::Root ? nullptr : Find(scene, anchor);
	auto parent = placement == InsertObject::Child ? reference : reference ? reference->getParent() : nullptr;
	int sibling = 0;
	if (parent) {
		auto children = parent->getChildren();
		sibling = static_cast<int>(std::find(children.begin(), children.end(), reference) - children.begin());
		if (placement == InsertObject::After) {
			++sibling;
		}
	}
	auto object = InsertObjectAt(scene, parent, sibling, script ? "Scene Script" : "New Object",
		placement == InsertObject::Child ? nullptr : reference, placement == InsertObject::After, script);
	const int id = object->getIDInt();
	const auto index = scene.getObjectIndex(*object).value();
	auto& state = EditorRender::GlobalState;
	SCENE_SYSTEM::DOCUMENT::Expanded snapshot;
	snapshot.objects.push_back(SCENE_SYSTEM::WriteSceneObject(*object));
	SetSelection({ id });
	state.mCommandHistory.recordApplied(std::make_unique<PREFABS::Command>(
		script ? "Create scene script" : "Create object",
		[snapshot = std::move(snapshot), id, index, sibling](auto& target) {
			target.appendDocument(snapshot);
			SetSelection({ id });
			target.restoreObjectPosition(id, index, sibling);
		},
		[id](auto& target) {
			target.destroySubtree(id);
			SetSelection({});
		}));
}

void CreateSceneObject(InsertObject placement, int anchor) {
	InsertSceneObject(placement, anchor, nullptr);
}

void CreateSceneScript(std::string_view componentName) {
	const auto& manager = PREFABS::Manager();
	const auto* script = ECS::ComponentCatalog::instance().findByName(componentName);
	if (!script || (componentName != "IkigaiScriptComponent" && componentName != "ScriptComponent")) {
		throw std::invalid_argument("Select an enabled script language.");
	}
	if (!manager.isAuthoring() || manager.isEditingLocked() || !manager.hasCurrentScene()) {
		throw std::runtime_error("Open an editable scene first.");
	}
	InsertSceneObject(InsertObject::Root, -1, script);
}

void AddSceneComponent(ECS::Object& object, const std::string& name) {
	const auto* record = ECS::ComponentCatalog::instance().findByName(name);
	CheckEditable(object, record);
	if (record->resolve(object)) {
		throw std::runtime_error("Object already has " + name);
	}
	const int id = object.getIDInt();
	EditorRender::GlobalState.mCommandHistory.addCommand(std::make_unique<PREFABS::Command>(
		"Add " + name, [id, record](auto& scene) { record->create(*Find(scene, id)); },
		[id, record](auto& scene) { record->remove(*Find(scene, id)); }));
}

void RemoveSceneComponent(ECS::Object& object, std::type_index type) {
	const auto* record = ECS::ComponentCatalog::instance().findByType(type);
	CheckEditable(object, record);
	auto component = record->resolve(object);
	if (!component) {
		throw std::runtime_error("Component no longer exists");
	}
	auto descriptor = record->read(record->write(*component));
	const int id = object.getIDInt();
	EditorRender::GlobalState.mCommandHistory.addCommand(std::make_unique<PREFABS::Command>(
		"Remove " + record->name, [id, record](auto& scene) { record->remove(*Find(scene, id)); },
		[id, record, descriptor](auto& scene) { record->apply(*Find(scene, id), *descriptor); }));
}
}
#endif
