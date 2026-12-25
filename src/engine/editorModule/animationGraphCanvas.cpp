#include "animationGraphCanvas.h"
#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "animationGraphEditorBase.h"
#include "mathModule/vector2.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace IKIGAI::EDITOR {
namespace {
	using Json = nlohmann::json;
	constexpr auto any = "@AnyState";
	struct Transition {
		std::string source {};
		size_t index = 0;
	};
	ImVec2 readPosition(const Json& data) {
		auto v = DATA::readDescriptor<MATH::Vector2f>(data);
		if (!std::isfinite(v.x) || !std::isfinite(v.y)) {
			throw std::invalid_argument("Invalid graph layout position");
		}
		return { v.x, v.y };
	}
	std::string transitionId(const std::string& source, size_t index) {
		return std::to_string(source.size()) + ":" + source + ":" + std::to_string(index);
	}
	std::string label(const Json& state) {
		if (state.contains("Animation")) {
			return state.at("Animation").get<std::string>();
		}
		auto& node = state.at("Node");
		if (node.is_string()) {
			return node.get<std::string>();
		}
		for (auto key : { "Blend", "Select", "Resource", "Blendspace1D", "Blendspace2D" }) {
			if (node.contains(key)) {
				return key;
			}
		}
		return "Composite";
	}
}
void AnimationGraphCanvas::validateLayout(const Json& document) {
	if (!document.contains("EditorLayout")) {
		return;
	}
	auto& layout = document.at("EditorLayout");
	if (!layout.is_object()) {
		throw std::invalid_argument("Expected EditorLayout object");
	}
	for (const auto& point : layout) {
		readPosition(point);
	}
}
void AnimationGraphCanvas::draw(AnimationGraphEditorBase& editor, const std::string& active) {
	const auto& graph = editor.mDocument.current();
	const auto& states = graph.at("States");
	std::map<std::string, ImVec2> positions;
	const bool skeletal = editor.mSkeletal;
	const auto layout = graph.find("EditorLayout");
	auto placeSaved = [&](const std::string& name) {
		if (layout == graph.end() || !layout->contains(name)) {
			return false;
		}
		positions[name] = readPosition(layout->at(name));
		return true;
	};
	if (skeletal && !placeSaved(any)) {
		positions[any] = { 22, 20 };
	}
	for (const auto& [name, state] : states.items()) {
		placeSaved(name);
	}
	// Alphabetical insertion must not put a new node on top of a hand-positioned one.
	int slot = 0;
	for (const auto& [name, state] : states.items()) {
		if (positions.contains(name)) {
			continue;
		}
		ImVec2 candidate;
		do {
			candidate = { 22.f + (slot % 3) * 218, 20.f + (slot / 3) * 110 + (skeletal ? 100 : 0) };
			++slot;
		} while (std::ranges::any_of(positions, [&](const auto& entry) {
			auto pos = entry.second;
			return std::abs(candidate.x - pos.x) < 200 && std::abs(candidate.y - pos.y) < 80;
		}));
		positions.emplace(name, candidate);
	}
	std::vector<NodeGraphEditor::Node> nodes;
	std::vector<NodeGraphEditor::Link> links;
	std::map<std::string, Transition> transitions;
	nodes.reserve(positions.size());
	const auto& initial = graph.at("InitialState");
	for (const auto& [name, position] : positions) {
		const bool anyState = name == any;
		const auto& parent = anyState ? graph : states.at(name);
		auto title = anyState ? std::string("Any State") : name;
		auto subtitle = anyState ? std::string("Global transitions") : label(parent);
		if (initial == name) {
			subtitle = "Initial state | " + subtitle;
		}
		std::vector<NodeGraphEditor::Port> ports;
		if (!anyState) {
			ports.push_back({ "in", "", "transition", NodeGraphEditor::Direction::Input });
		}
		ports.push_back({ "out", "", "transition", NodeGraphEditor::Direction::Output });
		nodes.push_back({ name, std::move(title), std::move(subtitle), position, std::move(ports), name == active });

		const auto list = parent.find(anyState ? "AnyState" : "Transitions");
		if (list == parent.end()) {
			continue;
		}
		for (size_t index = 0; index < list->size(); ++index) {
			const auto& target = list->at(index).at("Target").get_ref<const std::string&>();
			if (!states.contains(target)) {
				continue;
			}
			auto id = transitionId(name, index);
			transitions.emplace(id, Transition { name, index });
			auto description = name + " -> " + target + " (#" + std::to_string(index + 1) + ")";
			links.push_back({ std::move(id), { name, "out" }, { target, "in" }, std::move(description) });
		}
	}

	if (ImGui::SmallButton("Fit")) {
		mGraph.fitContent();
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Reset view")) {
		mGraph.resetCamera();
	}
	ImGui::TextDisabled("Wheel zoom   MMB pan   Drag output to state");
	ImGui::TextDisabled("Click a transition to edit it   Right-click for transition actions");

	std::string selectedTransition;
	if (editor.mSelectedTransition) {
		auto id = transitionId(editor.mSelectedState, *editor.mSelectedTransition);
		if (transitions.contains(id)) {
			selectedTransition = std::move(id);
		}
	}
	if (!selectedTransition.empty()) {
		if (mGraph.selectedLink() != selectedTransition) {
			mGraph.selectLink(selectedTransition);
		}
	}
	else if (mGraph.selectedNode() != editor.mSelectedState || !mGraph.selectedLink().empty()) {
		mGraph.selectNode(editor.mSelectedState);
	}
	NodeGraphEditor::Options options;
	options.editable = !editor.busy();
	options.connectToNodeBody = true;
	options.allowSelfLinks = true;
	options.removeNodes = false;
	options.drawArrows = true;
	options.drawLinkLabels = false;
	options.backgroundContext = false;
	const auto result = mGraph.draw("##state_canvas", nodes, links, options);
	if (result.clickedNode) {
		editor.selectState(*result.clickedNode);
	}
	else if (!mGraph.selectedLink().empty() && mGraph.selectedLink() != selectedTransition) {
		const auto edge = transitions.find(mGraph.selectedLink());
		if (edge != transitions.end()) {
			editor.selectState(edge->second.source);
			editor.selectTransition(edge->second.index);
		}
	}

	if (result.command && result.command->action == NodeGraphEditor::Action::Delete) {
		const auto edge = transitions.find(result.command->link);
		if (edge != transitions.end()) {
			editor.removeTransition(edge->second.source, edge->second.index);
			return;
		}
	}
	if (result.connected) {
		editor.connect(result.connected->source.node, result.connected->target.node);
		return;
	}
	if (result.moved && positions.contains(result.moved->node)) {
		positions.at(result.moved->node) = result.moved->position;
		auto next = graph;
		for (const auto& [name, position] : positions) {
			MATH::Vector2f value { position.x, position.y };
			next["EditorLayout"][name] = serde::serialize<Json>(value);
		}
		editor.record(std::move(next), true);
	}
}
}
#endif
