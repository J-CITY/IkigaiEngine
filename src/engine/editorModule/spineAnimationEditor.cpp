#include "spineAnimationEditor.h"

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "coreModule/ecs/components/spineStateGraph.h"
#include "coreModule/ecs/object.h"
#include "coreModule/gui/components/spriteComponent.h"
#include "editorRender.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "renderModule/spine/spineDrawable.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace IKIGAI::EDITOR {
SpineAnimationEditor::SpineAnimationEditor()
	: AnimationGraphEditorBase("spine.", ".spinegraph") { }
SpineAnimationEditor::~SpineAnimationEditor() = default;
SpineAnimationEditor::Json SpineAnimationEditor::newGraph() const {
	return { { "Version", 1 }, { "SkeletonPath", "" }, { "AtlasPath", "" }, { "InitialState", "Idle" }, { "Parameters", Json::object() },
		{ "States", { { "Idle", { { "Animation", "idle" }, { "Loop", true } } } } } };
}
void SpineAnimationEditor::compile(const Json& graph) {
	auto descriptor = ECS::SpineStateGraph::compile(graph);
	if (auto* component = selectedComponent();
		component && component->spine && component->skelPath == descriptor.SkeletonPath && component->atlasPath == descriptor.AtlasPath) {
		(void)ECS::SpineStateGraph::compile(graph, component->spine.get());
	}
}
void SpineAnimationEditor::onSaved() {
	if (auto* component = selectedComponent(); component && component->graphPath == mDocument.path()) {
		component->reloadGraph();
	}
}
void SpineAnimationEditor::invalidate() {
	mRuntime.reset();
	mController.reset();
}
void SpineAnimationEditor::startPreview() {
	const auto& graph = mDocument.current();
	auto controller = std::make_unique<RENDER::SPINE::SpineController>();
	// Pose inspection only needs region data. Avoid uploading textures or borrowing a scene controller.
	auto atlas = ResourceDocument::read(graph.at("AtlasPath").get<std::string>());
	auto json = ResourceDocument::read(graph.at("SkeletonPath").get<std::string>());
	controller->_atlas = new spine::Atlas(atlas.c_str(), static_cast<int>(atlas.size()), "", nullptr, false);
	spine::SkeletonJson reader(controller->_atlas);
	controller->_skeletonData = reader.readSkeletonData(json.c_str());
	if (!controller->_skeletonData) {
		throw std::runtime_error(reader.getError().buffer());
	}
	auto descriptor = ECS::SpineStateGraph::compile(graph, controller.get());
	controller->_drawable = new RENDER::SPINE::SkeletonDrawable(controller->_skeletonData);
	auto runtime = std::make_unique<ECS::SpineStateGraph>();
	runtime->start(std::move(descriptor), *controller);
	mController = std::move(controller);
	mRuntime = std::move(runtime);
	mActiveState = mRuntime->state();
}
ECS::SpineComponent* SpineAnimationEditor::selectedComponent() const {
	const auto selected = EditorRender::GlobalState.mSelectObject;
	if (!selected) {
		return nullptr;
	}
	auto component = selected->getComponent<ECS::SpineComponent>();
	return component ? component.get() : nullptr;
}

void SpineAnimationEditor::drawAssets() {
	ImGui::TextUnformatted("States");
	if (!hasDocument()) {
		return;
	}
	const auto document = mDocument.current();
	for (auto field : { "SkeletonPath", "AtlasPath" }) {
		auto value = document.at(field).get<std::string>();
		if (ImGui::InputText(field, &value)) {
			auto next = mDocument.current();
			next[field] = value;
			record(std::move(next));
		}
	}
	for (const auto& [name, state] : document.at("States").items()) {
		if (ImGui::Selectable(name.c_str(), mSelectedState == name)) {
			selectState(name);
		}
	}
	ImGui::SetNextItemWidth(-1);
	ImGui::InputTextWithHint("##new_spine_state", "State name", &mNewStateName);
	if (ImGui::Button("Add state")) {
		if (mNewStateName.empty() || mNewStateName == "@AnyState" || document.at("States").contains(mNewStateName)) {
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
	drawParameters();
}
void SpineAnimationEditor::drawDetails() {
	ImGui::TextUnformatted("Details");
	if (!hasDocument()) {
		return;
	}
	const auto document = mDocument.current();
	if (!document.at("States").contains(mSelectedState)) {
		return;
	}
	const auto& state = document.at("States").at(mSelectedState);
	auto previous = mSelectedState;
	drawStateActions();
	if (previous != mSelectedState) {
		return;
	}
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
	drawTransitions();
}
void SpineAnimationEditor::drawPreview() {
	mPreviewDrawn = true;
	if (!mRuntime) {
		ImGui::TextDisabled("Play to inspect the Spine draft without modifying a character.");
		return;
	}
	if (!mPaused) {
		mRuntime->update(std::min(.1f, ImGui::GetIO().DeltaTime), *mController);
	}
	mActiveState = mRuntime->state();
	if (!ImGui::BeginTable("spine_preview", 2, ImGuiTableFlags_Resizable)) {
		return;
	}
	ImGui::TableNextRow();
	ImGui::TableNextColumn();
	auto& bones = mController->_drawable->getSkeleton()->getBones();
	std::vector<ImVec2> points;
	std::vector<int> parents;
	for (size_t i = 0; i < bones.size(); ++i) {
		auto* bone = bones[i];
		points.emplace_back(bone->getWorldX(), -bone->getWorldY());
		parents.push_back(bone->getParent() ? bone->getParent()->getData().getIndex() : -1);
	}
	drawPose(points, parents);
	ImGui::TableNextColumn();
	ImGui::Text("State: %s   Clip: %s", mActiveState.c_str(), mController->currentAnimation.c_str());
	if (ImGui::Button(mPaused ? "Resume" : "Pause")) {
		mPaused = !mPaused;
	}
	for (const auto& [name, value] : mRuntime->parameters()) {
		bool v = value;
		if (ImGui::Checkbox(name.c_str(), &v)) {
			mRuntime->setParameter(name, v);
		}
	}
	ImGui::EndTable();
}
}
#endif
