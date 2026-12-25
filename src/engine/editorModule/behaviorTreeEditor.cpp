#include "behaviorTreeEditor.h"
#if defined(USE_EDITOR) && USE_AI
#include "aiModule/behaviorTree/behaviorTree.h"
#include "coreModule/ecs/components/behaviorTreeComponent.h"
#include "coreModule/ecs/object.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/blackboardManager.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/sceneManager.h"
#include "utilsModule/stringUtils.h"
#if USE_JSON_VIEWS && !defined(OCULUS)
#include "imguiViewsModule/viewHost.h"
#endif
#include <algorithm>
#include <map>
#include <stdexcept>
#include <string_view>

namespace IKIGAI::EDITOR {
namespace {
	using Json = ResourceDocument::Json;
	constexpr auto viewPath = "/ui/windows/behavior-tree-editor.json";
	constexpr auto windowTitle = "Behavior Tree Editor###json-view/behavior_tree_editor";
	constexpr auto extension = ".btree";
	std::string treePath(const std::string& path) {
		auto result = RESOURCES::FileSystem::normalizePath(path);
		if (!UTILS::ToLower(result).ends_with(extension)) {
			throw std::invalid_argument("Expected a .btree asset path");
		}
		return result;
	}
	SCENE_SYSTEM::SceneManager* sceneManager() {
		if (!RESOURCES::ServiceManager::Check<SCENE_SYSTEM::SceneManager>()) {
			return nullptr;
		}
		return &RESOURCES::ServiceManager::Get<SCENE_SYSTEM::SceneManager>();
	}
	bool playing() {
		const auto* manager = sceneManager();
		return manager && manager->isPlaying();
	}
	const Json& array(const Json& object, const char* key) {
		static const Json empty = Json::array();
		auto it = object.find(key);
		return it != object.end() && it->is_array() ? *it : empty;
	}
	std::string string(const Json& object, const char* key) {
		auto it = object.find(key);
		return it != object.end() && it->is_string() ? it->get<std::string>() : std::string {};
	}
	std::string id(const Json& node) {
		return string(node, "Id");
	}
	std::string type(const Json& node) {
		return string(node, "Type");
	}
	bool composite(const Json& node) {
		const auto name = type(node);
		return name == "Sequence" || name == "Selector" || name == "Parallel";
	}
	std::shared_ptr<const AI::BehaviorTreeDefinition> compile(const Json& source, const std::string& path) {
		const auto descriptor = AI::readDescriptor<AI::BehaviorTreeDescriptor>(source);
		auto schema = RESOURCES::BlackboardLoader::compileFile(descriptor.Blackboard);
		return AI::BehaviorTreeDefinition::compile(source, std::move(schema), AI::BehaviorRegistry::defaults(), path);
	}
	std::string actorLabel(const ECS::Object& object) {
		return object.getName() + " [" + std::to_string(object.getIDInt()) + "]";
	}
	bool matchingSnapshot(const Json& snapshot, const std::string& path) {
		if (path.empty() || string(snapshot, "Resource").empty()) {
			return false;
		}
		try {
			return treePath(string(snapshot, "Resource")) == path;
		} catch (const std::exception&) {
			return false;
		}
	}
}

bool BehaviorTreeEditor::editable() const {
	return !playing() && !busy() && !mDocument.empty();
}
bool BehaviorTreeEditor::visible() const {
	return mVisible;
}
bool BehaviorTreeEditor::focused() const {
	return mVisible && resourceWindowFocused(windowTitle);
}
std::string BehaviorTreeEditor::title() const {
	return mDocument.empty() ? "Open a .btree asset" : mDocument.path() + (mDocument.dirty() ? " *" : "");
}
void BehaviorTreeEditor::setVisible(bool value) {
	[[maybe_unused]] const bool wasVisible = mVisible;
	if (!value && mVisible && !playing()) {
		requestReplace([this] {
			mVisible = false;
			mDocument = {};
			mSelected.reset();
			mLinkParent.reset();
			mGraph.reset();
			mGraphPositions.clear();
			mError.clear();
			mStatus.clear();
#if USE_JSON_VIEWS && !defined(OCULUS)
			if (mHost) {
				if (auto it = mHost->store.windows.find(viewPath); it != mHost->store.windows.end() && it->second.instance) {
					it->second.instance->open = false;
				}
			}
#endif
		});
	}
	else {
		mVisible = value;
	}
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (mHost) {
		if (value && !wasVisible) {
			mHost->open(viewPath);
		}
		else if (auto it = mHost->store.windows.find(viewPath); it != mHost->store.windows.end() && it->second.instance) {
			it->second.instance->open = mVisible;
		}
	}
#endif
}
void BehaviorTreeEditor::load(const std::string& path) {
	auto bytes = ResourceDocument::read(path);
	auto source = Json::parse(bytes);
	if (!source.is_object()) {
		throw std::invalid_argument("Expected a Behavior Tree object");
	}
	mDocument.reset(path, std::move(source), std::move(bytes));
	mPath = path;
	mSelected.reset();
	mLinkParent.reset();
	mGraph.reset();
	mGraphPositions.clear();
	mStatus = "Opened " + path;
	validate();
}
void BehaviorTreeEditor::open(std::string path) {
	setVisible(true);
	if (busy()) {
		return;
	}
	run([&] {
		const auto target = treePath(path);
		if (target == mDocument.path()) {
			return;
		}
		if (playing() && mDocument.dirty()) {
			throw std::runtime_error("Stop Play before replacing the edited document.");
		}
		requestReplace([this, target] { load(target); });
	});
}
void BehaviorTreeEditor::reload() {
	if (!editable() || mDocument.path().empty()) {
		return;
	}
	requestReplace([this] { load(mDocument.path()); });
}
void BehaviorTreeEditor::validate() {
	mError.clear();
	if (!mDocument.empty()) {
		try {
			compile(mDocument.current(), mDocument.path());
		} catch (const std::exception& error) {
			mError = error.what();
		}
	}
}
void BehaviorTreeEditor::record(Json next) {
	editDocument(std::move(next));
}
bool BehaviorTreeEditor::editDocument(ResourceDocument::Json next) {
	if (!editable() || !next.is_object()) {
		return false;
	}
	const auto count = array(next, "Nodes").size();
	if (mSelected && *mSelected >= count) {
		mSelected.reset();
	}
	if (mLinkParent && *mLinkParent >= count) {
		mLinkParent.reset();
	}
	mDocument.record(std::move(next));
	validate();
	return true;
}
const std::string& BehaviorTreeEditor::validationError() const {
	return mError;
}
void BehaviorTreeEditor::dispatch(ResourceAction action) {
	if (editable()) {
		ResourceEditor::dispatch(action);
	}
}
void BehaviorTreeEditor::save(const std::string& path, SaveMode mode) {
	if (playing()) {
		throw std::runtime_error("Stop Play before saving a Behavior Tree.");
	}
	const auto target = treePath(path);
	if (mode == SaveMode::Copy && target == mDocument.path()) {
		throw std::invalid_argument("Choose a new path for Save As.");
	}
	const auto& source = mDocument.current();
	validate();
	if (!mError.empty()) {
		throw std::runtime_error(mError);
	}
	mDocument.write(target, source.dump(2), source);
	mStatus = "Saving...";
}
void BehaviorTreeEditor::restored() {
	mSelected.reset();
	mLinkParent.reset();
	mGraph.selectNode({});
	validate();
	mStatus.clear();
}
void BehaviorTreeEditor::saved() {
	mPath = mDocument.path();
}
std::string BehaviorTreeEditor::suggestedPath() const {
	return mDocument.path().substr(0, mDocument.path().size() - std::string_view(extension).size()) + "-copy.btree";
}

void BehaviorTreeEditor::appendChild(size_t parent, const std::string& child) {
	if (!editable() || child.empty()) {
		return;
	}
	auto next = mDocument.current();
	auto& node = next.at("Nodes").at(parent);
	if (!composite(node)) {
		return;
	}
	if (!node.contains("Children")) {
		node["Children"] = Json::array();
	}
	if (node.at("Children").is_array()) {
		node.at("Children").push_back(child);
		record(std::move(next));
	}
}

void BehaviorTreeEditor::deleteNode(size_t index) {
	if (!editable()) {
		return;
	}
	auto next = mDocument.current();
	auto& nodes = next.at("Nodes");
	const auto nodeId = id(nodes.at(index));
	nodes.erase(index);
	// Delete references only when this is the last node with that ID.
	if (std::ranges::none_of(nodes, [&](const auto& other) { return id(other) == nodeId; })) {
		for (auto& parent : nodes) {
			if (parent.contains("Children") && parent.at("Children").is_array()) {
				auto& children = parent.at("Children");
				for (size_t i = children.size(); i > 0; --i) {
					if (children[i - 1] == nodeId) {
						children.erase(i - 1);
					}
				}
			}
		}
		if (string(next, "Root") == nodeId) {
			next["Root"] = "";
		}
	}
	mSelected.reset();
	mLinkParent.reset();
	mGraph.selectNode({});
	record(std::move(next));
}

void BehaviorTreeEditor::drawCanvas() {
	if (mDocument.empty()) {
		return;
	}
	const auto& source = mDocument.current();
	const auto& nodes = array(source, "Nodes");
	const bool canEdit = editable();
	if (!canEdit) {
		mLinkParent.reset();
	}
	if (nodes.empty()) {
		ImGui::TextUnformatted("No nodes. Edit the document JSON to repair its structure.");
		return;
	}
	if (mLinkParent) {
		ImGui::TextUnformatted("Select a child node to append to the parent.");
		ImGui::SameLine();
		if (ImGui::SmallButton("Cancel link")) {
			mLinkParent.reset();
		}
	}
	else {
		ImGui::TextUnformatted("Drag Add child to a node input, or select a node to inspect.");
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Fit")) {
		mGraph.fitContent();
	}

	// Traverse each node once when assigning depths, including in invalid cyclic drafts.
	std::map<std::string, size_t> assetIndices;
	for (size_t i = 0; i < nodes.size(); ++i) {
		if (const auto nodeId = id(nodes[i]); !nodeId.empty()) {
			assetIndices.try_emplace(nodeId, i);
		}
	}
	std::vector<int> depths(nodes.size(), -1);
	std::vector<size_t> placement;
	placement.reserve(nodes.size());
	const auto rootId = string(source, "Root");
	const auto visit = [&](size_t start) {
		depths[start] = 0;
		size_t next = placement.size();
		placement.push_back(start);
		while (next < placement.size()) {
			const auto parent = placement[next++];
			for (const auto& child : array(nodes[parent], "Children")) {
				if (child.is_string()) {
					auto found = assetIndices.find(child.get<std::string>());
					if (found != assetIndices.end() && depths[found->second] == -1) {
						depths[found->second] = depths[parent] + 1;
						placement.push_back(found->second);
					}
				}
			}
		}
	};
	if (auto root = assetIndices.find(rootId); root != assetIndices.end()) {
		visit(root->second);
	}
	for (size_t i = 0; i < nodes.size(); ++i) {
		if (depths[i] == -1) {
			visit(i);
		}
	}

	using Graph = NodeGraphEditor;
	std::vector<Graph::Node> graphNodes(nodes.size());
	std::unordered_map<std::string, size_t> graphIndices;
	graphIndices.reserve(nodes.size());
	std::vector<Graph::Link> links;
	std::vector<std::pair<size_t, size_t>> childLinks;
	std::vector<float> nextTop(nodes.size(), 16.f);
	const auto& active = array(mSnapshot, "ActivePath");
	const bool matched = matchingSnapshot(mSnapshot, mDocument.path());
	const auto isActive = [&](const std::string& value) { return matched && std::ranges::find(active, Json(value)) != active.end(); };
	for (const auto index : placement) {
		const auto& node = nodes[index];
		const auto nodeId = id(node);
		auto& display = graphNodes[index];
		const auto found = assetIndices.find(nodeId);
		// Invalid documents remain inspectable. Duplicates and missing IDs get UI-only addresses.
		display.id = found != assetIndices.end() && found->second == index ? "node:" + nodeId : "index:" + std::to_string(index);
		display.title = nodeId.empty() ? "<missing ID>" : nodeId;
		display.subtitle = ((!rootId.empty() && nodeId == rootId) ? "Root | " : "") + type(node);
		display.highlighted = isActive(nodeId);
		display.ports.push_back({ "parent", "", "behavior", Graph::Direction::Input, !nodeId.empty() });
		const auto& children = array(node, "Children");
		for (size_t order = 0; order < children.size(); ++order) {
			display.ports.push_back({ std::to_string(order), "", "behavior", Graph::Direction::Output, false });
		}
		if (composite(node) && (!node.contains("Children") || node.at("Children").is_array())) {
			display.ports.push_back({ "add", "Add child", "behavior", Graph::Direction::Output, true });
		}
		const auto size = Graph::nodeSize(display);
		auto& top = nextTop[depths[index]];
		display.position = { 16.f + (size.x + 64.f) * depths[index], top };
		top += size.y + 28.f;
		if (auto position = mGraphPositions.find(display.id); position != mGraphPositions.end()) {
			display.position = position->second;
		}
		graphIndices.emplace(display.id, index);
	}
	for (size_t parent = 0; parent < nodes.size(); ++parent) {
		const auto& children = array(nodes[parent], "Children");
		for (size_t order = 0; order < children.size(); ++order) {
			const auto& child = children[order];
			const auto target = child.is_string() ? assetIndices.find(child.get<std::string>()) : assetIndices.end();
			const bool attached = target != assetIndices.end();
			const auto& from = graphNodes[parent];
			links.push_back({ std::to_string(from.id.size()) + ":" + from.id + ":" + std::to_string(order) + ":" + child.dump(),
				{ from.id, std::to_string(order) }, { attached ? graphNodes[target->second].id : "", "parent" }, std::to_string(order + 1),
				attached && from.highlighted && graphNodes[target->second].highlighted });
			childLinks.emplace_back(parent, order);
		}
	}
	if (mSelected && *mSelected < graphNodes.size() && mGraph.selectedNode() != graphNodes[*mSelected].id) {
		mGraph.selectNode(graphNodes[*mSelected].id);
	}
	Graph::Options options {};
	options.editable = canEdit;
	options.allowSelfLinks = true;
	options.connectToNodeBody = true;
	const auto result = mGraph.draw("Behavior tree", graphNodes, links, options);
	if (auto selected = graphIndices.find(mGraph.selectedNode()); selected != graphIndices.end()) {
		mSelected = selected->second;
	}
	else {
		mSelected.reset();
	}
	if (result.moved) {
		mGraphPositions.insert_or_assign(result.moved->node, result.moved->position);
	}
	if (result.connected) {
		const auto& edge = *result.connected;
		appendChild(graphIndices.at(edge.source.node), id(nodes[graphIndices.at(edge.target.node)]));
		mLinkParent.reset();
	}
	else if (mLinkParent && result.clickedNode) {
		appendChild(*mLinkParent, id(nodes[graphIndices.at(*result.clickedNode)]));
		mLinkParent.reset();
	}
	else if (result.command && result.command->action == Graph::Action::Delete) {
		const auto& command = *result.command;
		if (auto node = graphIndices.find(command.node); node != graphIndices.end()) {
			deleteNode(node->second);
		}
		else if (auto link = std::ranges::find(links, command.link, &Graph::Link::id); link != links.end()) {
			const auto [parent, order] = childLinks[static_cast<size_t>(link - links.begin())];
			auto next = mDocument.current();
			next.at("Nodes").at(parent).at("Children").erase(order);
			record(std::move(next));
		}
	}
}

void BehaviorTreeEditor::drawInspector() {
	if (mDocument.empty()) {
		return;
	}
	auto next = mDocument.current();
	const auto& nodes = array(next, "Nodes");
	ImGui::TextWrapped("Blackboard: %s", string(next, "Blackboard").c_str());
	ImGui::TextWrapped("Root: %s", string(next, "Root").c_str());
	ImGui::BeginDisabled(!editable());
	if (ImGui::Button("Edit document JSON")) {
		editJson(std::nullopt);
	}
	if (next.contains("Nodes") && next.at("Nodes").is_array() && ImGui::Button("Add Wait node")) {
		std::string candidate;
		for (size_t n = 1;; ++n) {
			candidate = "node-" + std::to_string(n);
			if (std::ranges::none_of(nodes, [&](const auto& node) { return id(node) == candidate; })) {
				break;
			}
		}
		mSelected = nodes.size();
		next.at("Nodes").push_back({ { "Id", candidate }, { "Type", "Wait" }, { "Parameters", { { "Duration", 1.0 } } } });
		record(std::move(next));
		ImGui::EndDisabled();
		return;
	}
	ImGui::EndDisabled();
	if (!mSelected || *mSelected >= nodes.size()) {
		ImGui::TextUnformatted("Select a node in the graph.");
		return;
	}
	const auto index = *mSelected;
	auto& node = next.at("Nodes").at(index);
	const auto nodeId = id(node);
	ImGui::Separator();
	ImGui::TextWrapped("%s | %s", nodeId.c_str(), type(node).c_str());
	ImGui::BeginDisabled(!editable());
	if (ImGui::Button("Edit node JSON")) {
		editJson(index);
	}
	ImGui::SameLine();
	if (!nodeId.empty() && ImGui::Button("Set as root")) {
		next["Root"] = nodeId;
		record(std::move(next));
		ImGui::EndDisabled();
		return;
	}
	if (ImGui::Button("Delete node")) {
		deleteNode(index);
		ImGui::EndDisabled();
		return;
	}
	ImGui::Separator();
	ImGui::TextUnformatted("Children (execution order)");
	if (composite(node) && (!node.contains("Children") || node.at("Children").is_array())) {
		if (ImGui::Button("Connect child on graph")) {
			mLinkParent = index;
		}
	}
	const auto& children = array(node, "Children");
	bool changed = false;
	for (size_t i = 0; i < children.size() && !changed; ++i) {
		ImGui::PushID(static_cast<int>(i));
		const auto current = children[i].is_string() ? children[i].get<std::string>() : children[i].dump();
		ImGui::Text("%zu.", i + 1);
		ImGui::SameLine();
		if (ImGui::BeginCombo("##child", current.c_str())) {
			for (size_t other = 0; other < nodes.size(); ++other) {
				ImGui::PushID(static_cast<int>(other));
				const auto candidate = id(nodes[other]);
				if (!candidate.empty() && ImGui::Selectable(candidate.c_str(), candidate == current)) {
					node.at("Children").at(i) = candidate;
					changed = true;
				}
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		ImGui::BeginDisabled(i == 0);
		if (ImGui::SmallButton("Up")) {
			std::swap(node.at("Children").at(i), node.at("Children").at(i - 1));
			changed = true;
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(i + 1 >= children.size());
		if (ImGui::SmallButton("Down")) {
			std::swap(node.at("Children").at(i), node.at("Children").at(i + 1));
			changed = true;
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::SmallButton("Remove")) {
			node.at("Children").erase(i);
			changed = true;
		}
		ImGui::PopID();
	}
	ImGui::EndDisabled();
	if (changed) {
		record(std::move(next));
		return;
	}
	for (const auto* field : { "Parameters", "Decorators", "Services" }) {
		if (node.contains(field)) {
			ImGui::SeparatorText(field);
			ImGui::TextWrapped("%s", node.at(field).dump(2).c_str());
		}
	}
}

void BehaviorTreeEditor::drawDiagnostics() {
	ImGui::TextUnformatted("Diagnostics");
	if (mDocument.empty()) {
		return;
	}
	ImGui::BeginDisabled(busy());
	if (ImGui::SmallButton("Validate")) {
		validate();
	}
	ImGui::EndDisabled();
	if (mError.empty()) {
		ImGui::TextUnformatted("Behavior Tree and Blackboard validated.");
	}
	else {
		ImGui::TextWrapped("%s", mError.c_str());
	}
	const auto& nodes = array(mDocument.current(), "Nodes");
	for (size_t i = 0; i < nodes.size(); ++i) {
		const auto& children = array(nodes[i], "Children");
		for (size_t order = 0; order < children.size(); ++order) {
			const auto& child = children[order];
			if (!child.is_string() || std::ranges::none_of(nodes, [&](const auto& node) { return id(node) == child; })) {
				ImGui::PushID(static_cast<int>(i));
				ImGui::PushID(static_cast<int>(order));
				const auto message = id(nodes[i]) + " -> " + child.dump() + " (unknown child)";
				if (ImGui::Selectable(message.c_str(), mSelected == i)) {
					mSelected = i;
				}
				ImGui::PopID();
				ImGui::PopID();
			}
		}
	}
}
void BehaviorTreeEditor::editJson(std::optional<size_t> node) {
	mJsonNode = node;
	mJsonText = (node ? mDocument.current().at("Nodes").at(*node) : mDocument.current()).dump(2);
	mJsonError.clear();
	mJsonRequested = true;
}
void BehaviorTreeEditor::drawJsonDialog() {
	ImGui::PushID(this);
	constexpr auto name = "Behavior Tree JSON fields";
	if (mJsonRequested) {
		mJsonRequested = false;
		mJsonOpen = true;
		ImGui::OpenPopup(name);
	}
	if (ImGui::BeginPopupModal(name, &mJsonOpen, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::InputTextMultiline("##json", &mJsonText, { 620, 440 });
		ImGui::TextWrapped("%s", mJsonError.c_str());
		ImGui::BeginDisabled(!editable());
		if (ImGui::Button("Apply fields")) {
			try {
				auto authored = Json::parse(mJsonText);
				if (!authored.is_object()) {
					throw std::invalid_argument("Expected a JSON object.");
				}
				if (mJsonNode) {
					auto next = mDocument.current();
					auto& nodes = next.at("Nodes");
					const auto oldId = id(nodes.at(*mJsonNode));
					const auto newId = id(authored);
					const bool unique = std::ranges::count_if(nodes, [&](const auto& node) { return id(node) == oldId; }) == 1;
					nodes.at(*mJsonNode) = std::move(authored);
					if (unique && !oldId.empty() && oldId != newId && !newId.empty()) {
						if (string(next, "Root") == oldId) {
							next["Root"] = newId;
						}
						for (auto& node : nodes) {
							if (node.contains("Children") && node.at("Children").is_array()) {
								for (auto& child : node.at("Children")) {
									if (child == oldId) {
										child = newId;
									}
								}
							}
						}
					}
					record(std::move(next));
				}
				else {
					mSelected.reset();
					mLinkParent.reset();
					mGraph.selectNode({});
					record(std::move(authored));
				}
				mJsonOpen = false;
				ImGui::CloseCurrentPopup();
			} catch (const std::exception& error) {
				mJsonError = error.what();
			}
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::Button("Cancel")) {
			mJsonOpen = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
	ImGui::PopID();
}

void BehaviorTreeEditor::refreshLive() {
	mSnapshot = Json::object();
	auto* manager = sceneManager();
	if (!manager || !manager->isPlaying() || !manager->hasCurrentScene()) {
		mLiveActor.reset();
		return;
	}
	const auto objects = manager->getCurrentScene().getObjects();
	auto actor = mLiveActor.lock();
	if (!actor || std::ranges::find(objects, actor) == objects.end() || !actor->isAlive()) {
		mLiveActor.reset();
		return;
	}
	if (auto tree = actor->getComponent<ECS::BehaviorTreeComponent>()) {
		mSnapshot = tree->diagnostics();
	}
	else {
		mLiveActor.reset();
	}
}
void BehaviorTreeEditor::drawLive() {
	ImGui::TextUnformatted("Live instance (read only)");
	auto* manager = sceneManager();
	if (!manager || !manager->isPlaying() || !manager->hasCurrentScene()) {
		ImGui::TextUnformatted("Start Play to inspect a runtime tree.");
		return;
	}
	auto actor = mLiveActor.lock();
	const auto preview = actor ? actorLabel(*actor) : std::string("Select an actor");
	if (ImGui::BeginCombo("Actor", preview.c_str())) {
		for (const auto& candidate : manager->getCurrentScene().getObjects()) {
			if (!candidate->isAlive() || !candidate->getComponent<ECS::BehaviorTreeComponent>()) {
				continue;
			}
			ImGui::PushID(candidate->getIDInt());
			if (ImGui::Selectable(actorLabel(*candidate).c_str(), actor == candidate)) {
				mLiveActor = candidate;
				refreshLive();
			}
			ImGui::PopID();
		}
		ImGui::EndCombo();
	}
	const auto resource = string(mSnapshot, "Resource");
	const auto error = string(mSnapshot, "Error");
	if (!error.empty()) {
		ImGui::TextWrapped("%s", error.c_str());
	}
	if (resource.empty()) {
		ImGui::TextUnformatted("No running instance snapshot available.");
		return;
	}
	ImGui::TextWrapped("%s", resource.c_str());
	if (!matchingSnapshot(mSnapshot, mDocument.path()) && ImGui::SmallButton("Open instance asset")) {
		open(resource);
	}
	if (mDocument.dirty()) {
		ImGui::TextUnformatted("Graph contains unsaved edits. Live path refers to the runtime tree.");
	}
	for (const auto* field : { "Revision", "Time", "Running", "Paused", "Aborting", "Result", "ActivePath", "Blackboard", "Trace" }) {
		if (mSnapshot.contains(field) && ImGui::CollapsingHeader(field, ImGuiTreeNodeFlags_DefaultOpen)) {
			ImGui::TextWrapped("%s", mSnapshot.at(field).dump(2).c_str());
		}
	}
}

void BehaviorTreeEditor::registerView([[maybe_unused]] UI::ViewHost& host) {
#if USE_JSON_VIEWS && !defined(OCULUS)
	mHost = &host;
	auto controller = std::make_shared<UI::Controller>();
	host.store.factories["behavior_tree_editor"] = [controller] { return controller; };
	controller->properties["bt.path"]
		= { UI::ValueType::String, [this] { return mPath; }, [this](const Json& value) { mPath = value.get<std::string>(); }, {} };
	controller->properties["bt.title"] = { UI::ValueType::String, [this] { return title(); }, {}, {} };
	controller->properties["bt.status"] = { UI::ValueType::String, [this] { return mStatus; }, {}, {} };
	controller->properties["bt.canOpen"] = { UI::ValueType::Boolean, [this] { return !busy() && (!playing() || !mDocument.dirty()); }, {}, {} };
	controller->properties["bt.editable"] = { UI::ValueType::Boolean, [this] { return editable(); }, {}, {} };
	controller->properties["bt.canUndo"] = { UI::ValueType::Boolean, [this] { return editable() && mDocument.canUndo(); }, {}, {} };
	controller->properties["bt.canRedo"] = { UI::ValueType::Boolean, [this] { return editable() && mDocument.canRedo(); }, {}, {} };
	controller->commands["bt.open"] = { {}, [this](const Json&) { open(mPath); } };
	controller->commands["bt.reload"] = { {}, [this](const Json&) { reload(); } };
	controller->commands["bt.save"] = { {}, [this](const Json&) { dispatch(ResourceAction::Save); } };
	controller->commands["bt.saveAs"] = { {}, [this](const Json&) { dispatch(ResourceAction::SaveAs); } };
	controller->commands["bt.undo"] = { {}, [this](const Json&) { dispatch(ResourceAction::Undo); } };
	controller->commands["bt.redo"] = { {}, [this](const Json&) { dispatch(ResourceAction::Redo); } };
	host.registerWidget("bt.canvas", [this](const UI::Node&, UI::Controller&) { drawCanvas(); });
	host.registerWidget("bt.inspector", [this](const UI::Node&, UI::Controller&) { drawInspector(); });
	host.registerWidget("bt.diagnostics", [this](const UI::Node&, UI::Controller&) { drawDiagnostics(); });
	host.registerWidget("bt.live", [this](const UI::Node&, UI::Controller&) { drawLive(); });
	host.manageWindow(viewPath);
#endif
}
void BehaviorTreeEditor::drawToolbar() {
	ImGui::TextUnformatted(title().c_str());
	ImGui::BeginDisabled(busy() || (playing() && mDocument.dirty()));
	ImGui::InputText("Asset", &mPath);
	ImGui::SameLine();
	if (ImGui::Button("Open")) {
		open(mPath);
	}
	ImGui::EndDisabled();
	ImGui::BeginDisabled(!editable());
	if (ImGui::Button("Reload")) {
		reload();
	}
	ImGui::SameLine();
	if (ImGui::Button("Save")) {
		dispatch(ResourceAction::Save);
	}
	ImGui::SameLine();
	if (ImGui::Button("Save As")) {
		dispatch(ResourceAction::SaveAs);
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(!mDocument.canUndo());
	if (ImGui::Button("Undo")) {
		dispatch(ResourceAction::Undo);
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!mDocument.canRedo());
	if (ImGui::Button("Redo")) {
		dispatch(ResourceAction::Redo);
	}
	ImGui::EndDisabled();
	ImGui::EndDisabled();
	ImGui::TextWrapped("%s", mStatus.c_str());
}
void BehaviorTreeEditor::draw() {
	bool handled = false;
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (mHost) {
		auto it = mHost->store.windows.find(viewPath);
		if (it != mHost->store.windows.end() && it->second.instance) {
			auto& open = it->second.instance->open;
			if (open) {
				mVisible = true;
				refreshLive();
				mHost->drawWindow(viewPath);
			}
			if (mVisible && !open) {
				setVisible(false);
			}
			open = mVisible;
			handled = true;
		}
	}
#endif
	if (!handled && mVisible) {
		refreshLive();
		bool open = true;
		ImGui::SetNextWindowSize({ 1220, 780 }, ImGuiCond_FirstUseEver);
		if (ImGui::Begin(windowTitle, &open)) {
			drawToolbar();
			const auto size = ImGui::GetContentRegionAvail();
			if (ImGui::BeginChild("Graph workspace", { size.x * .63f, 0 })) {
				if (ImGui::BeginChild("Graph", { 0, size.y * .72f })) {
					drawCanvas();
				}
				ImGui::EndChild();
				drawDiagnostics();
			}
			ImGui::EndChild();
			ImGui::SameLine();
			if (ImGui::BeginChild("Inspector workspace")) {
				if (ImGui::BeginChild("Inspector", { 0, size.y * .48f })) {
					drawInspector();
				}
				ImGui::EndChild();
				drawLive();
			}
			ImGui::EndChild();
		}
		ImGui::End();
		if (!open) {
			setVisible(false);
		}
	}
	drawJsonDialog();
	drawDialogs();
}
}
#endif
