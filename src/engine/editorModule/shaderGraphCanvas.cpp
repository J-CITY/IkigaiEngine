#include "shaderGraphCanvas.h"
#ifdef USE_EDITOR
#include "imgui.h"
#include "imguiHelper/nodeEditor/imgui_node_editor.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "shaderGraph.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <tuple>

namespace IKIGAI::EDITOR {
namespace {
	namespace sg = SHADER_GRAPH;
	namespace ed = ax::NodeEditor;
	using NodeKey = uint32_t;
	using PinKey = std::tuple<NodeKey, uint32_t, bool>;
	using LinkKey = std::tuple<NodeKey, uint32_t, NodeKey, uint32_t>;

	constexpr std::array kinds { sg::NodeKind::Constant, sg::NodeKind::Parameter, sg::NodeKind::UV, sg::NodeKind::SampleTexture,
		sg::NodeKind::ExtractR, sg::NodeKind::ExtractG, sg::NodeKind::ExtractB, sg::NodeKind::ExtractA, sg::NodeKind::UnpackNormal, sg::NodeKind::Add,
		sg::NodeKind::Multiply, sg::NodeKind::UnlitOutput, sg::NodeKind::PbrOutput };
	constexpr std::array channelKinds { sg::NodeKind::ExtractR, sg::NodeKind::ExtractG, sg::NodeKind::ExtractB, sg::NodeKind::ExtractA };
	constexpr std::array types { sg::ValueType::Float, sg::ValueType::Vec2, sg::ValueType::Vec3, sg::ValueType::Vec4, sg::ValueType::Texture2D };

	bool outputNode(sg::NodeKind kind) {
		return kind == sg::NodeKind::UnlitOutput || kind == sg::NodeKind::PbrOutput;
	}
	std::string label(sg::NodeKind kind) {
		switch (kind) {
		case sg::NodeKind::SampleTexture:
			return "Sample Texture";
		case sg::NodeKind::ExtractR:
			return "Extract R";
		case sg::NodeKind::ExtractG:
			return "Extract G";
		case sg::NodeKind::ExtractB:
			return "Extract B";
		case sg::NodeKind::ExtractA:
			return "Extract A";
		case sg::NodeKind::UnpackNormal:
			return "Unpack Normal";
		case sg::NodeKind::UnlitOutput:
			return "Unlit Output";
		case sg::NodeKind::PbrOutput:
			return "PBR Output";
		default:
			break;
		}
		return std::string(sg::name(kind));
	}
	std::string label(sg::ValueType type) {
		return std::string(sg::name(type));
	}
	std::string lower(std::string value) {
		for (auto& ch : value) {
			ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
		}
		return value;
	}
	ImVec4 typeColor(sg::ValueType type) {
		switch (type) {
		case sg::ValueType::Float:
			return { .45f, .85f, .85f, 1 };
		case sg::ValueType::Vec2:
			return { .52f, .78f, 1.f, 1 };
		case sg::ValueType::Vec3:
			return { .98f, .76f, .35f, 1 };
		case sg::ValueType::Vec4:
			return { .75f, .57f, 1.f, 1 };
		case sg::ValueType::Texture2D:
			return { .44f, .86f, .52f, 1 };
		}
		return { 1, 1, 1, 1 };
	}
	ImVec4 headingColor(sg::NodeKind kind) {
		if (outputNode(kind)) {
			return { 1.f, .74f, .40f, 1 };
		}
		if (kind == sg::NodeKind::Add || kind == sg::NodeKind::Multiply) {
			return { .71f, .66f, 1.f, 1 };
		}
		return { .62f, .86f, .95f, 1 };
	}
	auto findNode(sg::Graph& graph, NodeKey id) {
		return std::ranges::find(graph.nodes, id, &sg::Node::id);
	}
	auto findNode(const sg::Graph& graph, NodeKey id) {
		return std::ranges::find(graph.nodes, id, &sg::Node::id);
	}
	LinkKey linkKey(const sg::Link& link) {
		return { link.fromNode, link.fromPort, link.toNode, link.toPort };
	}
	bool occupiedOutput(const sg::Graph& graph) {
		return std::ranges::any_of(graph.nodes, [](const auto& node) { return outputNode(node.kind); });
	}
	sg::Graph withoutInput(const sg::Graph& graph, const sg::Link& link) {
		auto candidate = graph;
		std::erase_if(candidate.links, [&](const auto& existing) { return existing.toNode == link.toNode && existing.toPort == link.toPort; });
		return candidate;
	}
	void eraseNodes(sg::Graph& graph, const std::set<NodeKey>& nodes) {
		std::erase_if(graph.nodes, [&](const auto& node) { return nodes.contains(node.id); });
		std::erase_if(graph.links, [&](const auto& link) { return nodes.contains(link.fromNode) || nodes.contains(link.toNode); });
	}
	std::string uniqueParameter(const sg::Graph& graph, const std::string& original) {
		auto name = original;
		unsigned suffix = 1;
		while (std::ranges::any_of(graph.nodes, [&](const auto& node) { return node.kind == sg::NodeKind::Parameter && node.name == name; })) {
			name = original + "_" + std::to_string(suffix++);
		}
		return name;
	}
	struct EditorScope {
		ed::EditorContext* previous = ed::GetCurrentEditor();
		explicit EditorScope(ed::EditorContext* editor) {
			ed::SetCurrentEditor(editor);
		}
		~EditorScope() {
			ed::SetCurrentEditor(previous);
		}
	};
}

struct ShaderGraphCanvas::Impl {
	ed::EditorContext* editor = nullptr;
	uintptr_t nextWidgetId = 1;
	std::map<NodeKey, ed::NodeId> nodes;
	std::map<PinKey, ed::PinId> pins;
	std::map<LinkKey, ed::LinkId> links;
	std::map<NodeKey, ImVec2> positions;
	std::optional<NodeKey> pendingSelection;
	std::vector<NodeKey> pendingGroup;
	std::vector<NodeKey> selected;
	sg::Graph clipboard;
	std::optional<sg::Node> property;
	std::string filter;
	std::string error;
	ImVec2 insertion {};
	bool fit = true;
	unsigned pasteCount = 0;

	~Impl() {
		if (editor) {
			ed::DestroyEditor(editor);
		}
	}
	void initialize() {
		if (!editor) {
			ed::Config config;
			config.SettingsFile = nullptr;
			config.NavigateButtonIndex = ImGuiMouseButton_Middle;
			config.EnableSmoothZoom = true;
			editor = ed::CreateEditor(&config);
		}
	}
	template <typename Map, typename Key> auto widget(Map& map, const Key& key) {
		auto [it, inserted] = map.try_emplace(key);
		if (inserted) {
			it->second = typename Map::mapped_type(nextWidgetId++);
		}
		return it->second;
	}
	ed::NodeId nodeId(NodeKey id) {
		return widget(nodes, id);
	}
	ed::PinId pinId(NodeKey id, uint32_t port, bool output) {
		return widget(pins, PinKey { id, port, output });
	}
	std::optional<PinKey> findPin(ed::PinId pin) const {
		auto it = std::ranges::find_if(pins, [&](const auto& entry) { return entry.second == pin; });
		if (it == pins.end()) {
			return {};
		}
		return it->first;
	}
	std::optional<NodeKey> findWidgetNode(ed::NodeId node) const {
		auto it = std::ranges::find_if(nodes, [&](const auto& entry) { return entry.second == node; });
		if (it == nodes.end()) {
			return {};
		}
		return it->first;
	}
	void updateSelection(const sg::Graph& graph) {
		std::vector<ed::NodeId> selection(static_cast<size_t>(ed::GetSelectedObjectCount()));
		const int count = ed::GetSelectedNodes(selection.data(), static_cast<int>(selection.size()));
		selected.clear();
		for (int i = 0; i < count; ++i) {
			auto id = findWidgetNode(selection[i]);
			if (id && findNode(graph, *id) != graph.nodes.end()) {
				selected.push_back(*id);
			}
		}
	}
	void drawPin(const sg::Node& node, const sg::Port& port, bool output, float left, float width) {
		const auto color = typeColor(port.type);
		auto title = port.name + "  [" + label(port.type) + "]";
		const float marker = ImGui::GetTextLineHeight();
		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		if (output) {
			ImGui::SetCursorPosX(left + width - ImGui::CalcTextSize(title.c_str()).x - marker - spacing);
		}
		else {
			ImGui::SetCursorPosX(left);
		}
		ed::BeginPin(pinId(node.id, port.id, output), output ? ed::PinKind::Output : ed::PinKind::Input);
		ed::PinPivotAlignment(output ? ImVec2(1, .5f) : ImVec2(0, .5f));
		auto circle = [&]() {
			auto p = ImGui::GetCursorScreenPos();
			ImGui::Dummy({ marker, marker });
			ImGui::GetWindowDrawList()->AddCircleFilled({ p.x + marker * .5f, p.y + marker * .5f }, marker * .28f, ImGui::GetColorU32(color));
		};
		ImGui::BeginGroup();
		if (!output) {
			circle();
			ImGui::SameLine();
		}
		ImGui::TextColored(color, "%s", title.c_str());
		if (output) {
			ImGui::SameLine();
			circle();
		}
		ImGui::EndGroup();
		ed::EndPin();
	}
	void drawNode(const sg::Node& node, bool editable) {
		const auto id = nodeId(node.id);
		auto [pos, inserted] = positions.try_emplace(node.id, ImVec2(node.x, node.y));
		if (inserted) {
			ed::SetNodePosition(id, pos->second);
			pos->second = ed::GetNodePosition(id);
		}
		else if (!editable) {
			ed::SetNodePosition(id, pos->second);
		}
		ed::BeginNode(id);
		auto left = ImGui::GetCursorPosX();
		const auto title = label(node.kind);
		auto inputs = sg::inputs(node);
		auto outputs = sg::outputs(node);
		float width = ImGui::GetFontSize() * 15;
		auto extendWidth = [&](const auto& ports) {
			for (const auto& port : ports) {
				auto text = port.name + "  [" + label(port.type) + "]";
				width = std::max(width, ImGui::CalcTextSize(text.c_str()).x + ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.x);
			}
		};
		extendWidth(inputs);
		extendWidth(outputs);
		if (node.kind == sg::NodeKind::Parameter) {
			width = std::max(width, ImGui::CalcTextSize(node.name.c_str()).x);
		}
		ImGui::TextColored(headingColor(node.kind), "%s", title.c_str());
		ImGui::Dummy({ width, 1 });
		if (node.kind == sg::NodeKind::Parameter) {
			ImGui::TextDisabled("%s", node.name.c_str());
		}
		if (node.kind == sg::NodeKind::Constant) {
			ImGui::TextDisabled("%s", label(node.type).c_str());
		}
		ImGui::Spacing();
		for (const auto& port : inputs) {
			drawPin(node, port, false, left, width);
		}
		for (const auto& port : outputs) {
			drawPin(node, port, true, left, width);
		}
		ed::EndNode();
	}
	void drawLinks(const sg::Graph& graph) {
		std::set<LinkKey> rendered;
		for (const auto& link : graph.links) {
			if (!rendered.insert(linkKey(link)).second) {
				continue;
			}
			auto source = findNode(graph, link.fromNode);
			auto target = findNode(graph, link.toNode);
			if (source == graph.nodes.end() || target == graph.nodes.end()) {
				continue;
			}
			auto outputs = sg::outputs(*source);
			auto inputs = sg::inputs(*target);
			auto port = std::ranges::find(outputs, link.fromPort, &sg::Port::id);
			if (port == outputs.end() || std::ranges::find(inputs, link.toPort, &sg::Port::id) == inputs.end()) {
				continue;
			}
			ed::Link(widget(links, linkKey(link)), pinId(link.fromNode, link.fromPort, true), pinId(link.toNode, link.toPort, false),
				typeColor(port->type), 2.5f);
		}
	}
	bool createLink(sg::Graph& graph) {
		bool changed = false;
		if (ed::BeginCreate()) {
			ed::PinId first, second;
			if (ed::QueryNewLink(&first, &second) && first && second) {
				auto a = findPin(first);
				auto b = findPin(second);
				std::string issue;
				if (a && b && std::get<2>(*a) != std::get<2>(*b)) {
					if (!std::get<2>(*a)) {
						std::swap(a, b);
					}
					sg::Link link { std::get<0>(*a), std::get<1>(*a), std::get<0>(*b), std::get<1>(*b) };
					auto candidate = withoutInput(graph, link);
					if (sg::canConnect(candidate, link, issue)) {
						if (ed::AcceptNewItem(ImVec4(.42f, .85f, .65f, 1), 3.f)) {
							if (!std::ranges::any_of(graph.links, [&](const auto& existing) { return linkKey(existing) == linkKey(link); })) {
								candidate.links.push_back(link);
								graph.links = std::move(candidate.links);
								changed = true;
							}
							error.clear();
						}
					}
					else {
						ed::RejectNewItem(ImVec4(1, .38f, .37f, 1), 3.f);
					}
				}
				else {
					issue = "Connect an output to an input.";
					ed::RejectNewItem(ImVec4(1, .38f, .37f, 1), 3.f);
				}
				if (!issue.empty()) {
					error = std::move(issue);
				}
			}
		}
		ed::EndCreate();
		return changed;
	}
	bool deleteSelection(sg::Graph& graph) {
		bool changed = false;
		if (ed::BeginDelete()) {
			ed::LinkId link;
			while (ed::QueryDeletedLink(&link)) {
				auto it = std::ranges::find_if(links, [&](const auto& entry) { return entry.second == link; });
				if (it != links.end() && ed::AcceptDeletedItem()) {
					changed |= std::erase_if(graph.links, [&](const auto& entry) { return linkKey(entry) == it->first; }) > 0;
				}
			}
			ed::NodeId node;
			while (ed::QueryDeletedNode(&node)) {
				const auto id = findWidgetNode(node);
				if (id && ed::AcceptDeletedItem()) {
					eraseNodes(graph, { *id });
					changed = true;
				}
			}
		}
		ed::EndDelete();
		return changed;
	}
	void copy(const sg::Graph& graph) {
		clipboard.nodes.clear();
		clipboard.links.clear();
		pasteCount = 0;
		std::set<NodeKey> ids(selected.begin(), selected.end());
		for (const auto& node : graph.nodes) {
			if (ids.contains(node.id) && !outputNode(node.kind)) {
				clipboard.nodes.push_back(node);
			}
		}
		for (const auto& link : graph.links) {
			if (ids.contains(link.fromNode) && ids.contains(link.toNode)) {
				clipboard.links.push_back(link);
			}
		}
	}
	bool paste(sg::Graph& graph, ImVec2 offset) {
		if (clipboard.nodes.empty()) {
			return false;
		}
		auto candidate = graph;
		std::map<NodeKey, NodeKey> remap;
		std::vector<NodeKey> pasted;
		try {
			for (auto node : clipboard.nodes) {
				auto id = sg::nextNodeId(candidate);
				remap.emplace(node.id, id);
				node.id = id;
				node.x += offset.x;
				node.y += offset.y;
				if (node.kind == sg::NodeKind::Parameter) {
					node.name = uniqueParameter(candidate, node.name);
				}
				candidate.nodes.push_back(std::move(node));
				pasted.push_back(id);
			}
		} catch (const std::overflow_error& failure) {
			error = failure.what();
			return false;
		}
		for (auto link : clipboard.links) {
			if (remap.contains(link.fromNode) && remap.contains(link.toNode)) {
				link.fromNode = remap.at(link.fromNode);
				link.toNode = remap.at(link.toNode);
				candidate.links.push_back(link);
			}
		}
		graph = std::move(candidate);
		selected = std::move(pasted);
		// The new IDs are selected after their nodes are submitted on the next frame.
		pendingGroup = selected;
		return true;
	}
	bool palette(sg::Graph& graph) {
		bool changed = false;
		if (ImGui::BeginPopup("Add shader node")) {
			ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18);
			ImGui::InputTextWithHint("##filter", "Search nodes", &filter);
			const auto query = lower(filter);
			for (auto kind : kinds) {
				auto title = label(kind);
				if (lower(title).find(query) == std::string::npos && lower(std::string(sg::name(kind))).find(query) == std::string::npos) {
					continue;
				}
				const bool unavailable = outputNode(kind) && occupiedOutput(graph);
				ImGui::BeginDisabled(unavailable);
				if (ImGui::Selectable(title.c_str())) {
					try {
						auto node = sg::makeNode(kind, sg::nextNodeId(graph));
						node.x = insertion.x;
						node.y = insertion.y;
						if (kind == sg::NodeKind::Parameter) {
							node.name = uniqueParameter(graph, node.name);
						}
						pendingSelection = node.id;
						graph.nodes.push_back(std::move(node));
						changed = true;
					} catch (const std::overflow_error& failure) {
						error = failure.what();
					}
					ImGui::CloseCurrentPopup();
				}
				ImGui::EndDisabled();
				if (unavailable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
					ImGui::SetTooltip("Remove the existing output before adding another.");
				}
			}
			ImGui::EndPopup();
		}
		return changed;
	}
	bool recordPositions(sg::Graph& graph) {
		bool changed = false;
		for (auto& node : graph.nodes) {
			auto it = positions.find(node.id);
			if (it == positions.end()) {
				continue;
			}
			const auto current = ed::GetNodePosition(nodeId(node.id));
			if (std::isfinite(current.x) && std::isfinite(current.y) && (current.x != it->second.x || current.y != it->second.y)) {
				node.x = current.x;
				node.y = current.y;
				it->second = current;
				changed = true;
			}
		}
		return changed;
	}
	bool commitProperty(sg::Graph& graph) {
		if (!property) {
			return false;
		}
		auto& draft = *property;
		auto node = findNode(graph, draft.id);
		if (node == graph.nodes.end()) {
			return false;
		}
		if (draft.kind == node->kind && draft.name == node->name && draft.type == node->type && draft.texture == node->texture
			&& draft.value.x == node->value.x && draft.value.y == node->value.y && draft.value.z == node->value.z && draft.value.w == node->value.w) {
			return false;
		}
		std::string issue;
		if (draft.kind == sg::NodeKind::Parameter && (draft.name.empty() || std::ranges::any_of(graph.nodes, [&](const auto& other) {
				return other.id != node->id && other.kind == sg::NodeKind::Parameter && other.name == draft.name;
			}))) {
			issue = "Parameter name must be non-empty and unique.";
		}
		if (!std::isfinite(draft.value.x) || !std::isfinite(draft.value.y) || !std::isfinite(draft.value.z) || !std::isfinite(draft.value.w)) {
			issue = "Node values must be finite.";
		}
		if ((draft.type != node->type || draft.kind != node->kind) && issue.empty()) {
			auto candidate = graph;
			*findNode(candidate, node->id) = draft;
			for (const auto& link : graph.links) {
				if (link.fromNode == node->id || link.toNode == node->id) {
					auto check = withoutInput(candidate, link);
					if (!sg::canConnect(check, link, issue)) {
						break;
					}
				}
			}
		}
		if (!issue.empty()) {
			error = std::move(issue);
			draft = *node;
			return false;
		}
		draft.x = node->x;
		draft.y = node->y;
		*node = draft;
		error.clear();
		return true;
	}
};

ShaderGraphCanvas::ShaderGraphCanvas()
	: mImpl(std::make_unique<Impl>()) { }
ShaderGraphCanvas::~ShaderGraphCanvas() = default;

void ShaderGraphCanvas::reset() {
	auto clipboard = std::move(mImpl->clipboard);
	mImpl = std::make_unique<Impl>();
	mImpl->clipboard = std::move(clipboard);
}

void ShaderGraphCanvas::selectNode(uint32_t id) {
	mImpl->pendingSelection = id;
}

void ShaderGraphCanvas::finishEdits(sg::Graph& graph, const Change& changed) {
	auto& state = *mImpl;
	bool edited = state.commitProperty(graph);
	if (state.editor) {
		EditorScope scope(state.editor);
		edited |= state.recordPositions(graph);
	}
	if (edited) {
		changed("Finish shader graph edit");
	}
}

void ShaderGraphCanvas::drawCanvas(sg::Graph& graph, const Change& changed, bool editable) {
	auto& state = *mImpl;
	state.initialize();
	EditorScope scope(state.editor);
	ImGui::PushID(this);
	ImGui::BeginDisabled(!editable);
	const bool add = ImGui::Button("Add node");
	ImGui::SameLine();
	const bool fit = ImGui::Button("Fit");
	ImGui::SameLine();
	const bool copy = ImGui::Button("Copy");
	ImGui::SameLine();
	const bool paste = ImGui::Button("Paste");
	ImGui::SameLine();
	const bool duplicate = ImGui::Button("Duplicate");
	ImGui::SameLine();
	const bool remove = ImGui::Button("Delete");
	ImGui::EndDisabled();
	ImGui::TextDisabled("Wheel zoom | Middle drag pan | Right click to add | Ctrl+C / V / D");
	if (!state.error.empty()) {
		ImGui::TextColored({ 1, .58f, .50f, 1 }, "%s", state.error.c_str());
		ImGui::SameLine();
		if (ImGui::SmallButton("Dismiss")) {
			state.error.clear();
		}
	}
	else {
		ImGui::TextDisabled("Drag between ports to connect nodes.");
	}
	const auto mouse = ImGui::GetMousePos();
	const auto area = ImGui::GetContentRegionAvail();
	const auto origin = ImGui::GetCursorScreenPos();
	ed::EnableShortcuts(editable);
	ed::Begin("Shader graph canvas", ImVec2(std::max(80.f, area.x), std::max(110.f, area.y)));
	for (const auto& node : graph.nodes) {
		state.drawNode(node, editable);
	}
	state.drawLinks(graph);
	if (!state.pendingGroup.empty()) {
		ed::ClearSelection();
		for (auto id : state.pendingGroup) {
			if (findNode(graph, id) != graph.nodes.end()) {
				ed::SelectNode(state.nodeId(id), true);
			}
		}
		state.pendingGroup.clear();
		ed::NavigateToSelection();
	}
	if (state.pendingSelection && findNode(graph, *state.pendingSelection) != graph.nodes.end()) {
		ed::SelectNode(state.nodeId(*state.pendingSelection));
		ed::NavigateToSelection();
		state.pendingSelection.reset();
	}
	if (fit || state.fit) {
		ed::NavigateToContent();
		state.fit = false;
	}
	state.updateSelection(graph);
	const char* operation = nullptr;
	if (editable) {
		if (state.createLink(graph)) {
			operation = "Connect shader ports";
		}
		if (remove) {
			for (auto id : state.selected) {
				ed::DeleteNode(state.nodeId(id));
			}
			std::vector<ed::LinkId> selectedLinks(static_cast<size_t>(ed::GetSelectedObjectCount()));
			auto count = ed::GetSelectedLinks(selectedLinks.data(), static_cast<int>(selectedLinks.size()));
			for (int i = 0; i < count; ++i) {
				ed::DeleteLink(selectedLinks[i]);
			}
		}
		if (state.deleteSelection(graph)) {
			operation = "Delete shader selection";
		}
		bool requestedCopy = copy;
		bool requestedPaste = paste;
		bool requestedDuplicate = duplicate;
		bool requestedCut = false;
		if (ed::BeginShortcut()) {
			requestedCut = ed::AcceptCut();
			requestedCopy |= ed::AcceptCopy();
			requestedPaste |= ed::AcceptPaste();
			requestedDuplicate |= ed::AcceptDuplicate();
		}
		ed::EndShortcut();
		if (requestedCopy || requestedDuplicate || requestedCut) {
			state.copy(graph);
		}
		if (requestedCut && !state.clipboard.nodes.empty()) {
			std::set<NodeKey> ids;
			for (const auto& node : state.clipboard.nodes) {
				ids.insert(node.id);
			}
			eraseNodes(graph, ids);
			operation = "Cut shader nodes";
		}
		const float offset = 35.f * (state.pasteCount + 1);
		if ((requestedPaste || requestedDuplicate) && state.paste(graph, { offset, offset })) {
			++state.pasteCount;
			operation = requestedDuplicate ? "Duplicate shader nodes" : "Paste shader nodes";
		}
		const bool backgroundMenu = ed::ShowBackgroundContextMenu();
		const auto insert = backgroundMenu ? mouse : ImVec2(origin.x + area.x * .4f, origin.y + area.y * .3f);
		if (backgroundMenu || add) {
			state.insertion = ed::ScreenToCanvas(insert);
			state.filter.clear();
		}
		ed::Suspend();
		if (backgroundMenu || add) {
			ImGui::OpenPopup("Add shader node");
		}
		if (state.palette(graph)) {
			operation = "Add shader node";
		}
		ed::Resume();
	}
	ed::End();
	if (!editable) {
		for (const auto& [id, position] : state.positions) {
			ed::SetNodePosition(state.nodeId(id), position);
		}
	}
	if (editable && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && state.recordPositions(graph)) {
		if (!operation) {
			operation = "Move shader nodes";
		}
	}
	// Deleted IDs can be reused by the model. Allocate fresh widget IDs, including pins and links.
	std::erase_if(state.nodes, [&](const auto& entry) { return findNode(graph, entry.first) == graph.nodes.end(); });
	std::erase_if(state.positions, [&](const auto& entry) { return !state.nodes.contains(entry.first); });
	std::erase_if(state.pins, [&](const auto& entry) { return !state.nodes.contains(std::get<0>(entry.first)); });
	std::erase_if(state.links,
		[&](const auto& entry) { return !std::ranges::any_of(graph.links, [&](const auto& link) { return linkKey(link) == entry.first; }); });
	ImGui::PopID();
	if (operation) {
		changed(operation);
	}
}

void ShaderGraphCanvas::drawProperties(sg::Graph& graph, const Change& changed, bool editable) {
	auto& state = *mImpl;
	// A click on another canvas node can deactivate the field before the inspector is drawn.
	// Commit the previous edit before replacing its buffered controls.
	if (editable && state.property && (state.selected.size() != 1 || state.selected.front() != state.property->id)) {
		if (state.commitProperty(graph)) {
			changed("Edit shader node properties");
		}
	}
	if (state.selected.size() != 1) {
		state.property.reset();
		ImGui::TextDisabled(state.selected.empty() ? "Select a node to edit its properties." : "Multiple nodes selected.");
		return;
	}
	auto node = findNode(graph, state.selected.front());
	if (node == graph.nodes.end()) {
		state.property.reset();
		return;
	}
	if (!editable || !state.property || state.property->id != node->id) {
		state.property = *node;
	}
	auto& draft = *state.property;
	ImGui::PushID(static_cast<int>(node->id));
	ImGui::TextColored(headingColor(node->kind), "%s", label(node->kind).c_str());
	ImGui::TextDisabled("Node %u", node->id);
	if (node->kind == sg::NodeKind::UnlitOutput) {
		ImGui::TextWrapped("Forward shading | One color output.");
	}
	if (node->kind == sg::NodeKind::PbrOutput) {
		ImGui::TextWrapped("Deferred shading | Four G-buffer outputs.");
	}
	if (node->kind == sg::NodeKind::UnpackNormal) {
		ImGui::TextWrapped("Decodes a linear RGB normal map from [0, 1] to signed tangent-space XYZ in [-1, 1].");
	}
	ImGui::Separator();
	ImGui::BeginDisabled(!editable);
	bool commit = false;
	if (std::ranges::find(channelKinds, draft.kind) != channelKinds.end()) {
		ImGui::TextWrapped("Extracts one component of an RGBA value as a Float. Use linear mask textures for PBR inputs.");
		if (ImGui::BeginCombo("Channel", label(draft.kind).c_str())) {
			for (auto kind : channelKinds) {
				if (ImGui::Selectable(label(kind).c_str(), kind == draft.kind)) {
					draft.kind = kind;
					commit = true;
				}
			}
			ImGui::EndCombo();
		}
	}
	const bool parameter = node->kind == sg::NodeKind::Parameter;
	const bool constant = node->kind == sg::NodeKind::Constant;
	const bool binary = node->kind == sg::NodeKind::Add || node->kind == sg::NodeKind::Multiply;
	if (parameter) {
		const bool enter = ImGui::InputText("Name", &draft.name, ImGuiInputTextFlags_EnterReturnsTrue);
		commit |= enter || ImGui::IsItemDeactivatedAfterEdit();
	}
	if (parameter || constant || binary) {
		if (ImGui::BeginCombo("Type", label(draft.type).c_str())) {
			for (auto type : types) {
				if (!parameter && type == sg::ValueType::Texture2D) {
					continue;
				}
				if (ImGui::Selectable(label(type).c_str(), type == draft.type)) {
					draft.type = type;
					commit = true;
				}
			}
			ImGui::EndCombo();
		}
	}
	if (parameter && draft.type == sg::ValueType::Texture2D) {
		const bool enter = ImGui::InputText("Texture", &draft.texture, ImGuiInputTextFlags_EnterReturnsTrue);
		commit |= enter || ImGui::IsItemDeactivatedAfterEdit();
		if (editable && ImGui::BeginDragDropTarget()) {
			const auto* payload = ImGui::AcceptDragDropPayload("DND_TEXTURE_PATH");
			ImGui::EndDragDropTarget();
			if (payload && payload->DataSize > 1) {
				const std::string candidate(static_cast<const char*>(payload->Data), payload->DataSize - 1);
				if (RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().isFileExist(candidate)) {
					draft.texture = candidate;
					commit = true;
				}
				else {
					state.error = "Texture asset was not found.";
				}
			}
		}
	}
	else if (constant || parameter) {
		std::array<float, 4> values { draft.value.x, draft.value.y, draft.value.z, draft.value.w };
		switch (draft.type) {
		case sg::ValueType::Float:
			ImGui::DragFloat("Default", values.data(), .01f);
			break;
		case sg::ValueType::Vec2:
			ImGui::DragFloat2("Default", values.data(), .01f);
			break;
		case sg::ValueType::Vec3:
			ImGui::DragFloat3("Default", values.data(), .01f);
			break;
		case sg::ValueType::Vec4:
			ImGui::DragFloat4("Default", values.data(), .01f);
			break;
		case sg::ValueType::Texture2D:
			break;
		}
		draft.value = { values[0], values[1], values[2], values[3] };
		commit |= ImGui::IsItemDeactivatedAfterEdit();
	}
	if (commit && editable && state.commitProperty(graph)) {
		changed("Edit shader node properties");
	}
	ImGui::EndDisabled();
	ImGui::SeparatorText("Ports");
	for (const auto& port : sg::inputs(draft)) {
		ImGui::TextColored(typeColor(port.type), "In   %s [%s]", port.name.c_str(), label(port.type).c_str());
	}
	for (const auto& port : sg::outputs(draft)) {
		ImGui::TextColored(typeColor(port.type), "Out  %s [%s]", port.name.c_str(), label(port.type).c_str());
	}
	ImGui::PopID();
}
}
#endif
