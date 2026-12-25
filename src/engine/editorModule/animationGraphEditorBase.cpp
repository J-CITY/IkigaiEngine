#include "animationGraphEditorBase.h"
#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "imguiViewsModule/viewHost.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::EDITOR {
namespace {
	using Json = nlohmann::json;
	constexpr auto any = "@AnyState";
	Json& edges(Json& graph, const std::string& name) {
		auto& result = name == any ? graph["AnyState"] : graph.at("States").at(name)["Transitions"];
		if (result.is_null()) {
			result = Json::array();
		}
		return result;
	}
}
AnimationGraphEditorBase::AnimationGraphEditorBase(std::string prefix, std::string extension)
	: mExtension(std::move(extension))
	, mSkeletal(mExtension == ".stategraph") {
	properties[prefix + "resource"] = { UI::ValueType::String,
		[this] {
			if (!hasDocument()) {
				return "Open or create a " + mExtension + " graph";
			}
			return (mDocument.path().empty() ? "Untitled" + mExtension : mDocument.path())
				+ (mDocument.saving()		? " (saving)"
						: mDocument.dirty() ? " *"
											: "");
		},
		{}, {} };
	properties[prefix + "path"]
		= { UI::ValueType::String, [this] { return mInput; }, [this](const Json& value) { mInput = value.get<std::string>(); }, {} };
	properties[prefix + "status"] = { UI::ValueType::String, [this] { return mStatus; }, {}, {} };
	auto action = [&](const char* name, std::function<void()> callback) {
		commands[prefix + name] = { {}, [this, callback](const Json&) {
									   if (!busy()) {
										   run(callback);
									   }
								   } };
	};
	action("new", [this] { requestReplace([this] { replace({}, newGraph(), std::nullopt); }); });
	action("open", [this] { openResource(mInput); });
	action("save", [this] { dispatch(ResourceAction::Save); });
	action("saveAs", [this] { dispatch(ResourceAction::SaveAs); });
	action("reload", [this] { reload(); });
	action("undo", [this] { dispatch(ResourceAction::Undo); });
	action("redo", [this] { dispatch(ResourceAction::Redo); });
	action("validate", [this] {
		if (hasDocument()) {
			validate(mDocument.current());
			mStatus = "Graph valid";
		}
	});
	action("play", [this] {
		if (!hasDocument()) {
			return;
		}
		invalidate();
		mActiveState.clear();
		validate(mDocument.current());
		startPreview();
		mPaused = false;
		mStatus = "Previewing draft";
	});
	action("stop", [this] {
		invalidate();
		mActiveState.clear();
		mStatus.clear();
	});
}
bool AnimationGraphEditorBase::hasDocument() const {
	return !mDocument.empty();
}
void AnimationGraphEditorBase::validate(const Json& graph) {
	if (!graph.at("States").is_object() || graph.at("States").contains("") || graph.at("States").contains(any)) {
		throw std::invalid_argument("Expected named states. @AnyState is reserved.");
	}
	if (graph.at("SkeletonPath").get<std::string>().empty()) {
		throw std::invalid_argument("Choose a skeleton path");
	}
	AnimationGraphCanvas::validateLayout(graph);
	auto executable = graph;
	executable.erase("EditorLayout");
	compile(executable);
}
void AnimationGraphEditorBase::replace(std::string path, Json next, std::optional<std::string> source) {
	invalidate();
	mActiveState.clear();
	mDocument.reset(path, std::move(next), std::move(source));
	mInput = path;
	mNewStateName.clear();
	mNewParameterName.clear();
	mCanvas = {};
	mStatus.clear();
	selectState(mDocument.current().at("InitialState").get<std::string>());
}
bool AnimationGraphEditorBase::openResource(const std::string& path) {
	if (path.empty() || !path.ends_with(mExtension)) {
		mStatus = "Expected a " + mExtension + " path";
		return false;
	}
	std::string normalized;
	run([&] { normalized = RESOURCES::FileSystem::normalizePath(path); });
	if (normalized.empty()) {
		return false;
	}
	if (normalized == mDocument.path()) {
		return true;
	}
	requestReplace([this, normalized] {
		auto bytes = ResourceDocument::read(normalized);
		auto next = Json::parse(bytes);
		validate(next);
		replace(normalized, std::move(next), std::move(bytes));
	});
	return busy() || mDocument.path() == normalized;
}
void AnimationGraphEditorBase::reload() {
	if (mDocument.path().empty()) {
		return;
	}
	requestReplace([this] {
		auto bytes = ResourceDocument::read(mDocument.path());
		auto next = Json::parse(bytes);
		validate(next);
		replace(mDocument.path(), std::move(next), std::move(bytes));
	});
}
void AnimationGraphEditorBase::save(const std::string& path, SaveMode mode) {
	if (path.empty() || !path.ends_with(mExtension)) {
		throw std::invalid_argument("Expected a " + mExtension + " path");
	}
	const auto target = RESOURCES::FileSystem::normalizePath(path);
	if (mode == SaveMode::Copy && target == mDocument.path()) {
		throw std::invalid_argument("Choose a new path");
	}
	const auto& next = mDocument.current();
	validate(next);
	mDocument.write(target, next.dump(2), next);
}
std::string AnimationGraphEditorBase::suggestedPath() const {
	const auto& path = mDocument.path();
	return path.empty() ? "/animations/new" + mExtension : path.substr(0, path.size() - mExtension.size()) + "-copy" + mExtension;
}
void AnimationGraphEditorBase::saved() {
	mInput = mDocument.path();
	onSaved();
}
void AnimationGraphEditorBase::restored() {
	invalidate();
	mActiveState.clear();
	mStatus.clear();
	const auto& graph = mDocument.current();
	selectState(graph.at("States").contains(mSelectedState) || (mSkeletal && mSelectedState == any) ? mSelectedState
																									: graph.at("InitialState").get<std::string>());
}
void AnimationGraphEditorBase::record(Json next, bool layoutOnly) {
	if (!hasDocument() || busy() || mDocument.current() == next) {
		return;
	}
	mDocument.record(std::move(next), ImGui::GetCurrentContext() ? ImGui::GetActiveID() : 0);
	if (!layoutOnly) {
		invalidate();
		mActiveState.clear();
		mStatus = "Edited. Validate or play to check the draft.";
	}
}
void AnimationGraphEditorBase::drawWindow(UI::ViewHost& host, const std::string& path) {
	if (!ImGui::GetActiveID()) {
		mDocument.endGesture();
	}
	mPreviewDrawn = false;
	auto it = host.store.windows.find(path);
	if (it != host.store.windows.end() && it->second.instance) {
		auto& visible = it->second.instance->open;
		if (visible) {
			mVisible = true;
			host.drawWindow(path);
		}
		if (mVisible && !visible) {
			requestReplace([this, &host, path] {
				invalidate();
				mActiveState.clear();
				mVisible = false;
				mDocument = {};
				mInput.clear();
				mStatus.clear();
				auto window = host.store.windows.find(path);
				if (window != host.store.windows.end() && window->second.instance) {
					window->second.instance->open = false;
				}
			});
			visible = mVisible;
		}
	}
	if (!mPreviewDrawn && !mActiveState.empty()) {
		invalidate();
		mActiveState.clear();
		mStatus = "Preview stopped";
	}
	drawDialogs();
}
void AnimationGraphEditorBase::selectState(const std::string& name) {
	mSelectedState = name;
	mSelectedTransition.reset();
	mWhenText.clear();
	selectionChanged();
}
void AnimationGraphEditorBase::selectTransition(size_t index) {
	mSelectedTransition = index;
	const auto& graph = mDocument.current();
	const auto& list = mSelectedState == any ? graph.at("AnyState") : graph.at("States").at(mSelectedState).at("Transitions");
	mWhenText = list.at(index).value("When", Json(true)).dump();
}
void AnimationGraphEditorBase::connect(const std::string& source, const std::string& target) {
	if (!hasDocument() || busy()) {
		return;
	}
	auto graph = mDocument.current();
	auto& states = graph.at("States");
	if (!states.contains(target) || (!states.contains(source) && !(mSkeletal && source == any))) {
		mStatus = "Invalid transition endpoint";
		return;
	}
	auto& list = edges(graph, source);
	auto index = list.size();
	Json edge = { { "Target", target } };
	if (mSkeletal) {
		edge["When"] = true;
		edge["BlendTime"] = .15f;
	}
	else {
		edge["MixTime"] = .15f;
	}
	list.push_back(std::move(edge));
	record(std::move(graph));
	selectState(source);
	selectTransition(index);
}
void AnimationGraphEditorBase::removeTransition(const std::string& source, size_t index) {
	if (!hasDocument() || busy()) {
		return;
	}
	auto graph = mDocument.current();
	if (!graph.at("States").contains(source) && !(mSkeletal && source == any)) {
		return;
	}
	auto& list = edges(graph, source);
	if (index >= list.size()) {
		return;
	}
	list.erase(index);
	record(std::move(graph));
	selectState(source);
}
void AnimationGraphEditorBase::drawGraph() {
	if (hasDocument()) {
		mCanvas.draw(*this, mActiveState);
	}
}
void AnimationGraphEditorBase::drawStateActions() {
	ImGui::TextUnformatted(mSelectedState.c_str());
	if (ImGui::Button("Set initial")) {
		auto next = mDocument.current();
		next["InitialState"] = mSelectedState;
		record(std::move(next));
	}
	ImGui::SameLine();
	if (!ImGui::Button("Delete state")) {
		return;
	}
	auto next = mDocument.current();
	auto& states = next.at("States");
	if (states.size() <= 1) {
		mStatus = "Keep at least one state";
		return;
	}
	states.erase(mSelectedState);
	if (next.contains("EditorLayout")) {
		next["EditorLayout"].erase(mSelectedState);
	}
	auto clean = [&](Json& list) {
		list.erase(std::remove_if(list.begin(), list.end(), [&](const Json& edge) { return edge.at("Target") == mSelectedState; }), list.end());
	};
	for (auto& state : states) {
		if (state.contains("Transitions")) {
			clean(state["Transitions"]);
		}
	}
	if (next.contains("AnyState")) {
		clean(next["AnyState"]);
	}
	if (next["InitialState"] == mSelectedState) {
		next["InitialState"] = states.begin().key();
	}
	record(std::move(next));
	selectState(mDocument.current().at("InitialState").get<std::string>());
}
void AnimationGraphEditorBase::drawParameters() {
	ImGui::SeparatorText("Parameters");
	auto parameters = mDocument.current().value("Parameters", Json::object());
	for (auto& [name, p] : parameters.items()) {
		ImGui::PushID(name.c_str());
		std::string type = mSkeletal ? p.at("Type").get<std::string>() : "bool";
		ImGui::Text("%s (%s)", name.c_str(), type.c_str());
		ImGui::SetNextItemWidth(100);
		bool changed = false;
		if (type == "float") {
			float v = p.value("Default", 0.f);
			if (ImGui::DragFloat("##value", &v, .01f) && std::isfinite(v)) {
				p["Default"] = v;
				changed = true;
			}
		}
		else if (type == "int") {
			int v = p.value("Default", 0);
			if (ImGui::DragInt("##value", &v)) {
				p["Default"] = v;
				changed = true;
			}
		}
		else {
			bool v = mSkeletal ? p.value("Default", false) : p.get<bool>();
			if (ImGui::Checkbox("Default", &v)) {
				if (mSkeletal) {
					p["Default"] = v;
				}
				else {
					p = v;
				}
				changed = true;
			}
		}
		ImGui::SameLine();
		bool remove = ImGui::SmallButton("Remove");
		ImGui::PopID();
		if (remove || changed) {
			auto next = mDocument.current();
			if (remove) {
				next["Parameters"].erase(name);
			}
			else {
				next["Parameters"][name] = p;
			}
			record(std::move(next));
			return;
		}
	}
	ImGui::SetNextItemWidth(-1);
	ImGui::InputTextWithHint("##parameter", "Parameter name", &mNewParameterName);
	if (mSkeletal) {
		ImGui::SetNextItemWidth(100);
		if (ImGui::BeginCombo("##type", mParameterType.c_str())) {
			for (auto type : { "float", "int", "bool", "trigger" }) {
				if (ImGui::Selectable(type, type == mParameterType)) {
					mParameterType = type;
				}
			}
			ImGui::EndCombo();
		}
	}
	if (ImGui::Button("Add parameter")) {
		if (mNewParameterName.empty() || parameters.contains(mNewParameterName)) {
			mStatus = "Enter a unique parameter name";
			return;
		}
		auto next = mDocument.current();
		next["Parameters"][mNewParameterName] = mSkeletal ? Json { { "Type", mParameterType } } : Json(false);
		record(std::move(next));
		mNewParameterName.clear();
	}
}

void AnimationGraphEditorBase::drawTransitions() {
	ImGui::SeparatorText("Transitions");
	auto next = mDocument.current();
	auto& list = edges(next, mSelectedState);
	const auto& states = next.at("States");
	for (size_t i = 0; i < list.size(); ++i) {
		ImGui::PushID(static_cast<int>(i));
		if (ImGui::Selectable(list[i].at("Target").get_ref<const std::string&>().c_str(), mSelectedTransition == i)) {
			selectTransition(i);
		}
		ImGui::PopID();
	}
	if (ImGui::Button("Add transition")) {
		auto it = states.begin();
		if (it.key() == mSelectedState && states.size() > 1) {
			++it;
		}
		connect(mSelectedState, it.key());
		return;
	}
	if (!mSelectedTransition || *mSelectedTransition >= list.size()) {
		return;
	}
	auto index = *mSelectedTransition;
	auto& edge = list[index];
	bool changed = false;
	auto target = edge.at("Target").get<std::string>();
	if (ImGui::BeginCombo("Target", target.c_str())) {
		for (const auto& [name, state] : states.items()) {
			if (ImGui::Selectable(name.c_str(), target == name)) {
				edge["Target"] = name;
				changed = true;
			}
		}
		ImGui::EndCombo();
	}
	const char* duration = mSkeletal ? "BlendTime" : "MixTime";
	float seconds = edge.value(duration, .15f);
	if (ImGui::DragFloat(duration, &seconds, .01f, 0, 60, "%.3f s", ImGuiSliderFlags_AlwaysClamp)) {
		edge[duration] = seconds;
		changed = true;
	}
	const auto parameters = next.value("Parameters", Json::object());
	auto current = mSkeletal ? edge.value("When", Json(true)).dump() : edge.value("Parameter", std::string {});
	if (ImGui::BeginCombo("Condition", current.empty() ? "Always" : current.c_str())) {
		auto set = [&](Json value) {
			edge[mSkeletal ? "When" : "Parameter"] = value;
			changed = true;
			mWhenText = value.dump();
		};
		if (ImGui::Selectable("Always")) {
			set(mSkeletal ? Json(true) : Json(""));
		}
		for (const auto& [name, parameter] : parameters.items()) {
			if (!mSkeletal) {
				if (ImGui::Selectable(name.c_str())) {
					set(name);
				}
				continue;
			}
			auto type = parameter.at("Type").get<std::string>();
			if (type == "trigger" || type == "bool") {
				if (ImGui::Selectable(name.c_str())) {
					set(name);
				}
				if (ImGui::Selectable(("not " + name).c_str())) {
					set(Json::array({ "not", name }));
				}
			}
			else if (ImGui::Selectable((name + " > threshold").c_str())) {
				set(Json::array({ ">", name, type == "int" ? Json(0) : Json(0.f) }));
			}
		}
		ImGui::EndCombo();
	}
	auto flag = [&](const char* name, bool fallback = false) {
		bool v = edge.value(name, fallback);
		if (ImGui::Checkbox(name, &v)) {
			edge[name] = v;
			changed = true;
		}
	};
	if (!mSkeletal) {
		if (!current.empty()) {
			flag("Equals", true);
		}
	}
	else {
		auto condition = edge.value("When", Json(true));
		if (condition.is_array() && condition.size() == 3 && condition[0].is_string() && condition[1].is_string() && condition[2].is_number()) {
			const auto name = condition[1].get<std::string>();
			if (ImGui::BeginCombo("Compare", condition[0].get_ref<const std::string&>().c_str())) {
				for (auto op : { ">", ">=", "<", "<=", "==", "!=" }) {
					if (ImGui::Selectable(op, condition[0] == op)) {
						condition[0] = op;
						changed = true;
					}
				}
				ImGui::EndCombo();
			}
			if (parameters.contains(name) && parameters.at(name).at("Type") == "int") {
				int value = condition[2].get<int>();
				if (ImGui::DragInt("Threshold", &value)) {
					condition[2] = value;
					changed = true;
				}
			}
			else {
				float value = condition[2].get<float>();
				if (ImGui::DragFloat("Threshold", &value, .01f) && std::isfinite(value)) {
					condition[2] = value;
					changed = true;
				}
			}
			if (changed) {
				edge["When"] = condition;
				mWhenText = condition.dump();
			}
		}
		ImGui::InputText("When (JSON)", &mWhenText);
		if (ImGui::IsItemDeactivatedAfterEdit()) {
			try {
				edge["When"] = Json::parse(mWhenText);
				changed = true;
			} catch (const std::exception& e) {
				mStatus = e.what();
				mWhenText = condition.dump();
			}
		}
		int priority = edge.value("Priority", 0);
		if (ImGui::InputInt("Priority", &priority)) {
			edge["Priority"] = priority;
			changed = true;
		}
		flag("Interrupt");
		flag("Force");
		for (const auto& [name, param] : parameters.items()) {
			if (param.at("Type") != "trigger") {
				continue;
			}
			auto consume = edge.value("Consume", std::vector<std::string> {});
			bool used = std::ranges::find(consume, name) != consume.end();
			if (ImGui::Checkbox(("Consume " + name).c_str(), &used)) {
				if (used) {
					consume.push_back(name);
				}
				else {
					std::erase(consume, name);
				}
				edge["Consume"] = consume;
				changed = true;
			}
		}
	}
	if (ImGui::Button("Delete transition")) {
		removeTransition(mSelectedState, index);
		return;
	}
	if (changed) {
		record(std::move(next));
	}
}
void AnimationGraphEditorBase::drawPose(const std::vector<ImVec2>& points, const std::vector<int>& parents) {
	if (points.empty()) {
		return;
	}
	auto min = points.front(), max = min;
	for (auto p : points) {
		min.x = std::min(min.x, p.x);
		min.y = std::min(min.y, p.y);
		max.x = std::max(max.x, p.x);
		max.y = std::max(max.y, p.y);
	}
	auto pos = ImGui::GetCursorScreenPos();
	const float width = std::max(90.f, ImGui::GetContentRegionAvail().x);
	constexpr float height = 142;
	ImGui::Dummy({ width, height });
	auto* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(pos, { pos.x + width, pos.y + height }, ImGui::GetColorU32(ImGuiCol_ChildBg), ImGui::GetStyle().FrameRounding);
	float scale = std::min((width - 18) / std::max(.001f, max.x - min.x), (height - 18) / std::max(.001f, max.y - min.y));
	auto project = [&](ImVec2 p) {
		return ImVec2 { pos.x + width / 2 + (p.x - (min.x + max.x) / 2) * scale, pos.y + height / 2 - (p.y - (min.y + max.y) / 2) * scale };
	};
	for (size_t i = 0; i < points.size(); ++i) {
		auto p = project(points[i]);
		if (parents[i] >= 0 && static_cast<size_t>(parents[i]) < points.size()) {
			draw->AddLine(project(points[parents[i]]), p, IM_COL32(99, 192, 236, 255), 2);
		}
		draw->AddCircleFilled(p, 1.7f, IM_COL32(238, 218, 157, 255));
	}
}
}
#endif
