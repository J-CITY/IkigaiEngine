#include "treeWindow.h"
#include "prefabEditor.h"
#include "sceneEdits.h"
#ifdef USE_EDITOR
#include <string>

#include "IconsFontAwesome5.h"
#include "coreModule/core/core.h"
#include "coreModule/ecs/object.h"
#include "editorRender.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"
#include "sceneModule/scene.h"
#include "sceneModule/sceneManager.h"
#include "streamingGridEditor.h"
#include "utilsModule/stringUtils.h"

using namespace IKIGAI::EDITOR;

std::set<IKIGAI::ECS::Object::Id::ID> searchedObjectsIds;

std::shared_ptr<IKIGAI::ECS::Object> recursiveDraw(
	IKIGAI::SCENE_SYSTEM::Scene& activeScene, std::shared_ptr<IKIGAI::ECS::Object> parentEntity, std::vector<int>& visible) {
	std::shared_ptr<IKIGAI::ECS::Object> selectedNode;
	static std::optional<IKIGAI::ECS::Object::Id::ID> editNodeId;
	static std::string editBuffer;
	static std::weak_ptr<void> editingScene;
	if (editingScene.lock() != activeScene.lifetime) {
		editNodeId.reset();
		editingScene = activeScene.lifetime;
	}

	std::span<const std::shared_ptr<IKIGAI::ECS::Object>> nodeList;
	if (parentEntity) {
		nodeList = parentEntity->getChildren();
	}
	else {
		nodeList = activeScene.getObjects();
	}

	unsigned i = 0u;
	for (auto node : nodeList) {
		if (!parentEntity && node->getParent()) {
			continue;
		}
		visible.push_back(node->getIDInt());
		ImGui::PushID(node->getIDInt());
		ImGuiTreeNodeFlags nodeFlags = ImGuiTreeNodeFlags_OpenOnArrow;
		if (IsSelected(node->getIDInt())) {
			nodeFlags |= ImGuiTreeNodeFlags_Selected;
		}

		bool isParent = node->getChildren().size();

		if (!isParent) {
			nodeFlags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
		}
		else {
			nodeFlags |= ImGuiTreeNodeFlags_DefaultOpen;
		}
		const auto name = node->getName()
			+ (PREFABS::Streamed(*node)							 ? " [Streamed]"
					: activeScene.isPrefabRoot(node->getIDInt()) ? " [Prefab]"
																 : "");
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 0.0f, 0.0f });

		ImGui::BeginDisabled(PREFABS::Locked(*node));
		bool isActive = node->getIsSelfActive();
		if (ImGui::Checkbox("##active", &isActive)) {
			SetObjectActive(*node, isActive);
		}
		ImGui::SameLine();

		// Visible button
		if (ImGui::Button(node->getIsSelfVisible() ? ICON_FA_EYE : ICON_FA_EYE_SLASH)) {
			SetObjectVisible(*node, !node->getIsSelfVisible());
		}
		ImGui::SameLine();
		ImGui::EndDisabled();

		bool inSearch = searchedObjectsIds.contains(node->getID().getUniqueId());
		if (inSearch) {
			ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 0, 0, 255));
		}

		bool isEditing = !PREFABS::Locked(*node) && editNodeId && *editNodeId == node->getID().getUniqueId();
		bool nodeIsOpen = false;

		if (isEditing) {
			nodeIsOpen = ImGui::TreeNodeBehavior(static_cast<int>(node->getID().getUniqueId()), nodeFlags, "###hiddenNodeName");
			ImGui::SameLine();
			ImGui::PushItemWidth(-1);
			if (ImGui::InputText("##rename", &editBuffer, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
				RenameObject(*node, editBuffer);
				editNodeId.reset();
			}
			ImGui::PopItemWidth();
			if (!ImGui::IsItemHovered() && ImGui::IsMouseClicked(0)) {
				editNodeId.reset();
			}
		}
		else {
			nodeIsOpen = ImGui::TreeNodeBehavior(static_cast<int>(node->getID().getUniqueId()), nodeFlags, name.c_str());
			// Capture the row before popup/drag widgets replace its hover state.
			if (ImGui::IsItemClicked()) {
				selectedNode = node;
			}
			if (!PREFABS::Locked(*node) && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
				editNodeId = node->getID().getUniqueId();
				editBuffer = node->getName();
			}
		}

		if (inSearch) {
			ImGui::PopStyleColor();
		}

		ImGui::PopStyleVar();

		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2 { 5.0f, 5.0f });
		if (ImGui::BeginPopupContextItem("__SCENE_TREE_CONTEXTMENU__")) {
			ImGui::BeginDisabled(PREFABS::Member(*node));
			if (ImGui::MenuItem("Create new child")) {
				PREFABS::deferred = [id = node->getIDInt()] { CreateSceneObject(InsertObject::Child, id); };
			}
			ImGui::EndDisabled();
			ImGui::BeginDisabled(PREFABS::Locked(*node));
			if (ImGui::MenuItem("Create new before")) {
				PREFABS::deferred = [id = node->getIDInt()] { CreateSceneObject(InsertObject::Before, id); };
			}
			if (ImGui::MenuItem("Create new after")) {
				PREFABS::deferred = [id = node->getIDInt()] { CreateSceneObject(InsertObject::After, id); };
			}
			const bool group = IsSelected(node->getIDInt()) && EditorRender::GlobalState.mSelection.size() > 1;
			const auto action = [id = node->getIDInt(), group](const char* label, const char* shortcut, void (*execute)()) {
				if (ImGui::MenuItem(label, shortcut)) {
					PREFABS::deferred = [id, group, execute] {
						if (!group) {
							SetSelection({ id });
						}
						execute();
					};
				}
			};
			action(group ? "Copy selection" : "Copy", "Ctrl+C", CopySelection);
			if (ImGui::MenuItem("Paste", "Ctrl+V", false, CanPasteSelection())) {
				PREFABS::deferred = PasteSelection;
			}
			action(group ? "Duplicate selection" : "Duplicate", "Ctrl+D", DuplicateSelection);
			action(group ? "Delete selection" : "Delete", "Del", DeleteSelection);
			ImGui::EndDisabled();
			ImGui::Separator();
			if (!PREFABS::Member(*node) && ImGui::MenuItem("Create Prefab...")) {
				PREFABS::Open(PREFABS::DialogMode::Create, node->getIDInt());
			}
			if (activeScene.isPrefabRoot(node->getIDInt()) && ImGui::MenuItem("Create Prefab Variant...")) {
				PREFABS::Open(PREFABS::DialogMode::Variant, node->getIDInt());
			}
			if (!PREFABS::Member(*node) && ImGui::MenuItem("Instantiate Prefab...")) {
				PREFABS::Open(PREFABS::DialogMode::Instantiate, node->getIDInt());
			}
			if (activeScene.isPrefabRoot(node->getIDInt()) && ImGui::MenuItem("Unpack Prefab")) {
				const int id = node->getIDInt();
				PREFABS::deferred = [id] { PREFABS::Unpack(id); };
			}

			ImGui::EndPopup();
		}
		ImGui::PopStyleVar();

		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2 { 10.0f, 10.0f });
		if (!PREFABS::Locked(*node) && ImGui::BeginDragDropSource()) {
			const int id = node->getIDInt();
			ImGui::SetDragDropPayload("__SCENE_NODE_DRAG_TREE_WIN__", &id, sizeof(id));
			ImGui::TextUnformatted(name.c_str());
			ImGui::EndDragDropSource();
		}
		ImGui::PopStyleVar();

		if (ImGui::BeginDragDropTarget()) {
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("__SCENE_NODE_DRAG_TREE_WIN__")) {
				auto other = activeScene.findObjectByID(IKIGAI::ECS::Entity(IKIGAI::ECS::Entity::ID(*static_cast<const int*>(payload->Data))));
				if (other && node != other && !PREFABS::Member(*node) && !PREFABS::Locked(*other)) {
					bool cycle = false;
					for (auto p = node; p; p = p->getParent()) {
						if (p == other) {
							cycle = true;
						}
					}
					if (!cycle) {
						PREFABS::deferred = [other, node] { PREFABS::Move(other->getIDInt(), node->getIDInt()); };
					}
				}
			}
			if (const auto* payload = ImGui::AcceptDragDropPayload("DND_PREFAB_PATH")) {
				if (!PREFABS::Member(*node)) {
					const std::string path(static_cast<const char*>(payload->Data));
					const int parent = node->getIDInt();
					PREFABS::deferred = [path, parent] { PREFABS::Instantiate(path, parent); };
				}
			}
			ImGui::EndDragDropTarget();
		}

		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 0.0f, 0.0f });
		ImGui::InvisibleButton("__NODE_ORDER_SE_TREE_WINT__", { -1, 5 });
		ImGui::PopStyleVar();

		if (ImGui::BeginDragDropTarget()) {
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("__SCENE_NODE_DRAG_TREE_WIN__")) {
				auto other = activeScene.findObjectByID(IKIGAI::ECS::Entity(IKIGAI::ECS::Entity::ID(*static_cast<const int*>(payload->Data))));
				if (other && node != other && node->getParent() && !PREFABS::Member(*node->getParent()) && !PREFABS::Locked(*other)) {
					auto parent = node->getParent();
					bool cycle = false;
					for (auto p = parent; p; p = p->getParent()) {
						if (p == other) {
							cycle = true;
						}
					}
					if (!cycle) {
						PREFABS::deferred = [other, parent, i] { PREFABS::Move(other->getIDInt(), parent->getIDInt(), i + 1); };
					}
				}
			}
			ImGui::EndDragDropTarget();
		}

		if (isParent && nodeIsOpen) {
			auto childClickedEntity = recursiveDraw(activeScene, node, visible);
			if (!selectedNode) {
				selectedNode = childClickedEntity;
			}
			ImGui::TreePop();
		}
		i++;
		ImGui::PopID();
	}
	return selectedNode;
}

void TreeWindow::createRoot() {
	PREFABS::Try([] { CreateSceneObject(InsertObject::Root); });
}

void TreeWindow::draw() {
	if (ImGui::Begin("Scene Hierarchy###json-view/scene_hierarchy", &mIsOpen)) {
		if (ImGui::Button("New Object")) {
			createRoot();
		}
		ImGui::InputText("Search", &query);
		drawContents();
	}
	ImGui::End();
}

void TreeWindow::drawContents() {
	auto& manager = PREFABS::Manager();
	if (!manager.hasCurrentScene()) {
		return;
	}
	auto& scene = manager.getCurrentScene();
	const char* searchTypes[] = { "Name", "ID", "Tag", "Component" };
	ImGui::SetNextItemWidth(110);
	bool searchChanged = ImGui::Combo("##searchType", &mSearchType, searchTypes, IM_ARRAYSIZE(searchTypes));
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_SYNC)) {
		searchChanged = true;
	}
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_TIMES)) {
		query.clear();
	}
#if USE_IKIGAI_SCRIPT || USE_LUA
	ImGui::SameLine();
	if (ImGui::Button("+ Scene Script")) {
		ImGui::OpenPopup("Scene script type");
	}
	ImGui::SetItemTooltip("Create a root object tagged SceneScript. Assign the script in the inspector.");
	if (ImGui::BeginPopup("Scene script type")) {
#if USE_IKIGAI_SCRIPT
		if (ImGui::MenuItem("IkigaiScript / Visual Script")) {
			PREFABS::Try([] { CreateSceneScript("IkigaiScriptComponent"); });
		}
#endif
#if USE_LUA
		if (ImGui::MenuItem("Lua")) {
			PREFABS::Try([] { CreateSceneScript("ScriptComponent"); });
		}
#endif
		ImGui::EndPopup();
	}
#endif
	const auto revision = EditorRender::GlobalState.mCommandHistory.revision();
	searchChanged |= query != mPreviousQuery || mLifetime.lock() != scene.lifetime || revision != mSearchRevision;
	mSearchRevision = revision;
	mPreviousQuery = query;
	mLifetime = scene.lifetime;
	if (searchChanged) {
		searchedObjectsIds.clear();
		if (!query.empty()) {
			for (auto obj : scene.getObjects()) {
				ImGui::TreeNodeSetOpen(static_cast<int>(obj->getID().getUniqueId()), false);
			}
			const auto lowerSearch = IKIGAI::UTILS::ToLower(query);
			for (auto obj : scene.getObjects()) {
				bool found = false;
				if (mSearchType == 0) {
					found = IKIGAI::UTILS::ToLower(obj->getName()).find(lowerSearch) != std::string::npos;
				}
				else if (mSearchType == 1) {
					found = std::to_string(obj->getIDInt()).find(lowerSearch) != std::string::npos;
				}
				else if (mSearchType == 2) {
					found = IKIGAI::UTILS::ToLower(obj->getTag()).find(lowerSearch) != std::string::npos;
				}
				else if (mSearchType == 3) {
					for (const auto& [typeIndex, compWeak] : obj->getComponents()) {
						if (auto comp = compWeak.get()) {
							if (IKIGAI::UTILS::ToLower(comp->getName()).find(lowerSearch) != std::string::npos) {
								found = true;
								break;
							}
						}
					}
				}

				if (found) {
					searchedObjectsIds.insert(obj->getID().getUniqueId());
					auto expandAll = [](auto& self, std::shared_ptr<IKIGAI::ECS::Object> obj) -> void {
						ImGui::TreeNodeSetOpen(static_cast<int>(obj->getID().getUniqueId()), true);
						if (obj->getParent()) {
							self(self, obj->getParent());
						}
					};
					if (obj->getParent()) {
						expandAll(expandAll, obj->getParent());
					}
				}
			}
		}
	}

	if (!EditorRender::GlobalState.mSelection.empty()) {
		ImGui::TextDisabled("%zu selected", EditorRender::GlobalState.mSelection.size());
		ImGui::SameLine();
		if (ImGui::SmallButton("Copy")) {
			PREFABS::Try(CopySelection);
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Duplicate")) {
			PREFABS::Try(DuplicateSelection);
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Clear")) {
			SetSelection({});
		}
	}
	if (CanPasteSelection()) {
		if (ImGui::SmallButton("Paste")) {
			PREFABS::Try(PasteSelection);
		}
		ImGui::SetItemTooltip("Paste objects  Ctrl+V");
	}
	ImGui::TextDisabled("Ctrl + click to toggle, Shift + click for range");
	if (ImGui::Button("Instantiate Prefab...")) {
		PREFABS::Open(PREFABS::DialogMode::Instantiate);
	}
	DrawStreamingGridEditor(manager);
	std::vector<int> visible;
	auto clicked = recursiveDraw(scene, nullptr, visible);
	ImGui::Selectable("Drop here to move to root", false, 0, ImVec2(0, 32));
	if (ImGui::BeginDragDropTarget()) {
		if (const auto* payload = ImGui::AcceptDragDropPayload("__SCENE_NODE_DRAG_TREE_WIN__")) {
			const int id = *static_cast<const int*>(payload->Data);
			auto object = scene.findObjectByID(IKIGAI::ECS::Entity(IKIGAI::ECS::Entity::ID(id)));
			if (object && object->getParent() && !PREFABS::Locked(*object)) {
				PREFABS::deferred = [id] { PREFABS::Move(id, -1); };
			}
		}
		if (const auto* payload = ImGui::AcceptDragDropPayload("DND_PREFAB_PATH")) {
			const std::string path(static_cast<const char*>(payload->Data));
			PREFABS::deferred = [path] { PREFABS::Instantiate(path); };
		}
		ImGui::EndDragDropTarget();
	}
	PREFABS::Draw();
	if (clicked && clicked->isAlive()) {
		SelectObject(clicked->getIDInt(), ImGui::GetIO().KeyCtrl, ImGui::GetIO().KeyShift, visible);
	}
	else if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::GetIO().KeyCtrl && !ImGui::GetIO().WantTextInput
		&& ImGui::IsKeyPressed(ImGuiKey_A, false)) {
		SetSelection(std::move(visible));
	}
}
#endif
