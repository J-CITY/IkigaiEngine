#include "animationGraphCanvas.h"

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "imgui.h"
#include <algorithm>
#include <map>

namespace IKIGAI::EDITOR {
void DrawAnimationGraphCanvas(const nlohmann::json& document, const std::string& selectedState,
	const std::function<std::string(const nlohmann::json&)>& labelForState, const std::function<void(const std::string&)>& selectState) {
	const auto& states = document.at("States");
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const float width = std::max(160.f, ImGui::GetContentRegionAvail().x);
	constexpr float nodeWidth = 150.f;
	constexpr float nodeHeight = 55.f;
	constexpr float columnStep = 205.f;
	constexpr float rowStep = 115.f;
	const int columns = std::max(1, static_cast<int>(width / columnStep));
	std::map<std::string, ImVec2> positions;
	int index = 0;
	for (const auto& [name, state] : states.items()) {
		positions[name] = ImVec2(origin.x + 8.f + (index % columns) * columnStep, origin.y + 12.f + (index / columns + 1) * rowStep);
		++index;
	}
	auto* drawList = ImGui::GetWindowDrawList();
	const ImVec2 anyStatePosition(origin.x + 8.f, origin.y + 12.f);
	for (const auto& transition : document.value("AnyState", nlohmann::json::array())) {
		const auto target = transition.value("Target", std::string());
		if (!positions.contains(target)) {
			continue;
		}
		const auto to = positions.at(target);
		drawList->AddLine(ImVec2(anyStatePosition.x + nodeWidth * .5f, anyStatePosition.y + nodeHeight), ImVec2(to.x + nodeWidth * .5f, to.y),
			IM_COL32(225, 180, 95, 210), 2.f);
	}
	for (const auto& [name, state] : states.items()) {
		for (const auto& transition : state.value("Transitions", nlohmann::json::array())) {
			const auto target = transition.value("Target", std::string());
			if (!positions.contains(target)) {
				continue;
			}
			const auto from = positions.at(name);
			const auto to = positions.at(target);
			drawList->AddLine(
				ImVec2(from.x + nodeWidth * .5f, from.y + nodeHeight), ImVec2(to.x + nodeWidth * .5f, to.y), IM_COL32(160, 175, 205, 220), 2.f);
		}
	}
	for (const auto& [name, state] : states.items()) {
		const auto position = positions.at(name);
		const bool selected = selectedState == name;
		const bool initial = document.value("InitialState", std::string()) == name;
		drawList->AddRectFilled(position, ImVec2(position.x + nodeWidth, position.y + nodeHeight),
			selected ? IM_COL32(65, 105, 160, 255) : IM_COL32(45, 50, 60, 255), 5.f);
		drawList->AddRect(position, ImVec2(position.x + nodeWidth, position.y + nodeHeight),
			initial ? IM_COL32(130, 220, 150, 255) : IM_COL32(105, 115, 130, 255), 5.f);
		drawList->AddText(ImVec2(position.x + 9.f, position.y + 7.f), IM_COL32_WHITE, name.c_str());
		const auto label = labelForState(state);
		drawList->AddText(ImVec2(position.x + 9.f, position.y + 29.f), IM_COL32(190, 205, 220, 255), label.c_str());
		ImGui::PushID(name.c_str());
		ImGui::SetCursorScreenPos(position);
		if (ImGui::InvisibleButton("state", { nodeWidth, nodeHeight })) {
			selectState(name);
		}
		ImGui::PopID();
	}
	if (document.contains("AnyState")) {
		drawList->AddRectFilled(anyStatePosition, ImVec2(anyStatePosition.x + nodeWidth, anyStatePosition.y + nodeHeight),
			selectedState == "@AnyState" ? IM_COL32(150, 100, 50, 255) : IM_COL32(80, 65, 50, 255), 5.f);
		drawList->AddText(ImVec2(anyStatePosition.x + 9.f, anyStatePosition.y + 18.f), IM_COL32_WHITE, "Any State");
		ImGui::SetCursorScreenPos(anyStatePosition);
		if (ImGui::InvisibleButton("any_state", { nodeWidth, nodeHeight })) {
			selectState("@AnyState");
		}
	}
	const int rows = (index + columns - 1) / columns;
	ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + (std::max(1, rows) + 1) * rowStep));
	ImGui::Dummy({ width, 1.f });
}
}
#endif
