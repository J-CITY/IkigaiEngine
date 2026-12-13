#include "spineAnimationEditor.h"

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "animationGraphCanvas.h"
#include "coreModule/ecs/components/spineStateGraph.h"
#include "coreModule/ecs/object.h"
#include "coreModule/gui/components/spriteComponent.h"
#include "editorRender.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace IKIGAI::EDITOR {
SpineAnimationEditor::SpineAnimationEditor() {
	mStatus = "Open a .spinegraph resource from File Browser";
	properties.emplace(
		"spine.resource", Property { UI::ValueType::String, [this] { return Json(mPath.empty() ? "No Spine graph selected" : mPath); }, {}, {} });
	properties.emplace("spine.status", Property { UI::ValueType::String, [this] { return Json(mStatus); }, {}, {} });
	commands.emplace("spine.save", Command { {}, [this](const Json&) { save(); } });
	commands.emplace("spine.reload", Command { {}, [this](const Json&) { reload(); } });
	commands.emplace("spine.undo", Command { {}, [this](const Json&) { undo(); } });
	commands.emplace("spine.redo", Command { {}, [this](const Json&) { redo(); } });
}

ECS::SpineComponent* SpineAnimationEditor::selectedComponent() const {
	const auto selected = EditorRender::GlobalState.mSelectObject;
	if (!selected) {
		return nullptr;
	}
	auto component = selected->getComponent<ECS::SpineComponent>();
	return component ? component.get() : nullptr;
}

bool SpineAnimationEditor::openResource(const std::string& path) {
	try {
		auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getLiveFile(path);
		if (!file || !file->isValid()) {
			throw std::runtime_error("Cannot read " + path);
		}
		auto document = Json::parse(file->readStr());
		auto descriptor = ECS::SpineStateGraph::compile(document);
		if (auto* component = selectedComponent();
			component && component->spine && component->skelPath == descriptor.SkeletonPath && component->atlasPath == descriptor.AtlasPath) {
			(void)ECS::SpineStateGraph::compile(document, component->spine.get());
		}
		beginDocument(path, std::move(document));
		selectState(mSavedDocument.at("InitialState").get<std::string>());
		return true;
	} catch (const std::exception& error) {
		mStatus = path + ": " + error.what();
		return false;
	}
}

void SpineAnimationEditor::reload() {
	if (!mPath.empty()) {
		openResource(mPath);
	}
}

void SpineAnimationEditor::save() {
	if (!hasDocument() || mPath.empty()) {
		return;
	}
	try {
		const auto& document = mHistory.at(mHistoryIndex);
		auto descriptor = ECS::SpineStateGraph::compile(document);
		if (auto* component = selectedComponent();
			component && component->spine && component->skelPath == descriptor.SkeletonPath && component->atlasPath == descriptor.AtlasPath) {
			(void)ECS::SpineStateGraph::compile(document, component->spine.get());
		}
		RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().writeTextAtomic(mPath, document.dump(2)).get();
		mSavedDocument = document;
		if (auto* component = selectedComponent(); component && component->graphPath == mPath) {
			component->reloadGraph();
		}
		mStatus = "Saved";
	} catch (const std::exception& error) {
		mStatus = std::string("Save rejected: ") + error.what();
	}
}

void SpineAnimationEditor::onDocumentChanged() {
	mSelectedTransition.reset();
	if (hasDocument() && !mHistory.at(mHistoryIndex).at("States").contains(mSelectedState)) {
		mSelectedState = mHistory.at(mHistoryIndex).value("InitialState", std::string());
	}
}

void SpineAnimationEditor::selectState(const std::string& name) {
	mSelectedState = name;
	mSelectedTransition.reset();
}

void SpineAnimationEditor::drawAssets() {
	ImGui::TextUnformatted("States");
	if (!hasDocument()) {
		return;
	}
	const auto& document = mHistory.at(mHistoryIndex);
	for (const auto& [name, state] : document.at("States").items()) {
		if (ImGui::Selectable(name.c_str(), mSelectedState == name)) {
			selectState(name);
		}
	}
	ImGui::InputText("##new_spine_state", &mNewStateName);
	ImGui::SameLine();
	if (ImGui::Button("Add state")) {
		if (mNewStateName.empty() || document.at("States").contains(mNewStateName)) {
			mStatus = "Enter a unique state name";
		}
		else {
			auto next = document;
			const auto animation = next.at("States").begin().value().value("Animation", std::string());
			next["States"][mNewStateName] = { { "Animation", animation }, { "Loop", true }, { "Transitions", Json::array() } };
			record(std::move(next));
			selectState(mNewStateName);
			mNewStateName.clear();
		}
	}
	ImGui::Separator();
	ImGui::TextUnformatted("Parameters");
	for (const auto& [name, value] : document.value("Parameters", Json::object()).items()) {
		ImGui::Text("%s = %s", name.c_str(), value.get<bool>() ? "true" : "false");
	}
	ImGui::InputText("##new_spine_parameter", &mNewParameterName);
	ImGui::SameLine();
	if (ImGui::Button("Add parameter")) {
		if (mNewParameterName.empty() || document.value("Parameters", Json::object()).contains(mNewParameterName)) {
			mStatus = "Enter a unique parameter name";
		}
		else {
			auto next = document;
			next["Parameters"][mNewParameterName] = false;
			record(std::move(next));
			mNewParameterName.clear();
		}
	}
}

void SpineAnimationEditor::drawGraph() {
	ImGui::TextUnformatted("Spine state graph");
	if (!hasDocument()) {
		return;
	}
	DrawAnimationGraphCanvas(
		mHistory.at(mHistoryIndex), mSelectedState, [](const Json& state) { return state.value("Animation", std::string()); },
		[this](const std::string& name) { selectState(name); });
}

void SpineAnimationEditor::drawDetails() {
	ImGui::TextUnformatted("Details");
	if (!hasDocument()) {
		return;
	}
	const auto& document = mHistory.at(mHistoryIndex);
	if (!document.at("States").contains(mSelectedState)) {
		return;
	}
	const auto& state = document.at("States").at(mSelectedState);
	ImGui::TextUnformatted(mSelectedState.c_str());
	if (ImGui::Button("Set initial")) {
		auto next = document;
		next["InitialState"] = mSelectedState;
		record(std::move(next));
	}
	ImGui::SameLine();
	if (ImGui::Button("Delete state")) {
		if (document.at("States").size() <= 1) {
			mStatus = "A graph needs at least one state";
		}
		else {
			auto next = document;
			next["States"].erase(mSelectedState);
			for (auto& [name, remaining] : next["States"].items()) {
				auto& transitions = remaining["Transitions"];
				Json kept = Json::array();
				for (const auto& transition : transitions) {
					if (transition.value("Target", std::string()) != mSelectedState) {
						kept.push_back(transition);
					}
				}
				transitions = std::move(kept);
			}
			if (next.value("InitialState", std::string()) == mSelectedState) {
				next["InitialState"] = next.at("States").begin().key();
			}
			record(std::move(next));
		}
		return;
	}
	ImGui::Separator();
	std::string animation = state.value("Animation", std::string());
	if (ImGui::InputText("Animation", &animation) && !animation.empty()) {
		auto next = document;
		next["States"][mSelectedState]["Animation"] = animation;
		record(std::move(next));
	}
	if (auto* component = selectedComponent(); component && component->spine && component->spine->_skeletonData) {
		if (ImGui::BeginCombo("Spine clip", animation.c_str())) {
			auto& animations = component->spine->_skeletonData->getAnimations();
			for (size_t index = 0; index < animations.size(); ++index) {
				const std::string name = animations[index]->getName().buffer();
				if (ImGui::Selectable(name.c_str(), animation == name)) {
					auto next = document;
					next["States"][mSelectedState]["Animation"] = name;
					record(std::move(next));
				}
			}
			ImGui::EndCombo();
		}
	}
	bool loop = state.value("Loop", true);
	if (ImGui::Checkbox("Loop", &loop)) {
		auto next = document;
		next["States"][mSelectedState]["Loop"] = loop;
		record(std::move(next));
	}
	ImGui::Separator();
	ImGui::TextUnformatted("Transitions");
	const auto transitions = state.value("Transitions", Json::array());
	for (size_t index = 0; index < transitions.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		const auto target = transitions[index].value("Target", std::string());
		if (ImGui::Selectable(target.c_str(), mSelectedTransition == index)) {
			mSelectedTransition = index;
		}
		ImGui::PopID();
	}
	if (ImGui::Button("Add transition")) {
		auto next = document;
		const auto target = next.at("States").begin().key();
		next["States"][mSelectedState]["Transitions"].push_back(
			{ { "Target", target }, { "Parameter", "" }, { "Equals", true }, { "MixTime", 0.15f } });
		record(std::move(next));
		mSelectedTransition = transitions.size();
	}
	if (!mSelectedTransition || *mSelectedTransition >= transitions.size()) {
		return;
	}
	const auto index = *mSelectedTransition;
	const auto transition = transitions.at(index);
	const auto target = transition.value("Target", std::string());
	if (ImGui::BeginCombo("Target", target.c_str())) {
		for (const auto& [name, candidate] : document.at("States").items()) {
			if (ImGui::Selectable(name.c_str(), target == name)) {
				auto next = document;
				next["States"][mSelectedState]["Transitions"][index]["Target"] = name;
				record(std::move(next));
				mSelectedTransition = index;
			}
		}
		ImGui::EndCombo();
	}
	const auto parameter = transition.value("Parameter", std::string());
	if (ImGui::BeginCombo("Parameter", parameter.empty() ? "Always" : parameter.c_str())) {
		if (ImGui::Selectable("Always", parameter.empty())) {
			auto next = document;
			next["States"][mSelectedState]["Transitions"][index]["Parameter"] = "";
			record(std::move(next));
			mSelectedTransition = index;
		}
		for (const auto& [name, value] : document.value("Parameters", Json::object()).items()) {
			if (ImGui::Selectable(name.c_str(), parameter == name)) {
				auto next = document;
				next["States"][mSelectedState]["Transitions"][index]["Parameter"] = name;
				record(std::move(next));
				mSelectedTransition = index;
			}
		}
		ImGui::EndCombo();
	}
	if (!parameter.empty()) {
		bool equals = transition.value("Equals", true);
		if (ImGui::Checkbox("Required value", &equals)) {
			auto next = document;
			next["States"][mSelectedState]["Transitions"][index]["Equals"] = equals;
			record(std::move(next));
			mSelectedTransition = index;
		}
	}
	float mixTime = transition.value("MixTime", 0.15f);
	if (ImGui::InputFloat("Mix time", &mixTime) && std::isfinite(mixTime) && mixTime >= 0.f) {
		auto next = document;
		next["States"][mSelectedState]["Transitions"][index]["MixTime"] = mixTime;
		record(std::move(next));
		mSelectedTransition = index;
	}
	if (ImGui::Button("Delete transition")) {
		auto next = document;
		auto& edited = next["States"][mSelectedState]["Transitions"];
		edited.erase(edited.begin() + static_cast<std::ptrdiff_t>(index));
		record(std::move(next));
	}
}

void SpineAnimationEditor::drawPreview() {
	ImGui::TextUnformatted("Scene preview");
	if (!hasDocument()) {
		return;
	}
	auto* component = selectedComponent();
	if (!component || component->graphPath != mPath) {
		ImGui::TextUnformatted("Select a SpineComponent using this graph in the scene.");
		return;
	}
	if (!component->graph) {
		ImGui::TextUnformatted("Graph is waiting for the next scene update.");
		return;
	}
	ImGui::Text("Current state: %s", component->graph->state().c_str());
	for (const auto& [name, value] : component->graph->parameters()) {
		bool edited = value;
		if (ImGui::Checkbox(name.c_str(), &edited)) {
			component->setGraphParameter(name, edited);
		}
	}
}
}
#endif
