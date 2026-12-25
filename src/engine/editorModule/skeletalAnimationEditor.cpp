#include "skeletalAnimationEditor.h"
#include "animationGraphCanvas.h"

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "coreModule/ecs/object.h"
#include "editorRender.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/skeletonStateGraphManager.h"
#include "skeletalModule/animationTransform.h"
#include "skeletalModule/skeleton.h"
#include "skeletalModule/stateGraphDescriptor.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <magic_enum.hpp>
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

SkeletalAnimationEditor::SkeletalAnimationEditor()
	: AnimationGraphEditorBase("animation.", ".stategraph") { }
SkeletalAnimationEditor::Json SkeletalAnimationEditor::newGraph() const {
	return { { "Version", 2 }, { "SkeletonPath", "" }, { "InitialState", "Idle" }, { "Parameters", Json::object() },
		{ "Clips", { { "Idle", { { "Path", "" } } } } }, { "States", { { "Idle", { { "Node", "Idle" }, { "Clock", "Idle" } } } } } };
}
void SkeletalAnimationEditor::compile(const Json& graph) {
	for (auto& [name, clip] : graph.at("Clips").items()) {
		if (clip.at("Path").get<std::string>().empty()) {
			throw std::invalid_argument("Choose a path for clip " + name);
		}
	}
	mCompiled = RESOURCES::SkeletonStateGraphLoader::CompileDocument(graph);
}
void SkeletalAnimationEditor::invalidate() {
	mRuntime.reset();
	mLastEvent.clear();
}
void SkeletalAnimationEditor::startPreview() {
	mRuntime = std::make_unique<SKELETON::StateGraphRuntime>(mCompiled, std::make_shared<UTILS::Environment>());
	mRuntime->update(0);
	mActiveState = mRuntime->state();
}
void SkeletalAnimationEditor::selectionChanged() {
	mSelectedClip.clear();
	if (mCompiled && hasDocument()
		&& std::ranges::find(mCompiled->dependencies, mDocument.current().at("SkeletonPath").get<std::string>()) == mCompiled->dependencies.end()) {
		mCompiled.reset();
	}
	mNodeText.clear();
	if (hasDocument() && mDocument.current().at("States").contains(mSelectedState)) {
		mNodeText = mDocument.current().at("States").at(mSelectedState).at("Node").dump(2);
	}
}
void SkeletalAnimationEditor::selectClip(const std::string& name) {
	mSelectedClip = name;
	mSelectedState.clear();
	mSelectedTransition.reset();
}
void SkeletalAnimationEditor::drawAssets() {
	ImGui::TextUnformatted("States");
	if (!hasDocument()) {
		return;
	}
	const auto document = mDocument.current();

	auto path = document.at("SkeletonPath").get<std::string>();
	if (ImGui::InputText("Skeleton", &path)) {
		auto next = document;
		next["SkeletonPath"] = path;
		mCompiled.reset();
		record(std::move(next));
	}
	if (ImGui::Selectable("Any State", mSelectedState == "@AnyState")) {
		selectState("@AnyState");
	}
	for (const auto& [name, state] : document.at("States").items()) {
		if (ImGui::Selectable(name.c_str(), mSelectedState == name)) {
			selectState(name);
		}
	}
	ImGui::SetNextItemWidth(-1);
	ImGui::InputTextWithHint("##new_state", "State name", &mNewStateName);
	if (ImGui::Button("Add state")) {
		const auto& states = document.at("States");
		const auto& clips = document.at("Clips");
		if (mNewStateName.empty() || mNewStateName == "@AnyState" || states.contains(mNewStateName) || clips.empty()) {
			mStatus = "Enter a unique state name and provide a clip";
		}
		else {
			const auto clip = clips.begin().key();
			auto next = mDocument.current();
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
	ImGui::SetNextItemWidth(-1);
	ImGui::InputTextWithHint("##clip", "Clip name", &mNewClip);
	if (ImGui::Button("Add clip")) {
		if (mNewClip.empty() || document.at("Clips").contains(mNewClip)) {
			mStatus = "Enter a unique clip name";
		}
		else {
			auto next = document;
			next["Clips"][mNewClip] = { { "Path", "" } };
			record(std::move(next));
			selectClip(mNewClip);
			mNewClip.clear();
		}
	}
	drawParameters();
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

void SkeletalAnimationEditor::drawDetails() {
	ImGui::TextUnformatted("Details");
	if (!hasDocument()) {
		return;
	}
	drawLayers();
	const auto document = mDocument.current();
	if (!mSelectedClip.empty() && document.at("Clips").contains(mSelectedClip)) {
		const auto clip = document.at("Clips").at(mSelectedClip);
		ImGui::TextUnformatted(mSelectedClip.c_str());
		auto path = clip.at("Path").get<std::string>();
		if (ImGui::InputText("Clip path", &path)) {
			auto next = document;
			next["Clips"][mSelectedClip]["Path"] = path;
			record(std::move(next));
		}
		if (document.at("Clips").size() > 1 && ImGui::Button("Remove clip")) {
			auto next = document;
			next["Clips"].erase(mSelectedClip);
			record(std::move(next));
			selectState(document.at("InitialState").get<std::string>());
			return;
		}

		bool loop = clip.value("Loop", true);
		if (ImGui::Checkbox("Loop", &loop)) {
			auto next = mDocument.current();
			next["Clips"][mSelectedClip]["Loop"] = loop;
			record(std::move(next));
		}
		float phase = clip.value("PhaseOffset", 0.f);
		if (ImGui::InputFloat("Phase offset", &phase) && std::isfinite(phase)) {
			auto next = mDocument.current();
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
						auto next = mDocument.current();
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
				auto next = mDocument.current();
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
				auto next = mDocument.current();
				auto& editedEvents = next["Clips"][mSelectedClip]["Events"];
				editedEvents.erase(editedEvents.begin() + static_cast<std::ptrdiff_t>(i));
				record(std::move(next));
				ImGui::PopID();
				return;
			}
			ImGui::PopID();
		}
		if (ImGui::Button("Add event")) {
			auto next = mDocument.current();
			next["Clips"][mSelectedClip]["Events"].push_back({ { "Name", "Event" }, { "Time", 0.f } });
			record(std::move(next));
		}
		return;
	}
	if (mSelectedState == "@AnyState") {
		drawTransitions();
		return;
	}
	if (!document.at("States").contains(mSelectedState)) {
		return;
	}
	auto previous = mSelectedState;
	drawStateActions();
	if (previous != mSelectedState) {
		return;
	}
	const auto state = document.at("States").at(mSelectedState);
	auto node = state.at("Node");
	bool changed = false;
	drawBlend(node, document, changed);
	if (changed) {
		auto next = mDocument.current();
		next["States"][mSelectedState]["Node"] = node;
		if (node.is_string()) {
			next["States"][mSelectedState]["Clock"] = node;
		}
		record(std::move(next));
		mNodeText = node.dump(2);
	}
	if (ImGui::TreeNode("Advanced expression")) {
		ImGui::Text("Node: %s", nodeLabel(state.value("Node", Json())).c_str());
		ImGui::InputTextMultiline("Node JSON", &mNodeText, ImVec2(-1.f, 115.f));
		if (ImGui::Button("Apply node")) {
			try {
				auto next = mDocument.current();
				next["States"][mSelectedState]["Node"] = Json::parse(mNodeText);
				record(std::move(next));
			} catch (const std::exception& error) {
				mStatus = error.what();
			}
		}
		ImGui::TreePop();
	}
	bool inertialize = state.value("Inertialize", false);
	if (ImGui::Checkbox("Inertialize incoming transitions", &inertialize)) {
		auto next = mDocument.current();
		next["States"][mSelectedState]["Inertialize"] = inertialize;
		record(std::move(next));
	}
	const auto clock = state.value("Clock", std::string());
	if (ImGui::BeginCombo("Clock clip", clock.c_str())) {
		for (const auto& [name, clip] : document.at("Clips").items()) {
			if (ImGui::Selectable(name.c_str(), clock == name)) {
				auto next = mDocument.current();
				next["States"][mSelectedState]["Clock"] = name;
				record(std::move(next));
			}
		}
		ImGui::EndCombo();
	}
	drawTransitions();
}

void SkeletalAnimationEditor::drawBlend(Json& node, const Json& graph, bool& changed) {
	const auto& clips = graph.at("Clips");
	if (clips.empty()) {
		return;
	}
	auto choose = [&](const char* id, Json& value) {
		auto text = nodeLabel(value);
		if (ImGui::BeginCombo(id, text.c_str())) {
			for (const auto& [name, clip] : clips.items()) {
				if (ImGui::Selectable(name.c_str(), value == name)) {
					value = name;
					changed = true;
				}
			}
			ImGui::EndCombo();
		}
	};
	bool blend = node.is_object() && node.contains("Blend") && node.at("Blend").is_array() && node.at("Blend").size() == 2 && node.contains("Weight");
	if (!blend) {
		choose("Clip", node);
		if (ImGui::Button("Blend two poses")) {
			node = Json { { "Blend", Json::array({ node, clips.begin().key() }) }, { "Weight", .5f } };
			changed = true;
		}
		return;
	}
	choose("Pose A", node["Blend"][0]);
	choose("Pose B", node["Blend"][1]);
	auto& weight = node["Weight"];
	if (weight.is_number()) {
		float value = weight.get<float>();
		if (ImGui::SliderFloat("Weight", &value, 0, 1)) {
			weight = value;
			changed = true;
		}
	}
	if (ImGui::BeginCombo("Weight source", weight.dump().c_str())) {
		if (ImGui::Selectable("Constant")) {
			weight = .5f;
			changed = true;
		}
		for (const auto& [name, p] : graph.at("Parameters").items()) {
			if ((p.at("Type") == "float" || p.at("Type") == "int") && ImGui::Selectable(name.c_str())) {
				weight = name;
				changed = true;
			}
		}
		ImGui::EndCombo();
	}
	if (ImGui::Button("Use pose A only")) {
		auto a = node["Blend"][0];
		node = std::move(a);
		changed = true;
	}
}
void SkeletalAnimationEditor::drawLayers() {
	if (!ImGui::CollapsingHeader("Layers and masks")) {
		return;
	}
	auto next = mDocument.current();
	auto& layers = next["Layers"];
	if (layers.is_null()) {
		layers = Json::array();
	}
	bool changed = false;
	for (size_t i = 0; i < layers.size(); ++i) {
		auto& layer = layers[i];
		ImGui::PushID(static_cast<int>(i));
		bool remove = false;
		if (ImGui::TreeNode("layer", "Layer %zu", i + 1)) {
			bool additive = layer.value("Mode", std::string("override")) == "additive";
			if (ImGui::Checkbox("Additive", &additive)) {
				layer["Mode"] = additive ? "additive" : "override";
				changed = true;
			}
			float weight = layer.value("Weight", 1.f);
			if (ImGui::SliderFloat("Layer weight", &weight, 0, 1)) {
				layer["Weight"] = weight;
				changed = true;
			}
			auto expression = layer.contains("WeightExpression") ? layer.at("WeightExpression").dump() : "Constant";
			if (ImGui::BeginCombo("Layer source", expression.c_str())) {
				if (ImGui::Selectable("Constant")) {
					layer.erase("WeightExpression");
					changed = true;
				}
				for (const auto& [name, p] : next.at("Parameters").items()) {
					if ((p.at("Type") == "float" || p.at("Type") == "int") && ImGui::Selectable(name.c_str())) {
						layer["WeightExpression"] = name;
						changed = true;
					}
				}
				ImGui::EndCombo();
			}
			drawBlend(layer["Node"], next, changed);
			if (ImGui::TreeNode("Mask joints")) {
				auto mask = layer.value("MaskJoints", std::vector<std::string> {});
				if (ImGui::Button("All joints")) {
					layer.erase("Mask");
					layer.erase("MaskJoints");
					mask.clear();
					changed = true;
				}
				ImGui::TextWrapped("32-bit bone mask. Only indices 0-31 are available.");
				if (mCompiled && mCompiled->skeleton) {
					const auto& joints = mCompiled->skeleton->joints();
					const auto bits = layer.value("Mask", ~0u);
					for (size_t j = 0; j < std::min<size_t>(32, joints.size()); ++j) {
						const auto& name = joints[j].name;
						bool used = mask.empty() ? bool(bits & (1u << j)) : std::ranges::find(mask, name) != mask.end();
						if (ImGui::Checkbox(name.c_str(), &used)) {
							if (mask.empty()) {
								for (size_t k = 0; k < std::min<size_t>(32, joints.size()); ++k) {
									if (bits & (1u << k)) {
										mask.push_back(joints[k].name);
									}
								}
							}
							if (used) {
								mask.push_back(name);
							}
							else {
								std::erase(mask, name);
							}
							layer["MaskJoints"] = mask;
							layer["Mask"] = mask.empty() ? 0u : ~0u;
							changed = true;
						}
					}
				}
				else {
					ImGui::TextDisabled("Validate the draft to load the skeleton.");
				}
				ImGui::TreePop();
			}
			remove = ImGui::Button("Remove layer");
			ImGui::TreePop();
		}
		ImGui::PopID();
		if (remove) {
			layers.erase(i);
			changed = true;
			break;
		}
	}
	if (!next.at("Clips").empty() && ImGui::Button("Add layer")) {
		layers.push_back({ { "Mode", "override" }, { "Weight", 1.f }, { "Node", next.at("Clips").begin().key() } });
		changed = true;
	}
	if (changed) {
		record(std::move(next));
	}
}
void SkeletalAnimationEditor::drawPreview() {
	mPreviewDrawn = true;
	if (!mRuntime) {
		ImGui::TextDisabled("Play the draft to inspect its pose, transitions and events. No scene object required.");
		return;
	}
	if (!mPaused) {
		run([this] { mRuntime->update(std::min(.1f, ImGui::GetIO().DeltaTime)); });
	}
	mActiveState = mRuntime->state();
	for (const auto& event : mRuntime->consumeAnimationEvents()) {
		mLastEvent = event.clip + " / " + event.name + "  " + std::string(magic_enum::enum_name(event.phase)) + "  " + event.text;
	}
	if (!ImGui::BeginTable("skeletal_preview", 3, ImGuiTableFlags_Resizable)) {
		return;
	}
	ImGui::TableNextRow();
	ImGui::TableNextColumn();
	SKELETON::AnimLocalTransform local(mCompiled->skeleton.get());
	SKELETON::AnimGlobalTransform global(mCompiled->skeleton.get());
	auto transforms = global.generateTransforms(local.generateTransforms(mRuntime->getPose()));
	std::vector<ImVec2> points;
	std::vector<int> parents;
	for (const auto& joint : mCompiled->skeleton->joints()) {
		auto v = transforms->transforms[points.size()] * MATH::Vector4f { 0, 0, 0, 1 };
		points.emplace_back(v.x * std::cos(mYaw) + v.z * std::sin(mYaw), v.y);
		parents.push_back(joint.parentIndex);
	}
	drawPose(points, parents);
	ImGui::SliderAngle("Orbit", &mYaw, -180, 180);
	ImGui::TableNextColumn();
	if (ImGui::Button(mPaused ? "Resume" : "Pause")) {
		mPaused = !mPaused;
	}
	ImGui::SameLine();
	if (ImGui::Button("Restart")) {
		mRuntime->reset();
		mLastEvent.clear();
		mRuntime->update(0);
		mPaused = false;
	}
	ImGui::SameLine();
	if (ImGui::Button("Step")) {
		mPaused = true;
		run([this] { mRuntime->update(1.f / 60); });
	}
	auto* runtime = mRuntime.get();
	ImGui::Text("%s -> %s    %.2f s", runtime->previousState().c_str(), runtime->state().c_str(), runtime->stateTime());
	ImGui::Text("Blend %.1f%%", runtime->blendWeight() * 100.f);
	ImGui::ProgressBar(runtime->blendWeight(), { -1, 7 }, "");
	ImGui::TextWrapped("Event: %s", mLastEvent.c_str());
	ImGui::TextWrapped("Transition: %s", runtime->lastTransitionText().c_str());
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

	ImGui::TableNextColumn();
	for (const auto& parameter : runtime->parameters()) {
		auto env = runtime->environment();
		if (parameter.trigger) {
			if (ImGui::Button(parameter.name.c_str())) {
				env->fire(parameter.name);
			}
			continue;
		}
		auto value = env->getValue(parameter.name);
		bool changed = std::visit(
			[&](auto& v) {
				using T = std::decay_t<decltype(v)>;
				if constexpr (std::is_same_v<T, float>) {
					return ImGui::DragFloat(parameter.name.c_str(), &v, .01f);
				}
				else if constexpr (std::is_same_v<T, int>) {
					return ImGui::DragInt(parameter.name.c_str(), &v);
				}
				else {
					return ImGui::Checkbox(parameter.name.c_str(), &v);
				}
			},
			value);
		if (changed) {
			env->setValue(parameter.name, value);
		}
	}
	ImGui::EndTable();
}
}
#endif
