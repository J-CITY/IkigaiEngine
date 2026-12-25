#include "visualScriptEditor.h"

#if defined(USE_EDITOR) && USE_IKIGAI_SCRIPT && USE_JSON_VIEWS && !defined(OCULUS)
#include "imguiViewsModule/viewHost.h"
#include "misc/cpp/imgui_stdlib.h"
#include "reflectionModule/reflection.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/sceneManager.h"
#include "scriptModule/visualScriptDebug.h"
#include "utilsModule/stringUtils.h"
#include "visualScriptGraph.h"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <future>
#include <map>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	namespace VS = VISUAL_SCRIPT;
	namespace Debug = SCRIPTING::VISUAL_DEBUG;
	using Json = ResourceDocument::Json;
	using Canvas = NodeGraphEditor;
	constexpr auto ViewPath = "/ui/windows/visual-script-editor.json";
	constexpr auto WindowId = "###json-view/visual_script_editor";
	constexpr std::string_view GraphExtension = ".ikgraph";
	constexpr std::string_view GeneratedExtension = ".generated.ik";
	constexpr auto DefaultPath = "/scripts/initialize.ikgraph";

	std::string graphPath(const std::string& path) {
		auto normalized = RESOURCES::FileSystem::normalizePath(path);
		if (!UTILS::ToLower(normalized).ends_with(GraphExtension)
			|| std::ranges::any_of(normalized, [](unsigned char character) { return character < 0x20 || character == 0x7f; })) {
			throw std::invalid_argument("Choose an .ikgraph VFS path.");
		}
		return normalized;
	}

	std::string generatedPath(std::string_view graph) {
		if (!graph.starts_with("/scripts/") || graph.size() <= std::string_view("/scripts/.ikgraph").size()) {
			return {};
		}
		return std::string(graph.substr(0, graph.size() - GraphExtension.size())) + std::string(GeneratedExtension);
	}

	bool playing() {
		using SCENE_SYSTEM::SceneManager;
		return RESOURCES::ServiceManager::Check<SceneManager>() && RESOURCES::ServiceManager::Get<SceneManager>().isPlaying();
	}

	int nodeId(std::string_view text) {
		if (text.empty()) {
			return 0;
		}
		int result = 0;
		const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), result);
		return error == std::errc() && end == text.data() + text.size() ? result : 0;
	}

	std::string linkId(const VS::Link& link) {
		return std::to_string(link.fromNode) + "/" + link.fromPort + ">" + std::to_string(link.toNode) + "/" + link.toPort;
	}

	auto findNode(VS::Graph& graph, int id) {
		return std::ranges::find(graph.nodes, id, &VS::Node::id);
	}

	auto nodeDescription(const VS::Node& node) {
		return std::ranges::find_if(
			VS::palette(), [&](const VS::NodeDescription& choice) { return choice.kind == node.kind && choice.name == node.name; });
	}

	std::string_view kindLabel(VS::NodeKind kind) {
		switch (kind) {
		case VS::NodeKind::Event:
			return "Event";
		case VS::NodeKind::Call:
			return "Call";
		case VS::NodeKind::If:
			return "Control flow";
		}
		return "Unknown";
	}

	bool matchesFilter(const VS::NodeDescription& description, const std::string& loweredFilter) {
		return loweredFilter.empty() || UTILS::ToLower(description.label).find(loweredFilter) != std::string::npos
			|| UTILS::ToLower(description.name).find(loweredFilter) != std::string::npos;
	}

	std::string_view callGroup(std::string_view name) {
		if (name.starts_with("TransformGetLocal")) {
			return "Transform / Read local";
		}
		if (name.starts_with("TransformGetWorld")) {
			return "Transform / Read world";
		}
		if (name.starts_with("Transform")) {
			return "Transform / Change";
		}
		if (name.starts_with("Scene") || name.starts_with("Object") || name.starts_with("Component")) {
			return "Scene and components";
		}
		if (name.starts_with("Input")) {
			return "Input";
		}
		if (name.starts_with("Physics2D")) {
			return "Physics 2D";
		}
		if (name.starts_with("Physics3D")) {
			return "Physics 3D";
		}
		return "Other functions";
	}

	const auto& groupedCalls() {
		static const auto groups = [] {
			std::map<std::string_view, std::vector<const VS::NodeDescription*>> result;
			for (const auto& node : VS::palette()) {
				if (node.kind == VS::NodeKind::Call) {
					result[callGroup(node.name)].push_back(&node);
				}
			}
			return result;
		}();
		return groups;
	}

	bool chooseComponent(std::string& value, bool structural) {
		bool changed = false;
		if (ImGui::BeginCombo("component", value.empty() ? "Choose component" : value.c_str())) {
			std::vector<std::string> names;
			for (const auto* type : UTILS::ReflectionManager::Instance().getTypesInGroup("Component")) {
				if (const auto it = type->mFields.find("ClassName"); it != type->mFields.end()) {
					auto name = it->second.get<std::string>(nullptr);
					if (!structural || (name != "TransformComponent" && name != "ScriptComponent" && name != "IkigaiScriptComponent")) {
						names.push_back(std::move(name));
					}
				}
			}
			std::ranges::sort(names);
			for (const auto& name : names) {
				if (ImGui::Selectable(name.c_str(), name == value)) {
					value = name;
					changed = true;
				}
			}
			ImGui::EndCombo();
		}
		return changed;
	}

	ImVec2 nextPosition(const VS::Graph& graph) {
		if (graph.nodes.empty()) {
			return { 32.f, 32.f };
		}
		const auto& previous = graph.nodes.back();
		return { previous.x + 28.f, previous.y + 124.f };
	}

	// This checksum detects editing or truncation of an export across editor sessions.
	uint64_t bodyChecksum(std::string_view body) {
		uint64_t hash = 14695981039346656037ULL;
		for (size_t index = 0; index < body.size(); ++index) {
			if (body[index] == '\r' && index + 1 < body.size() && body[index + 1] == '\n') {
				continue;
			}
			hash = (hash ^ static_cast<unsigned char>(body[index])) * 1099511628211ULL;
		}
		return hash;
	}

	std::string ownershipLine(std::string_view owner) {
		return "// Generated by Visual Scripting Editor from " + std::string(owner);
	}

	constexpr std::string_view ChecksumPrefix = "// Body checksum ";

	std::string exportedSource(std::string_view owner, std::string_view code) {
		auto body = std::string(code);
		if (!body.ends_with('\n')) {
			body.push_back('\n');
		}
		// IkigaiScript expects its source map on the first line.
		return body + ownershipLine(owner) + "\n" + std::string(ChecksumPrefix) + std::to_string(bodyChecksum(body)) + "\n";
	}

	bool validOwnership(std::string_view existing, std::string_view owner) {
		auto trimCarriageReturn = [](std::string_view line) {
			if (line.ends_with('\r')) {
				line.remove_suffix(1);
			}
			return line;
		};
		auto popLine = [&] {
			if (!existing.ends_with('\n')) {
				return std::string_view {};
			}
			const auto lineEnd = existing.size() - 1;
			const auto previousEnd = existing.substr(0, lineEnd).rfind('\n');
			if (previousEnd == std::string_view::npos) {
				return std::string_view {};
			}
			const auto line = trimCarriageReturn(existing.substr(previousEnd + 1, lineEnd - previousEnd - 1));
			existing = existing.substr(0, previousEnd + 1);
			return line;
		};
		const auto checksum = popLine();
		if (popLine() != ownershipLine(owner)) {
			return false;
		}
		return checksum.starts_with(ChecksumPrefix) && checksum.substr(ChecksumPrefix.size()) == std::to_string(bodyChecksum(existing));
	}

	bool sameSource(std::string_view existing, std::string_view expected) {
		for (size_t index = 0; index < existing.size(); ++index) {
			if (existing[index] == '\r' && index + 1 < existing.size() && existing[index + 1] == '\n') {
				continue;
			}
			if (expected.empty() || existing[index] != expected.front()) {
				return false;
			}
			expected.remove_prefix(1);
		}
		return expected.empty();
	}

	void verifyExport(const std::string& path, std::string_view owner, std::string_view code) {
		const auto expected = exportedSource(owner, code);
		const auto& files = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
		if (!files.isFileExist(path) || !sameSource(ResourceDocument::read(path), expected)) {
			throw std::runtime_error("Export the current graph before attaching: " + std::string(owner));
		}
	}

	int nodeForLine(std::span<const VS::SourceRange> ranges, int line) {
		const VS::SourceRange* best = nullptr;
		for (const auto& range : ranges) {
			if (range.nodeId > 0 && range.startLine <= line && line <= range.endLine
				&& (!best || range.endLine - range.startLine <= best->endLine - best->startLine)) {
				best = &range;
			}
		}
		return best ? best->nodeId : 0;
	}
}

struct VisualScriptEditor::State {
	VS::Graph graph {};
	std::optional<VS::Evaluation> compiled {};
	std::vector<std::string_view> lines {};
	std::vector<int> lineNodes {};
	std::optional<VS::Node> clipboard {};
	std::string paletteFilter {};
	ImVec2 insertPosition {};
	std::shared_future<void> exportWrite {};
	std::string pendingExport {};
	Debug::Snapshot debug {};
};

VisualScriptEditor::VisualScriptEditor()
	: mState(std::make_unique<State>()) { }
VisualScriptEditor::~VisualScriptEditor() = default;

bool VisualScriptEditor::editable() const {
	return !busy() && !playing();
}

bool VisualScriptEditor::compilable() const {
	return editable() && !mDocument.empty();
}

bool VisualScriptEditor::visible() const {
	return mVisible;
}

bool VisualScriptEditor::focused() const {
	return mVisible && resourceWindowFocused(WindowId);
}

bool VisualScriptEditor::busy() const {
	return ResourceEditor::busy() || mState->exportWrite.valid();
}

void VisualScriptEditor::setVisible(bool value) {
	mVisible = value;
	mFocusRequested = value;
	if (!mHost) {
		return;
	}
	const auto found = mHost->store.windows.find(ViewPath);
	if (found != mHost->store.windows.end() && found->second.instance) {
		found->second.instance->open = value;
	}
	else if (value) {
		mHost->open(ViewPath);
	}
}

void VisualScriptEditor::setAttachHandler(AttachHandler handler) {
	mAttachHandler = std::move(handler);
}

void VisualScriptEditor::showBreakpoint() {
	setVisible(true);
	const auto scriptPath = Debug::breakpointScript();
	if (!scriptPath.starts_with("/scripts/") || !scriptPath.ends_with(GeneratedExtension)) {
		return;
	}
	run([&] {
		const auto owner = graphPath(scriptPath.substr(0, scriptPath.size() - GeneratedExtension.size()) + std::string(GraphExtension));
		if (busy() || mDocument.dirty()) {
			mStatus = "Breakpoint in " + owner + ". Save or discard the current changes to open that graph.";
			return;
		}
		if (mDocument.path() != owner) {
			const auto& files = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
			if (!files.isFileExist(owner)) {
				mStatus = "Breakpoint in " + scriptPath + ". Graph file missing: " + owner;
				return;
			}
			load(owner);
		}
		if (!mState->compiled) {
			compile();
		}
		const auto debug = Debug::readSnapshot(scriptPath);
		if (findNode(mState->graph, debug.lastNodeId) != mState->graph.nodes.end()) {
			mCanvas.selectNode(std::to_string(debug.lastNodeId));
		}
		mStatus = "Breakpoint in " + owner;
	});
}

std::string VisualScriptEditor::requireExportedScript(const std::string& graphVfsPath) {
	const auto owner = graphPath(graphVfsPath);
	const auto target = generatedPath(owner);
	if (target.empty()) {
		throw std::runtime_error("Save the graph under /scripts before attaching.");
	}
	const auto graph = VS::readGraph(Json::parse(ResourceDocument::read(owner)));
	const auto result = VS::evaluate(graph, owner);
	if (!result.succeeded()) {
		throw std::runtime_error("Cannot attach " + owner + ": " + result.diagnostics.front().message);
	}
	verifyExport(target, owner, result.code);
	return target;
}

void VisualScriptEditor::open(std::string path) {
	setVisible(true);
	requestOpen(path);
}

void VisualScriptEditor::newGraph(std::string path) {
	setVisible(true);
	if (!editable()) {
		return;
	}
	requestReplace([this, path = std::move(path)] {
		const auto target = path.empty() ? std::string {} : graphPath(path);
		mDocument.reset(target, VS::writeGraph(VS::makeExampleGraph()), {});
		mPath = target.empty() ? DefaultPath : target;
		mCanvas.reset();
		mCanvas.fitContent();
		refresh();
		mStatus.clear();
	});
}

void VisualScriptEditor::requestOpen(const std::string& path, bool reload) {
	if (!editable()) {
		return;
	}
	run([&] {
		auto target = graphPath(path);
		if (reload || mDocument.empty() || target != mDocument.path()) {
			requestReplace([this, target = std::move(target)] { load(target); });
		}
	});
}

void VisualScriptEditor::load(const std::string& path) {
	auto bytes = ResourceDocument::read(path);
	const auto graph = VS::readGraph(Json::parse(bytes));
	mDocument.reset(path, VS::writeGraph(graph), std::move(bytes));
	mPath = path;
	mCanvas.reset();
	mCanvas.fitContent();
	refresh();
	mStatus = "Opened " + path;
}

void VisualScriptEditor::refresh() {
	mState->graph = VS::readGraph(mDocument.current());
	mState->lines.clear();
	mState->lineNodes.clear();
	mState->compiled.reset();
	if (findNode(mState->graph, nodeId(mCanvas.selectedNode())) == mState->graph.nodes.end()) {
		mCanvas.selectNode({});
	}
}

void VisualScriptEditor::record(Json graph, unsigned gesture) {
	run([&] {
		VS::readGraph(graph);
		mDocument.record(std::move(graph), gesture);
		refresh();
		mStatus.clear();
	});
}

void VisualScriptEditor::dispatch(ResourceAction action) {
	if (editable()) {
		ResourceEditor::dispatch(action);
	}
}

void VisualScriptEditor::save(const std::string& path, SaveMode mode) {
	if (playing() || mState->exportWrite.valid()) {
		throw std::runtime_error("Wait until Play and export have stopped before saving.");
	}
	const auto target = graphPath(path);
	if (mode != SaveMode::Save && target == mDocument.path()) {
		throw std::invalid_argument("Choose a new path for Save As.");
	}
	const auto& snapshot = mDocument.current();
	mDocument.write(target, snapshot.dump(2), snapshot);
	mStatus = "Saving " + target;
}

void VisualScriptEditor::restored() {
	refresh();
	mStatus.clear();
}

void VisualScriptEditor::saved() {
	mPath = mDocument.path();
}

std::string VisualScriptEditor::suggestedPath() const {
	const auto& current = mDocument.path();
	return current.empty() ? DefaultPath : current.substr(0, current.size() - GraphExtension.size()) + "-copy.ikgraph";
}

void VisualScriptEditor::compile() {
	if (busy() || mDocument.empty()) {
		return;
	}
	run([&] {
		mState->lines.clear();
		mState->lineNodes.clear();
		mState->compiled.reset();
		mState->compiled.emplace(VS::evaluate(mState->graph, mDocument.path()));
		const auto& compiled = *mState->compiled;
		if (!compiled.succeeded()) {
			mStatus = "Compilation failed. See Diagnostics.";
			return;
		}
		std::string_view source(compiled.code);
		int lineNumber = 1;
		while (!source.empty()) {
			const auto end = source.find('\n');
			mState->lines.push_back(source.substr(0, end));
			mState->lineNodes.push_back(nodeForLine(compiled.sourceRanges, lineNumber++));
			if (end == std::string_view::npos) {
				break;
			}
			source.remove_prefix(end + 1);
		}
		mStatus = "Compiled.";
	});
}

void VisualScriptEditor::exportScript() {
	if (!compilable()) {
		return;
	}
	run([&] {
		const auto& owner = mDocument.path();
		const auto target = generatedPath(owner);
		if (target.empty() || mDocument.dirty()) {
			throw std::runtime_error("Save the graph under /scripts before exporting.");
		}
		mDocument.verifySource();
		compile();
		if (!mState->compiled || !mState->compiled->succeeded()) {
			return;
		}
		auto& files = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
		const auto source = exportedSource(owner, mState->compiled->code);
		if (files.isFileExist(target)) {
			const auto existing = ResourceDocument::read(target);
			if (!validOwnership(existing, owner)) {
				throw std::runtime_error("The export path contains a file that was edited or belongs to another asset: " + target);
			}
			if (sameSource(existing, source)) {
				mStatus = "Export is up to date: " + target;
				return;
			}
		}
		mState->exportWrite = files.writeAtomic(target, { reinterpret_cast<const uint8_t*>(source.data()), source.size() });
		mState->pendingExport = target;
		mStatus = "Exporting " + target;
		pollExport();
	});
}

void VisualScriptEditor::pollExport() {
	if (!mState->exportWrite.valid() || mState->exportWrite.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
		return;
	}
	auto write = std::exchange(mState->exportWrite, {});
	auto path = std::exchange(mState->pendingExport, {});
	run([&] {
		write.get();
		mStatus = "Exported " + path;
	});
}

void VisualScriptEditor::attach() {
	if (!compilable() || !mAttachHandler) {
		return;
	}
	run([&] {
		const auto& owner = mDocument.path();
		const auto target = generatedPath(owner);
		if (target.empty() || mDocument.dirty()) {
			throw std::runtime_error("Save the graph under /scripts before attaching.");
		}
		mDocument.verifySource();
		if (!mState->compiled || !mState->compiled->succeeded()) {
			compile();
		}
		if (!mState->compiled || !mState->compiled->succeeded()) {
			return;
		}
		verifyExport(target, owner, mState->compiled->code);
		mAttachHandler(target);
		mStatus = "Attached " + target;
	});
}

void VisualScriptEditor::drawCanvas() {
	if (mDocument.empty()) {
		ImGui::TextUnformatted("Create or open an .ikgraph asset.");
		return;
	}

	const bool canEdit = editable();
	ImGui::BeginDisabled(!canEdit);
	if (ImGui::Button("Add Node")) {
		mState->insertPosition = nextPosition(mState->graph);
		mState->paletteFilter.clear();
		ImGui::OpenPopup("Visual Scripting Nodes");
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::Button("Fit Graph")) {
		mCanvas.fitContent();
	}

	const auto scriptPath = generatedPath(mDocument.path());
	const auto& graph = mState->graph;
	const int liveNode = mState->debug.lastNodeId;
	std::vector<Canvas::Node> nodes;
	nodes.reserve(graph.nodes.size());
	for (const auto& node : graph.nodes) {
		const auto description = nodeDescription(node);
		const auto& ports = VS::ports(node);
		const bool hasExecution = std::ranges::any_of(ports, [](const VS::Port& port) { return port.type == VS::PortType::Flow; });
		const bool breakpoint = hasExecution && !scriptPath.empty() && Debug::hasBreakpoint(scriptPath, node.id);
		Canvas::Node item;
		item.id = std::to_string(node.id);
		item.title = description != VS::palette().end() && !description->label.empty() ? description->label : node.name;
		item.subtitle = kindLabel(node.kind);
		if (breakpoint) {
			item.subtitle += "  * Breakpoint";
		}
		item.position = { node.x, node.y };
		item.highlighted = liveNode == node.id;
		for (const auto& port : ports) {
			item.ports.push_back(
				{ port.id, port.label, std::string(VS::portTypeName(port.type)), port.input ? Canvas::Direction::Input : Canvas::Direction::Output });
		}
		nodes.push_back(std::move(item));
	}
	std::vector<Canvas::Link> links;
	links.reserve(graph.links.size());
	for (const auto& link : graph.links) {
		links.push_back({ linkId(link), { std::to_string(link.fromNode), link.fromPort }, { std::to_string(link.toNode), link.toPort } });
	}
	const auto result = mCanvas.draw("##visual_graph", nodes, links,
		{ .editable = canEdit, .copy = true, .paste = mState->clipboard.has_value(), .duplicate = true, .backgroundContext = false });
	if (const auto& context = mCanvas.openedContext(); canEdit && context && context->node.empty() && context->link.empty()) {
		mState->insertPosition = context->position;
		mState->paletteFilter.clear();
		ImGui::OpenPopup("Visual Scripting Nodes");
	}

	auto next = graph;
	bool changed = false;
	int newSelection = 0;
	const auto insertNode = [&](VS::Node node, ImVec2 position) {
		if (node.kind == VS::NodeKind::Event) {
			const auto duplicate = std::ranges::find_if(
				next.nodes, [&](const VS::Node& existing) { return existing.kind == node.kind && existing.name == node.name; });
			if (duplicate != next.nodes.end()) {
				newSelection = duplicate->id;
				return;
			}
		}
		node.id = VS::nextNodeId(next);
		node.x = position.x;
		node.y = position.y;
		newSelection = node.id;
		next.nodes.push_back(std::move(node));
		changed = true;
	};
	if (ImGui::BeginPopup("Visual Scripting Nodes")) {
		ImGui::BeginDisabled(!canEdit);
		if (ImGui::IsWindowAppearing()) {
			ImGui::SetKeyboardFocusHere();
		}
		ImGui::InputTextWithHint("##node_filter", "Search all events and functions", &mState->paletteFilter);
		const auto filter = UTILS::ToLower(mState->paletteFilter);
		const auto offer = [&](const VS::NodeDescription& choice) {
			ImGui::PushID(choice.name.c_str());
			if (ImGui::MenuItem(choice.label.empty() ? choice.name.c_str() : choice.label.c_str())) {
				insertNode(VS::Node { .kind = choice.kind, .name = choice.name }, mState->insertPosition);
			}
			ImGui::PopID();
		};
		constexpr VS::NodeKind groups[] { VS::NodeKind::Event, VS::NodeKind::If, VS::NodeKind::Call };
		for (const auto kind : groups) {
			if (kind == VS::NodeKind::Call && filter.empty()) {
				ImGui::SeparatorText("Call");
				for (const auto& [group, choices] : groupedCalls()) {
					if (ImGui::BeginMenu(group.data())) {
						for (const auto* choice : choices) {
							offer(*choice);
						}
						ImGui::EndMenu();
					}
				}
				continue;
			}
			bool headingDrawn = false;
			for (const auto& choice : VS::palette()) {
				if (choice.kind != kind || !matchesFilter(choice, filter)) {
					continue;
				}
				if (!headingDrawn) {
					const auto label = kindLabel(kind);
					ImGui::SeparatorText(label.data());
					headingDrawn = true;
				}
				offer(choice);
			}
		}
		if (mState->clipboard && ImGui::MenuItem("Paste Node")) {
			insertNode(*mState->clipboard, mState->insertPosition);
		}
		ImGui::EndDisabled();
		ImGui::EndPopup();
	}
	if (result.moved) {
		const auto node = findNode(next, nodeId(result.moved->node));
		if (node != next.nodes.end()) {
			node->x = result.moved->position.x;
			node->y = result.moved->position.y;
			changed = true;
		}
	}
	if (result.connected) {
		const auto& wire = *result.connected;
		VS::Link link { nodeId(wire.source.node), wire.source.port, nodeId(wire.target.node), wire.target.port };
		std::string reason;
		if (VS::canConnect(next, link, reason)) {
			next.links.push_back(std::move(link));
			changed = true;
		}
		else {
			mStatus = std::move(reason);
		}
	}
	if (result.command) {
		const auto& command = *result.command;
		const int selected = nodeId(command.node);
		const auto node = findNode(next, selected);
		switch (command.action) {
		case Canvas::Action::Delete:
			if (node != next.nodes.end()) {
				next.nodes.erase(node);
				std::erase_if(next.links, [selected](const VS::Link& link) { return link.fromNode == selected || link.toNode == selected; });
				changed = true;
			}
			else if (!command.link.empty()) {
				changed |= std::erase_if(next.links, [&](const VS::Link& link) { return linkId(link) == command.link; }) > 0;
			}
			break;
		case Canvas::Action::Copy:
			if (node != next.nodes.end()) {
				mState->clipboard = *node;
			}
			break;
		case Canvas::Action::Duplicate:
			if (node != next.nodes.end()) {
				insertNode(*node, { node->x + 30.f, node->y + 36.f });
			}
			break;
		case Canvas::Action::Paste:
			if (mState->clipboard) {
				insertNode(*mState->clipboard, command.position);
			}
			break;
		}
	}
	if (changed) {
		record(VS::writeGraph(next));
	}
	if (newSelection != 0 && findNode(mState->graph, newSelection) != mState->graph.nodes.end()) {
		mCanvas.selectNode(std::to_string(newSelection));
	}
}

void VisualScriptEditor::drawInspector() {
	ImGui::SeparatorText("Node Inspector");
	if (mDocument.empty()) {
		return;
	}
	auto next = mState->graph;
	const auto selected = findNode(next, nodeId(mCanvas.selectedNode()));
	if (selected == next.nodes.end()) {
		ImGui::TextDisabled("Select a node to view its inputs.");
		return;
	}
	ImGui::PushID(selected->id);
	const auto description = nodeDescription(*selected);
	if (description == VS::palette().end()) {
		ImGui::TextWrapped("Unknown node: %s", selected->name.c_str());
		ImGui::PopID();
		return;
	}
	ImGui::TextUnformatted(description->label.empty() ? selected->name.c_str() : description->label.c_str());
	if (selected->name == "SceneSpawnPrefab") {
		ImGui::TextWrapped("Drop a prefab on path. Result means queued. Use OnPrefabSpawned and SceneFindById to access the new object.");
	}
	else if (selected->name == "ObjectAddComponent" || selected->name == "ObjectRemoveComponent") {
		ImGui::TextWrapped("The request is applied at the start of the next simulation frame.");
	}
	else if (selected->name.starts_with("Input")) {
		ImGui::TextWrapped("Enter an action name or Map/Action. Read button edges in OnUpdate.");
	}
	const auto scriptPath = generatedPath(mDocument.path());
	if (std::ranges::any_of(description->ports, [](const VS::Port& port) { return port.type == VS::PortType::Flow; })) {
		ImGui::BeginDisabled(scriptPath.empty() || mDocument.dirty());
		bool breakpoint = !scriptPath.empty() && Debug::hasBreakpoint(scriptPath, selected->id);
		if (ImGui::Checkbox("Breakpoint", &breakpoint)) {
			Debug::setBreakpoint(scriptPath, selected->id, breakpoint);
		}
		ImGui::EndDisabled();
		if (std::ranges::any_of(description->ports, [](const VS::Port& port) { return !port.input && port.id == "result"; })) {
			ImGui::TextWrapped("The result is available after this call in the same scope and its nested branches.");
		}
	}

	unsigned gesture = 0;
	bool endGesture = false;
	ImGui::BeginDisabled(!editable());
	for (const auto& port : description->ports) {
		if (!port.input || port.type == VS::PortType::Flow) {
			continue;
		}
		const std::string type(VS::portTypeName(port.type));
		ImGui::PushID(port.id.c_str());
		ImGui::TextDisabled("%s", type.c_str());
		const bool connected
			= std::ranges::any_of(next.links, [&](const VS::Link& link) { return link.toNode == selected->id && link.toPort == port.id; });
		if (connected || port.type == VS::PortType::Object) {
			ImGui::Text("%s (%s)", port.label.c_str(), connected ? "connected" : "owner");
		}
		else {
			const auto stored = selected->defaults.find(port.id);
			auto literal = stored == selected->defaults.end() ? VS::Literal {} : stored->second;
			bool modified = false;
			switch (port.type) {
			case VS::PortType::Boolean:
				modified = ImGui::Checkbox(port.label.c_str(), &literal.boolean);
				break;
			case VS::PortType::Integer:
				modified = ImGui::InputInt(port.label.c_str(), &literal.integer);
				break;
			case VS::PortType::Number:
				modified = ImGui::InputFloat(port.label.c_str(), &literal.number);
				break;
			case VS::PortType::String:
				if (port.id == "arg:component"
					&& (selected->name == "ObjectAddComponent" || selected->name == "ObjectRemoveComponent" || selected->name == "ObjectHasComponent"
						|| selected->name == "ComponentIsRegistered")) {
					modified = chooseComponent(literal.text, selected->name == "ObjectAddComponent" || selected->name == "ObjectRemoveComponent");
				}
				else {
					modified = ImGui::InputText(port.label.c_str(), &literal.text);
					if (selected->name == "SceneSpawnPrefab" && port.id == "arg:path" && ImGui::BeginDragDropTarget()) {
						if (const auto* payload = ImGui::AcceptDragDropPayload("DND_PREFAB_PATH"); payload && payload->DataSize > 1) {
							const auto* path = static_cast<const char*>(payload->Data);
							if (path[payload->DataSize - 1] == '\0') {
								literal.text.assign(path, payload->DataSize - 1);
								modified = true;
							}
						}
						ImGui::EndDragDropTarget();
					}
				}
				break;
			default:
				break;
			}
			if (modified) {
				selected->defaults[port.id] = std::move(literal);
				gesture = ImGui::GetItemID();
			}
			endGesture |= ImGui::IsItemDeactivatedAfterEdit();
		}
		ImGui::PopID();
	}
	ImGui::EndDisabled();
	ImGui::PopID();
	if (gesture) {
		record(VS::writeGraph(next), gesture);
	}
	if (endGesture) {
		mDocument.endGesture();
	}
}

void VisualScriptEditor::drawDiagnostics() {
	ImGui::SeparatorText("Diagnostics");
	if (mDocument.empty()) {
		return;
	}
	if (!mState->compiled) {
		ImGui::TextDisabled("Compile to check the current graph.");
	}
	else if (mState->compiled->succeeded()) {
		ImGui::TextDisabled("No compile errors.");
	}
	else {
		int index = 0;
		for (const auto& diagnostic : mState->compiled->diagnostics) {
			ImGui::PushID(++index);
			if (diagnostic.nodeId != 0) {
				const auto label = "Node " + std::to_string(diagnostic.nodeId);
				if (ImGui::SmallButton(label.c_str())) {
					mCanvas.selectNode(std::to_string(diagnostic.nodeId));
				}
				ImGui::SameLine();
			}
			ImGui::TextWrapped("%s", diagnostic.message.c_str());
			ImGui::PopID();
		}
	}

	const auto& debug = mState->debug;
	if (debug.lastNodeId != 0 || !debug.callback.empty() || !debug.watches.empty() || !debug.diagnostic.empty()) {
		ImGui::SeparatorText("Runtime");
		if (debug.runtimeId != 0) {
			ImGui::TextDisabled("Script instance %llu", static_cast<unsigned long long>(debug.runtimeId));
		}
		if (debug.lastNodeId != 0) {
			const auto label = "Node " + std::to_string(debug.lastNodeId) + "##runtime";
			if (ImGui::SmallButton(label.c_str())) {
				mCanvas.selectNode(std::to_string(debug.lastNodeId));
			}
			ImGui::SameLine();
			ImGui::TextUnformatted(debug.breakpointHit ? "Breakpoint hit" : "Last executed");
		}
		if (!debug.callback.empty()) {
			ImGui::Text("Event: %s", debug.callback.c_str());
		}
		if (!debug.diagnostic.empty()) {
			ImGui::TextWrapped("%s", debug.diagnostic.c_str());
		}
		for (const auto& value : debug.watches) {
			ImGui::Text("%s = %s", value.name.c_str(), value.value.c_str());
		}
	}
}

void VisualScriptEditor::drawSource() {
	ImGui::SeparatorText("Generated IkigaiScript");
	if (!mState->compiled || !mState->compiled->succeeded()) {
		ImGui::TextDisabled("Compile a valid graph to preview its code.");
		return;
	}
	if (ImGui::SmallButton("Copy Code")) {
		ImGui::SetClipboardText(mState->compiled->code.c_str());
	}
	ImGui::SameLine();
	ImGui::TextDisabled("Select a line number to highlight its node.");
	const int selected = nodeId(mCanvas.selectedNode());
	if (ImGui::BeginChild("##source_code", { 0, 0 }, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(mState->lines.size()), ImGui::GetTextLineHeightWithSpacing());
		const float gutter = ImGui::CalcTextSize("00000").x + ImGui::GetStyle().ItemInnerSpacing.x;
		while (clipper.Step()) {
			for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index) {
				const auto line = mState->lines[index];
				const int sourceNode = mState->lineNodes[index];
				const auto lineNumber = std::to_string(index + 1);
				const bool highlighted = sourceNode != 0 && (sourceNode == selected || sourceNode == mState->debug.lastNodeId);
				ImGui::BeginDisabled(sourceNode == 0);
				if (ImGui::Selectable(lineNumber.c_str(), highlighted, ImGuiSelectableFlags_None, { gutter, ImGui::GetTextLineHeight() })) {
					mCanvas.selectNode(std::to_string(sourceNode));
				}
				ImGui::EndDisabled();
				ImGui::SameLine();
				ImGui::TextUnformatted(line.data(), line.data() + line.size());
			}
		}
	}
	ImGui::EndChild();
}

void VisualScriptEditor::registerView(UI::ViewHost& host) {
	mHost = &host;
	auto controller = std::make_shared<UI::Controller>();
	host.store.factories["visual_script_editor"] = [controller] { return controller; };
	controller->properties["visual.path"]
		= { UI::ValueType::String, [this] { return mPath; }, [this](const Json& value) { mPath = value.get<std::string>(); }, {} };
	controller->properties["visual.title"] = { UI::ValueType::String,
		[this] {
			if (mDocument.empty()) {
				return std::string("Visual Scripting");
			}
			const auto title = mDocument.path().empty() ? std::string("Untitled") : mDocument.path();
			return title + (mDocument.dirty() ? " *" : "");
		},
		{}, {} };
	controller->properties["visual.status"] = { UI::ValueType::String, [this] { return mStatus; }, {}, {} };
	controller->properties["visual.editable"] = { UI::ValueType::Boolean, [this] { return editable(); }, {}, {} };
	controller->properties["visual.canSave"] = { UI::ValueType::Boolean, [this] { return compilable(); }, {}, {} };
	controller->properties["visual.canCompile"] = { UI::ValueType::Boolean, [this] { return !busy() && !mDocument.empty(); }, {}, {} };
	controller->properties["visual.canReload"] = { UI::ValueType::Boolean, [this] { return editable() && !mDocument.path().empty(); }, {}, {} };
	controller->properties["visual.canUndo"] = { UI::ValueType::Boolean, [this] { return editable() && mDocument.canUndo(); }, {}, {} };
	controller->properties["visual.canRedo"] = { UI::ValueType::Boolean, [this] { return editable() && mDocument.canRedo(); }, {}, {} };
	const auto canExport = [this] { return compilable() && !mDocument.dirty() && !generatedPath(mDocument.path()).empty(); };
	controller->properties["visual.canExport"] = { UI::ValueType::Boolean, canExport, {}, {} };
	controller->properties["visual.canAttach"] = { UI::ValueType::Boolean, [this, canExport] { return mAttachHandler && canExport(); }, {}, {} };
	controller->commands["visual.new"] = { {}, [this](const Json&) { newGraph(); } };
	controller->commands["visual.open"] = { {}, [this](const Json&) { requestOpen(mPath); } };
	controller->commands["visual.reload"] = { {}, [this](const Json&) { requestOpen(mDocument.path(), true); } };
	controller->commands["visual.save"] = { {}, [this](const Json&) { dispatch(ResourceAction::Save); } };
	controller->commands["visual.saveAs"] = { {}, [this](const Json&) { dispatch(ResourceAction::SaveAs); } };
	controller->commands["visual.undo"] = { {}, [this](const Json&) { dispatch(ResourceAction::Undo); } };
	controller->commands["visual.redo"] = { {}, [this](const Json&) { dispatch(ResourceAction::Redo); } };
	controller->commands["visual.compile"] = { {}, [this](const Json&) { compile(); } };
	controller->commands["visual.export"] = { {}, [this](const Json&) { exportScript(); } };
	controller->commands["visual.attach"] = { {}, [this](const Json&) { attach(); } };
	host.registerWidget("visual.canvas", [this](const UI::Node&, UI::Controller&) { drawCanvas(); });
	host.registerWidget("visual.inspector", [this](const UI::Node&, UI::Controller&) { drawInspector(); });
	host.registerWidget("visual.diagnostics", [this](const UI::Node&, UI::Controller&) { drawDiagnostics(); });
	host.registerWidget("visual.source", [this](const UI::Node&, UI::Controller&) { drawSource(); });
	host.manageWindow(ViewPath);
}

void VisualScriptEditor::draw() {
	pollExport();
	if (mHost) {
		const auto found = mHost->store.windows.find(ViewPath);
		if (found != mHost->store.windows.end() && found->second.instance) {
			if (found->second.instance->open) {
				const auto scriptPath = generatedPath(mDocument.path());
				mState->debug = scriptPath.empty() ? Debug::Snapshot {} : Debug::readSnapshot(scriptPath);
				if (std::exchange(mFocusRequested, false)) {
					ImGui::SetNextWindowFocus();
				}
				mHost->drawWindow(ViewPath);
			}
			mVisible = found->second.instance->open;
		}
	}
	drawDialogs();
}
}
#endif
