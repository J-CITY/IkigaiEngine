#include "skeletalAnimationEditor.h"
#include "animationGraphCanvas.h"

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "coreModule/ecs/components/skeletalStateGraphComponent.h"
#include "coreModule/ecs/object.h"
#include "editorRender.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/skeletonStateGraphManager.h"
#include "skeletalModule/skeleton.h"
#include "skeletalModule/stateGraphDescriptor.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <map>
#include <serdepp/serde.hpp>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	using Json = nlohmann::json;

	std::string nodeLabel(const Json& node) {
		if (node.is_string()) {
			return node.get<std::string>();
		}
		if (node.is_object()) {
			for (const char* key : { "Resource", "Blend", "Select", "Blendspace1D" }) {
				if (node.contains(key)) {
					return key;
				}
			}
		}
		return "Composite";
	}
}

SkeletalAnimationEditor::SkeletalAnimationEditor() {
	mStatus = "Open a .stategraph resource from File Browser";
	properties.emplace(
		"animation.resource", Property { UI::ValueType::String, [this] { return Json(mPath.empty() ? "No state graph selected" : mPath); }, {}, {} });
	properties.emplace("animation.status", Property { UI::ValueType::String, [this] { return Json(mStatus); }, {}, {} });
	commands.emplace("animation.save", Command { {}, [this](const Json&) { save(); } });
	commands.emplace("animation.reload", Command { {}, [this](const Json&) { reload(); } });
	commands.emplace("animation.undo", Command { {}, [this](const Json&) { undo(); } });
	commands.emplace("animation.redo", Command { {}, [this](const Json&) { redo(); } });
}

bool SkeletalAnimationEditor::openResource(const std::string& path) {
	try {
		auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getLiveFile(path);
		if (!file || !file->isValid()) {
			throw std::runtime_error("Cannot read " + path);
		}
		auto document = Json::parse(file->readStr());
		(void)serde::deserialize<SKELETON::StateGraphDescriptor>(document);
		auto compiled = RESOURCES::SkeletonStateGraphLoader::CompileDocument(document);
		beginDocument(path, std::move(document));
		mCompiled = std::move(compiled);
		selectState(mSavedDocument.at("InitialState").get<std::string>());
		return true;
	} catch (const std::exception& error) {
		mStatus = path + ": " + error.what();
		return false;
	}
}

void SkeletalAnimationEditor::reload() {
	if (!mPath.empty()) {
		openResource(mPath);
	}
}

void SkeletalAnimationEditor::save() {
	if (!hasDocument() || mPath.empty()) {
		return;
	}
	try {
		const auto& document = mHistory.at(mHistoryIndex);
		// The typed descriptor checks the persisted contract. Keep the original JSON
		// document so metadata and expression shapes outside that contract survive.
		auto typedDocument = document;
		(void)serde::deserialize<SKELETON::StateGraphDescriptor>(typedDocument);
		auto compiled = RESOURCES::SkeletonStateGraphLoader::CompileDocument(document);
		RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().writeTextAtomic(mPath, document.dump(2)).get();
		mSavedDocument = document;
		mCompiled = std::move(compiled);
		mStatus = "Saved";
	} catch (const std::exception& error) {
		mStatus = std::string("Save rejected: ") + error.what();
	}
}

void SkeletalAnimationEditor::onDocumentChanged() {
	mSelectedTransition.reset();
	if (!mSelectedState.empty()) {
		selectState(mSelectedState);
	}
}

void SkeletalAnimationEditor::selectState(const std::string& name) {
	mSelectedState = name;
	mSelectedClip.clear();
	mSelectedTransition.reset();
	mWhenText.clear();
	mNodeText.clear();
	if (hasDocument() && name == "@AnyState") {
		mNodeText = mHistory.at(mHistoryIndex).value("AnyState", Json::array()).dump(2);
	}
	else if (hasDocument() && mHistory.at(mHistoryIndex).at("States").contains(name)) {
		mNodeText = mHistory.at(mHistoryIndex).at("States").at(name).at("Node").dump(2);
	}
}

void SkeletalAnimationEditor::selectClip(const std::string& name) {
	mSelectedClip = name;
	mSelectedState.clear();
	mSelectedTransition.reset();
}

void SkeletalAnimationEditor::selectTransition(size_t index) {
	mSelectedTransition = index;
	mWhenText = mHistory.at(mHistoryIndex).at("States").at(mSelectedState).at("Transitions").at(index).value("When", Json(true)).dump();
}

void SkeletalAnimationEditor::drawAssets() {
	ImGui::TextUnformatted("States");
	if (!hasDocument()) {
		return;
	}
	const auto document = mHistory.at(mHistoryIndex);
	if (ImGui::Selectable("Any State", mSelectedState == "@AnyState")) {
		selectState("@AnyState");
	}
	for (const auto& [name, state] : document.at("States").items()) {
		if (ImGui::Selectable(name.c_str(), mSelectedState == name)) {
			selectState(name);
		}
	}
	ImGui::InputText("##new_state", &mNewStateName);
	ImGui::SameLine();
	if (ImGui::Button("Add state")) {
		const auto& states = document.at("States");
		const auto& clips = document.at("Clips");
		if (mNewStateName.empty() || states.contains(mNewStateName) || clips.empty()) {
			mStatus = "Enter a unique state name and provide a clip";
		}
		else {
			const auto clip = clips.begin().key();
			auto next = mHistory.at(mHistoryIndex);
			next["States"][mNewStateName] = { { "Node", clip }, { "Clock", clip }, { "Transitions", Json::array() } };
			record(std::move(next));
			selectState(mNewStateName);
			mNewStateName.clear();
		}
	}
	ImGui::Separator();
	ImGui::TextUnformatted("Clips");
	for (const auto& [name, clip] : document.at("Clips").items()) {
		if (ImGui::Selectable(name.c_str(), mSelectedClip == name)) {
			selectClip(name);
		}
	}
	if (mCompiled && mCompiled->skeleton && ImGui::TreeNode("Skeleton")) {
		const auto& joints = mCompiled->skeleton->joints();
		std::function<void(int)> drawChildren = [&](int parentIndex) {
			for (size_t i = 0; i < joints.size(); ++i) {
				if (joints[i].parentIndex != parentIndex) {
					continue;
				}
				const bool hasChildren = std::any_of(
					joints.begin(), joints.end(), [i](const SKELETON::Joint& joint) { return joint.parentIndex == static_cast<int>(i); });
				const auto flags = hasChildren ? ImGuiTreeNodeFlags_None : ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
				const bool open = ImGui::TreeNodeEx(reinterpret_cast<void*>(i + 1), flags, "%s", joints[i].name.c_str());
				if (open && hasChildren) {
					drawChildren(static_cast<int>(i));
					ImGui::TreePop();
				}
			}
		};
		drawChildren(-1);
		ImGui::TreePop();
	}
}

void SkeletalAnimationEditor::drawGraph() {
	ImGui::TextUnformatted("State graph");
	if (!hasDocument()) {
		return;
	}
	DrawAnimationGraphCanvas(
		mHistory.at(mHistoryIndex), mSelectedState, [](const Json& state) { return nodeLabel(state.value("Node", Json())); },
		[this](const std::string& name) { selectState(name); });
}

void SkeletalAnimationEditor::drawDetails() {
	ImGui::TextUnformatted("Details");
	if (!hasDocument()) {
		return;
	}
	const auto document = mHistory.at(mHistoryIndex);
	if (!mSelectedClip.empty() && document.at("Clips").contains(mSelectedClip)) {
		const auto clip = document.at("Clips").at(mSelectedClip);
		ImGui::TextUnformatted(mSelectedClip.c_str());
		ImGui::TextWrapped("%s", clip.value("Path", std::string()).c_str());
		bool loop = clip.value("Loop", true);
		if (ImGui::Checkbox("Loop", &loop)) {
			auto next = mHistory.at(mHistoryIndex);
			next["Clips"][mSelectedClip]["Loop"] = loop;
			record(std::move(next));
		}
		float phase = clip.value("PhaseOffset", 0.f);
		if (ImGui::InputFloat("Phase offset", &phase) && std::isfinite(phase)) {
			auto next = mHistory.at(mHistoryIndex);
			next["Clips"][mSelectedClip]["PhaseOffset"] = phase;
			record(std::move(next));
		}
		for (const auto* field : { "RootMode", "RootMotion" }) {
			const bool rootMode = std::string_view(field) == "RootMode";
			const auto value = clip.value(field, std::string(rootMode ? "in-place" : "in-pose"));
			if (ImGui::BeginCombo(field, value.c_str())) {
				const auto choices = rootMode ? std::vector<std::string> { "in-place", "stairs", "flat", "traversal", "authored" }
											  : std::vector<std::string> { "in-pose", "extract" };
				for (const auto& choice : choices) {
					if (ImGui::Selectable(choice.c_str(), value == choice)) {
						auto next = mHistory.at(mHistoryIndex);
						next["Clips"][mSelectedClip][field] = choice;
						record(std::move(next));
					}
				}
				ImGui::EndCombo();
			}
		}
		ImGui::Separator();
		ImGui::TextUnformatted("Events");
		const auto events = clip.value("Events", Json::array());
		for (size_t i = 0; i < events.size(); ++i) {
			ImGui::PushID(static_cast<int>(i));
			auto eventName = events[i].value("Name", std::string());
			auto eventTime = events[i].value("Time", 0.f);
			auto eventValue = events[i].value("Value", 0.f);
			auto eventText = events[i].value("Text", std::string());
			bool interval = events[i].contains("EndTime") && events[i]["EndTime"].is_number();
			float endTime = interval ? events[i]["EndTime"].get<float>() : eventTime + .1f;
			bool edited = ImGui::InputText("Name", &eventName);
			edited |= ImGui::InputFloat("Time", &eventTime);
			edited |= ImGui::Checkbox("Interval", &interval);
			if (interval) {
				edited |= ImGui::InputFloat("End time", &endTime);
			}
			edited |= ImGui::InputFloat("Value", &eventValue);
			edited |= ImGui::InputText("Text", &eventText);
			if (edited && std::isfinite(eventTime) && std::isfinite(eventValue) && std::isfinite(endTime)) {
				auto next = mHistory.at(mHistoryIndex);
				auto& event = next["Clips"][mSelectedClip]["Events"][i];
				event["Name"] = eventName;
				event["Time"] = eventTime;
				event["Value"] = eventValue;
				event["Text"] = eventText;
				if (interval) {
					event["EndTime"] = endTime;
				}
				else {
					event.erase("EndTime");
				}
				record(std::move(next));
			}
			if (ImGui::Button("Remove event")) {
				auto next = mHistory.at(mHistoryIndex);
				auto& editedEvents = next["Clips"][mSelectedClip]["Events"];
				editedEvents.erase(editedEvents.begin() + static_cast<std::ptrdiff_t>(i));
				record(std::move(next));
				ImGui::PopID();
				return;
			}
			ImGui::PopID();
		}
		if (ImGui::Button("Add event")) {
			auto next = mHistory.at(mHistoryIndex);
			next["Clips"][mSelectedClip]["Events"].push_back({ { "Name", "Event" }, { "Time", 0.f } });
			record(std::move(next));
		}
		return;
	}
	if (mSelectedState == "@AnyState") {
		ImGui::TextUnformatted("Any State transitions");
		ImGui::InputTextMultiline("Transitions JSON", &mNodeText, ImVec2(-1.f, 180.f));
		if (ImGui::Button("Apply transitions")) {
			try {
				auto transitions = Json::parse(mNodeText);
				if (!transitions.is_array()) {
					throw std::runtime_error("AnyState transitions must be an array");
				}
				auto next = mHistory.at(mHistoryIndex);
				next["AnyState"] = std::move(transitions);
				record(std::move(next));
			} catch (const std::exception& error) {
				mStatus = error.what();
			}
		}
		for (const auto& transition : document.value("AnyState", Json::array())) {
			ImGui::TextWrapped("%s  when %s  blend %.2f s", transition.value("Target", std::string()).c_str(),
				transition.value("When", Json(true)).dump().c_str(), transition.value("BlendTime", 0.15f));
		}
		return;
	}
	if (mSelectedState.empty() || !document.at("States").contains(mSelectedState)) {
		return;
	}
	const auto state = document.at("States").at(mSelectedState);
	ImGui::TextUnformatted(mSelectedState.c_str());
	if (ImGui::Button("Set initial")) {
		auto next = mHistory.at(mHistoryIndex);
		next["InitialState"] = mSelectedState;
		record(std::move(next));
	}
	ImGui::SameLine();
	if (ImGui::Button("Delete state")) {
		if (document.at("States").size() <= 1) {
			mStatus = "A graph needs at least one state";
		}
		else {
			auto next = mHistory.at(mHistoryIndex);
			next["States"].erase(mSelectedState);
			for (auto& [name, remaining] : next["States"].items()) {
				if (remaining.contains("Transitions")) {
					auto& transitions = remaining["Transitions"];
					Json kept = Json::array();
					for (const auto& transition : transitions) {
						if (transition.value("Target", std::string()) != mSelectedState) {
							kept.push_back(transition);
						}
					}
					transitions = std::move(kept);
				}
			}
			if (next.contains("AnyState")) {
				Json kept = Json::array();
				for (const auto& transition : next["AnyState"]) {
					if (transition.value("Target", std::string()) != mSelectedState) {
						kept.push_back(transition);
					}
				}
				next["AnyState"] = std::move(kept);
			}
			if (next.value("InitialState", std::string()) == mSelectedState) {
				next["InitialState"] = next["States"].begin().key();
			}
			record(std::move(next));
			selectState(mHistory.at(mHistoryIndex).at("InitialState").get<std::string>());
		}
		return;
	}
	ImGui::Separator();
	ImGui::Text("Node: %s", nodeLabel(state.value("Node", Json())).c_str());
	ImGui::InputTextMultiline("Node JSON", &mNodeText, ImVec2(-1.f, 115.f));
	if (ImGui::Button("Apply node")) {
		try {
			auto next = mHistory.at(mHistoryIndex);
			next["States"][mSelectedState]["Node"] = Json::parse(mNodeText);
			record(std::move(next));
		} catch (const std::exception& error) {
			mStatus = error.what();
		}
	}
	bool inertialize = state.value("Inertialize", false);
	if (ImGui::Checkbox("Inertialize incoming transitions", &inertialize)) {
		auto next = mHistory.at(mHistoryIndex);
		next["States"][mSelectedState]["Inertialize"] = inertialize;
		record(std::move(next));
	}
	const auto clock = state.value("Clock", std::string());
	if (ImGui::BeginCombo("Clock clip", clock.c_str())) {
		for (const auto& [name, clip] : document.at("Clips").items()) {
			if (ImGui::Selectable(name.c_str(), clock == name)) {
				auto next = mHistory.at(mHistoryIndex);
				next["States"][mSelectedState]["Clock"] = name;
				record(std::move(next));
			}
		}
		ImGui::EndCombo();
	}
	if (state.at("Node").is_string()) {
		for (const auto& [name, clip] : document.at("Clips").items()) {
			if (ImGui::Selectable(name.c_str(), state.at("Node") == name)) {
				auto next = mHistory.at(mHistoryIndex);
				next["States"][mSelectedState]["Node"] = name;
				next["States"][mSelectedState]["Clock"] = name;
				record(std::move(next));
				mNodeText = Json(name).dump();
			}
		}
	}
	ImGui::Separator();
	ImGui::TextUnformatted("Transitions");
	const auto transitions = state.value("Transitions", Json::array());
	for (size_t i = 0; i < transitions.size(); ++i) {
		const auto target = transitions[i].value("Target", std::string());
		ImGui::PushID(static_cast<int>(i));
		if (ImGui::Selectable(target.c_str(), mSelectedTransition == i)) {
			selectTransition(i);
		}
		ImGui::PopID();
	}
	if (ImGui::Button("Add transition")) {
		const auto target = document.at("States").begin().key();
		auto next = mHistory.at(mHistoryIndex);
		next["States"][mSelectedState]["Transitions"].push_back({ { "Target", target }, { "When", true }, { "BlendTime", 0.15f } });
		record(std::move(next));
		selectTransition(transitions.size());
	}
	if (!mSelectedTransition || *mSelectedTransition >= transitions.size()) {
		return;
	}
	const size_t selected = *mSelectedTransition;
	const auto transition = transitions.at(selected);
	if (ImGui::BeginCombo("Target", transition.value("Target", std::string()).c_str())) {
		for (const auto& [name, candidate] : document.at("States").items()) {
			if (ImGui::Selectable(name.c_str(), transition.value("Target", std::string()) == name)) {
				auto next = mHistory.at(mHistoryIndex);
				next["States"][mSelectedState]["Transitions"][selected]["Target"] = name;
				record(std::move(next));
			}
		}
		ImGui::EndCombo();
	}
	float blendTime = transition.value("BlendTime", 0.15f);
	if (ImGui::InputFloat("Blend time", &blendTime) && std::isfinite(blendTime) && blendTime >= 0.f) {
		auto next = mHistory.at(mHistoryIndex);
		next["States"][mSelectedState]["Transitions"][selected]["BlendTime"] = blendTime;
		record(std::move(next));
	}
	ImGui::InputText("When (JSON)", &mWhenText);
	if (ImGui::IsItemDeactivatedAfterEdit()) {
		try {
			auto next = mHistory.at(mHistoryIndex);
			next["States"][mSelectedState]["Transitions"][selected]["When"] = Json::parse(mWhenText);
			record(std::move(next));
		} catch (const std::exception& error) {
			mStatus = error.what();
		}
	}
	if (ImGui::Button("Delete transition")) {
		auto next = mHistory.at(mHistoryIndex);
		auto& editedTransitions = next["States"][mSelectedState]["Transitions"];
		editedTransitions.erase(editedTransitions.begin() + static_cast<std::ptrdiff_t>(selected));
		record(std::move(next));
		mSelectedTransition.reset();
	}
}

void SkeletalAnimationEditor::drawPreview() {
	ImGui::TextUnformatted("Scene preview");
	if (!hasDocument()) {
		return;
	}
	const auto selected = EditorRender::GlobalState.mSelectObject;
	if (!selected) {
		ImGui::TextUnformatted("Select a character with SkeletalStateGraphComponent in the scene.");
		return;
	}
	auto component = selected->getComponent<ECS::SkeletalStateGraphComponent>();
	if (!component || component->settings.Graph != mPath || !component->instance || !component->instance->runtime()) {
		ImGui::TextUnformatted("Selected character does not run this state graph.");
		return;
	}
	auto* runtime = component->instance->runtime();
	ImGui::Text("Current: %s", runtime->state().c_str());
	ImGui::SameLine();
	ImGui::Text("Previous: %s", runtime->previousState().c_str());
	ImGui::Text("Time: %.2f s   Blend: %.2f", runtime->stateTime(), runtime->blendWeight());
	ImGui::TextWrapped("Last transition: %s", runtime->lastTransitionText().c_str());
	bool paused = component->paused;
	if (ImGui::Checkbox("Pause preview", &paused)) {
		component->paused = paused;
	}
	const auto& activeState = runtime->activeState();
	if (mCompiled && activeState.clockClipIndex < runtime->ir().clips.size()) {
		const auto& clipMeta = runtime->ir().clips[activeState.clockClipIndex];
		const auto clip = mCompiled->clips.find(clipMeta.name);
		if (clip != mCompiled->clips.end() && clip->second->ticksPerSecond > 0) {
			const float duration = clip->second->durationInTicks / clip->second->ticksPerSecond;
			if (duration > 0.f) {
				const auto clock = runtime->clockTime();
				ImGui::Text("%s  %.2f / %.2f s", clipMeta.name.c_str(), clock, duration);
				const float progress = std::clamp(clock / duration, 0.f, 1.f);
				ImGui::ProgressBar(progress, ImVec2(-1.f, 20.f), "");
				const auto left = ImGui::GetItemRectMin();
				const auto right = ImGui::GetItemRectMax();
				for (const auto& event : clipMeta.events) {
					const float x = left.x + std::clamp(event.timeSeconds / duration, 0.f, 1.f) * (right.x - left.x);
					ImGui::GetWindowDrawList()->AddLine(ImVec2(x, left.y), ImVec2(x, right.y), IM_COL32(255, 215, 90, 255), 2.f);
				}
			}
		}
	}
	ImGui::Separator();
	for (const auto& [name, slot] : runtime->ir().curveSlots) {
		ImGui::Text("Curve.%s  %.3f", name.c_str(), runtime->curve(slot));
	}
	if (ImGui::BeginTable("parameters", 2)) {
		for (const auto& parameter : runtime->parameters()) {
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(parameter.name.c_str());
			ImGui::TableNextColumn();
			const auto value = runtime->environment()->getValue(parameter.name);
			std::visit(
				[](auto typed) {
					if constexpr (std::is_same_v<decltype(typed), bool>) {
						ImGui::TextUnformatted(typed ? "true" : "false");
					}
					else {
						ImGui::Text("%g", static_cast<double>(typed));
					}
				},
				value);
		}
		ImGui::EndTable();
	}
}
}
#endif
