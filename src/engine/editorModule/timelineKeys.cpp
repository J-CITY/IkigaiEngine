#include "timelineKeys.h"
#ifdef USE_EDITOR
#include "componentEditorCatalog.h"
#include "coreModule/ecs/animationTimelineBind.h"
#include "editorRender.h"
#include "imgui.h"
#include "imguiHelper/imguiWidgets.h"
#include "misc/cpp/imgui_stdlib.h"
#include "sceneModule/sceneManager.h"
#include "utilsModule/serviceManager.h"
#include <algorithm>
#include <cmath>
#include <magic_enum.hpp>
#include <stdexcept>

namespace IKIGAI::EDITOR {
namespace {
	using Track = ANIMATION::TimelineAnimationTrackDescriptor;
	using Frame = TimelineKeys::Frame;
	using Value = ANIMATION::PropType;
	constexpr ImU32 selectedKeyColor = IM_COL32(255, 190, 75, 255);

	auto findKey(std::vector<Frame>& keys, int frame) {
		auto found = std::ranges::lower_bound(keys, frame, {}, &Frame::frame);
		return found != keys.end() && found->frame == frame ? found : keys.end();
	}
	std::optional<Value> propertyValue(const Track& track, const std::string& name) {
		if (track.componentName == "EVENT") {
			return std::string {};
		}
		if (!UTILS::ServiceManager::Check<SCENE_SYSTEM::SceneManager>()) {
			return {};
		}
		auto& manager = UTILS::ServiceManager::Get<SCENE_SYSTEM::SceneManager>();
		if (!manager.hasCurrentScene() || track.objectId <= 0) {
			return {};
		}
		auto& scene = manager.getCurrentScene();
		ANIMATION::AnimationProperty binding;
		if (!scene.findObjectByID(ECS::Entity(ECS::Entity::ID(track.objectId)))
			|| !ECS::makeTimelineTrackBinder(scene.getWorld())(track, name, binding)) {
			return {};
		}
		return binding.get();
	}
	std::string label(const Track& track) {
		if (track.componentName == "EVENT") {
			return "Events";
		}
		return track.objectName + " / " + track.componentName + "." + track.propertyName;
	}
	int channels(const Value& value) {
		constexpr int counts[] = { 1, 1, 0, 0, 4, 3, 2 };
		return counts[value.index()];
	}
	float channelValue(const Value& value, int channel) {
		return std::visit(
			[channel](const auto& v) -> float {
				using T = std::decay_t<decltype(v)>;
				if constexpr (std::is_arithmetic_v<T>) {
					return static_cast<float>(v);
				}
				else if constexpr (std::is_same_v<T, std::string>) {
					return 0.f;
				}
				else {
					return v[channel];
				}
			},
			value);
	}
	void setChannel(Value& value, int channel, float number) {
		std::visit(
			[&](auto& v) {
				using T = std::decay_t<decltype(v)>;
				if constexpr (std::is_same_v<T, int>) {
					v = static_cast<int>(std::clamp(std::round(double(number)), double(INT_MIN), double(INT_MAX)));
				}
				else if constexpr (std::is_same_v<T, float>) {
					v = number;
				}
				else if constexpr (!std::is_same_v<T, bool> && !std::is_same_v<T, std::string>) {
					v[channel] = number;
				}
			},
			value);
	}
}
void TimelineKeys::validate(Descriptor& animation) {
	auto valid = [](double n) { return n >= 1 && n <= INT_MAX / 2 && n == std::trunc(n); };
	if (!valid(animation.framesCount) || !valid(animation.FPS)) {
		throw std::invalid_argument("FramesCount and FPS must be positive integers");
	}
	animation.validateCameraCuts();
	animation.validateSkeletalClips();
	animation.validateAudioClips();
	animation.validateRanges();
	for (const auto& [name, track] : animation.tracks) {
		if (name.empty()) {
			throw std::invalid_argument("Empty timeline track name");
		}
		animation.trackFrames.try_emplace(name);
	}
	for (auto& [name, keys] : animation.trackFrames) {
		if (!animation.tracks.contains(name)) {
			throw std::invalid_argument("Missing track descriptor: " + name);
		}
		std::ranges::sort(keys, {}, &Frame::frame);
		int last = -1;
		for (const auto& key : keys) {
			if (!magic_enum::enum_contains(key.curveType)) {
				throw std::invalid_argument("Unknown interpolation on " + name);
			}
			if (key.frame <= last || key.frame >= static_cast<int>(animation.framesCount)) {
				throw std::invalid_argument("Duplicate or out of range frame on " + name);
			}
			if (key.value.index() != keys.front().value.index()
				|| (animation.tracks.at(name).componentName == "EVENT" && !std::holds_alternative<std::string>(key.value))) {
				throw std::invalid_argument("Inconsistent key values on " + name);
			}
			last = key.frame;
		}
	}
}
void TimelineKeys::clearSelection() {
	mSelection.clear();
	mActive.reset();
	mDragDelta = 0;
	mDragging = false;
	mDraggingValue = false;
}
void TimelineKeys::select(const Key& key, bool toggle, bool range) {
	if (!toggle && !range) {
		clearSelection();
	}
	mTrack = key.first;
	if (toggle && mSelection.erase(key)) {
		mActive.reset();
		if (!mSelection.empty()) {
			mActive = *mSelection.begin();
			mTrack = mActive->first;
		}
		return;
	}
	mSelection.insert(key);
	mActive = key;
}
std::vector<TimelineKeys::Entry> TimelineKeys::selected(const Descriptor& animation) const {
	std::vector<Entry> result;
	for (const auto& [name, keys] : animation.trackFrames) {
		for (const auto& key : keys) {
			if (mSelection.contains({ name, key.frame })) {
				result.push_back({ name, key });
			}
		}
	}
	return result;
}
bool TimelineKeys::place(Descriptor& animation, const std::vector<Entry>& entries, int delta, bool moving, std::string& status) {
	if (entries.empty() || (moving && !delta)) {
		return false;
	}
	// All destinations must be valid before any source key is removed.
	for (const auto& entry : entries) {
		auto pos = animation.trackFrames.find(entry.track);
		const auto dest = static_cast<long long>(entry.key.frame) + delta;
		if (pos == animation.trackFrames.end() || (!pos->second.empty() && pos->second.front().value.index() != entry.key.value.index())) {
			status = "Track missing or type changed: " + entry.track;
			return false;
		}
		if (dest < 0 || dest >= static_cast<int>(animation.framesCount)) {
			status = "Selection would leave the timeline";
			return false;
		}
		const int target = static_cast<int>(dest);
		if (findKey(pos->second, target) != pos->second.end() && !(moving && mSelection.contains({ entry.track, target }))) {
			status = "Frame " + std::to_string(target) + " already occupied on " + entry.track;
			return false;
		}
	}
	auto active = mActive;
	if (moving) {
		erase(animation);
	}
	else {
		clearSelection();
	}
	for (auto entry : entries) {
		entry.key.frame += delta;
		select({ entry.track, entry.key.frame }, false, true);
		animation.trackFrames.at(entry.track).push_back(std::move(entry.key));
	}
	for (auto& [name, keys] : animation.trackFrames) {
		std::ranges::sort(keys, {}, &Frame::frame);
	}
	if (moving && active) {
		select({ active->first, active->second + delta }, false, true);
	}
	status.clear();
	return true;
}
bool TimelineKeys::move(Descriptor& animation, int delta, std::string& status) {
	return place(animation, selected(animation), delta, true, status);
}
void TimelineKeys::copy(const Descriptor& animation, std::string& status) {
	auto entries = selected(animation);
	if (entries.empty()) {
		status = "Select keys to copy";
		return;
	}
	const int start = std::ranges::min_element(entries, {}, [](const auto& e) { return e.key.frame; })->key.frame;
	for (auto& entry : entries) {
		entry.key.frame -= start;
	}
	mClipboard = std::move(entries);
	status = "Copied " + std::to_string(mClipboard.size()) + " keys";
}
bool TimelineKeys::paste(Descriptor& animation, int frame, std::string& status) {
	if (mClipboard.empty()) {
		status = "Copy keys first";
		return false;
	}
	return place(animation, mClipboard, frame, false, status);
}
bool TimelineKeys::erase(Descriptor& animation) {
	bool changed = false;
	for (auto& [name, keys] : animation.trackFrames) {
		changed |= std::erase_if(keys, [&](const auto& key) { return mSelection.contains({ name, key.frame }); }) > 0;
	}
	clearSelection();
	return changed;
}

TimelineKeys::Result TimelineKeys::draw(
	Descriptor& animation, int& frame, std::string& status, const ANIMATION::TimelineRangeDescriptor* playbackRange) {
	Result result;
	if (!animation.tracks.contains(mTrack)) {
		clearSelection();
		mTrack = animation.tracks.empty() ? "" : animation.tracks.begin()->first;
	}
	const auto& object = EditorRender::GlobalState.mSelectObject;
	auto picker = [&](bool relink) {
		if (!ImGui::BeginCombo(relink ? "Relink" : "Add track", object ? object->getName().c_str() : "Select a scene object")) {
			return;
		}
		TimelineProperties props;
		if (object && object->getScene()) {
			auto id = object->getID();
			for (auto& component : object->getWorld().getComponentManager()->getComponents<ECS::ComponentBase>(id)) {
				collectTimelineProperties(object->getName(), id, component, props);
			}
		}
		auto choose = [&](Track track, const std::string& name, size_t type) {
			if (relink) {
				auto& keys = animation.trackFrames.at(mTrack);
				if ((!keys.empty() && keys.front().value.index() != type)
					|| (animation.tracks.at(mTrack).componentName == "EVENT") != (track.componentName == "EVENT")) {
					return;
				}
			}
			for (const auto& [id, other] : animation.tracks) {
				if (track.objectId == other.objectId && track.componentName == other.componentName && track.propertyName == other.propertyName) {
					return;
				}
			}
			if (!ImGui::Selectable(label(track).c_str())) {
				return;
			}
			if (!relink) {
				mTrack = name;
				for (int i = 2; animation.tracks.contains(mTrack); ++i) {
					mTrack = name + "_" + std::to_string(i);
				}
				animation.trackFrames.try_emplace(mTrack);
			}
			animation.tracks[mTrack] = std::move(track);
			clearSelection();
			result.changed = true;
			status.clear();
		};
		if (!relink) {
			choose({ "", -1, "EVENT", "" }, "EVENT", Value(std::string {}).index());
		}
		for (const auto& [name, prop] : props) {
			choose({ prop.objName, object->getIDInt(), prop.componentName, prop.propertyName }, name, prop.defaultValue.index());
		}
		if (props.empty()) {
			ImGui::TextDisabled("Select an object with animatable properties");
		}
		ImGui::EndCombo();
	};
	ImGui::SetNextItemWidth(200);
	picker(false);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(130);
	ImGui::SliderFloat("Zoom", &mFrameWidth, 5, 36, "%.0f px");
	ImGui::SameLine();
	ImGui::Checkbox("Curves", &mCurves);
	if (mTrack.empty()) {
		ImGui::TextDisabled("Add a property or event track to begin.");
		return result;
	}
	auto& track = animation.tracks.at(mTrack);
	auto& keys = animation.trackFrames.at(mTrack);
	auto value = propertyValue(track, mTrack);
	bool valid = value && (keys.empty() || keys.front().value.index() == value->index());
	if (track.componentName != "EVENT") {
		ImGui::SetNextItemWidth(180);
		picker(true);
		ImGui::SameLine();
		if (result.changed) {
			value = propertyValue(track, mTrack);
			valid = value && (keys.empty() || keys.front().value.index() == value->index());
		}
	}
	ImGui::BeginDisabled(!valid);
	if (ImGui::Button("Add key")) {
		if (findKey(keys, frame) != keys.end()) {
			status = "Key already exists here";
		}
		else {
			keys.push_back({ frame, *value, ANIMATION::InterpolationType::LINEAR, ANIMATION::makeUnitBezierCurve() });
			std::ranges::sort(keys, {}, &Frame::frame);
			result.changed = true;
			status.clear();
		}
		select({ mTrack, frame });
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::Button("Remove track")) {
		animation.tracks.erase(mTrack);
		animation.trackFrames.erase(mTrack);
		clearSelection();
		mTrack.clear();
		result.changed = true;
		return result;
	}
	if (!valid) {
		ImGui::TextColored({ 1.f, .6f, .3f, 1.f }, "Missing target or incompatible type. Select an object and relink.");
	}
	ImGui::TextDisabled("Ctrl toggles keys   Shift selects a range   Drag to move   %zu selected", mSelection.size());
	drawRuler(animation, frame, result, status, playbackRange);
	if (mCurves) {
		result.changed |= drawCurve(animation);
	}
	result.changed |= drawInspector(animation, status);
	return result;
}

void TimelineKeys::drawRuler(
	Descriptor& animation, int& frame, Result& result, std::string& status, const ANIMATION::TimelineRangeDescriptor* playbackRange) {
	constexpr float labelWidth = 200.f;
	const float rowHeight = ImGui::GetFrameHeight() + 3;
	const int count = static_cast<int>(animation.framesCount);
	if (!ImGui::BeginChild("##timeline", { 0, std::clamp(rowHeight * (animation.tracks.size() + 1) + 22.f, 114.f, 260.f) }, true,
			ImGuiWindowFlags_HorizontalScrollbar)) {
		ImGui::EndChild();
		mDragging = false;
		mDragDelta = 0;
		return;
	}
	const auto origin = ImGui::GetCursorScreenPos();
	const float start = origin.x + labelWidth;
	const float height = (animation.tracks.size() + 1) * rowHeight;
	ImGui::InvisibleButton("##keys", { labelWidth + count * mFrameWidth, height });
	auto* draw = ImGui::GetWindowDrawList();
	auto x = [&](int f) { return start + f * mFrameWidth; };
	const auto& io = ImGui::GetIO();
	const bool hasMouse = ImGui::IsMousePosValid();
	const int cell = hasMouse ? std::clamp(static_cast<int>(std::round((io.MousePos.x - start) / mFrameWidth)), 0, count - 1) : frame;
	const bool click = ImGui::IsItemClicked();
	const int row = hasMouse ? static_cast<int>((io.MousePos.y - origin.y) / rowHeight) : -1;
	const int step = mFrameWidth < 10 ? 10 : 5;
	const int first = std::max(0, static_cast<int>((draw->GetClipRectMin().x - start) / mFrameWidth));
	const int end = std::min(count, static_cast<int>((draw->GetClipRectMax().x - start) / mFrameWidth) + 2);
	if (playbackRange) {
		const float left = x(playbackRange->startFrame);
		const float right = x(playbackRange->endFrame);
		const float bottom = origin.y + rowHeight;
		draw->AddRectFilled({ left, origin.y }, { right, bottom }, ImGui::GetColorU32(ImGuiCol_Header));
		const auto edge = ImGui::GetColorU32(ImGuiCol_HeaderActive);
		draw->AddLine({ left, origin.y }, { left, bottom }, edge, 2.0f);
		draw->AddLine({ right, origin.y }, { right, bottom }, edge, 2.0f);
	}
	const auto majorGrid = ImGui::GetColorU32(ImGuiCol_Text, .22f);
	const auto minorGrid = ImGui::GetColorU32(ImGuiCol_Border, .55f);
	for (int f = first; f < end; ++f) {
		draw->AddLine({ x(f), origin.y }, { x(f), origin.y + height }, f % step == 0 ? majorGrid : minorGrid);
		if (f % step == 0) {
			draw->AddText({ x(f) + 2, origin.y + 2 }, ImGui::GetColorU32(ImGuiCol_Text, .75f), std::to_string(f).c_str());
		}
	}
	if (click && row == 0 && io.MousePos.x >= start - mFrameWidth / 2) {
		frame = cell;
		result.seek = true;
	}
	if (ImGui::IsItemActive() && !mDragging && io.MouseClickedPos[0].y < origin.y + rowHeight && io.MouseClickedPos[0].x >= start - mFrameWidth / 2
		&& frame != cell) {
		frame = cell;
		result.seek = true;
	}
	if (mDragging && hasMouse) {
		mDragDelta = static_cast<int>(std::round(ImGui::GetMouseDragDelta().x / mFrameWidth));
	}
	int index = 0;
	for (auto& [name, track] : animation.tracks) {
		++index;
		const float y = origin.y + index * rowHeight;
		if (y + rowHeight < draw->GetClipRectMin().y || y > draw->GetClipRectMax().y) {
			continue;
		}
		auto& keys = animation.trackFrames.at(name);
		if (click && row == index) {
			const bool hit = io.MousePos.x >= start - mFrameWidth / 2 && findKey(keys, cell) != keys.end();
			if (!hit) {
				clearSelection();
				mTrack = name;
				if (io.MousePos.x >= start - mFrameWidth / 2) {
					frame = cell;
					result.seek = true;
				}
			}
			else {
				Key key { name, cell };
				if (io.KeyShift && mActive && mActive->first == name) {
					auto [lo, hi] = std::minmax(mActive->second, cell);
					for (const auto& k : keys) {
						if (k.frame >= lo && k.frame <= hi) {
							mSelection.emplace(name, k.frame);
						}
					}
					select(key, false, true);
				}
				else {
					select(key, io.KeyCtrl, !io.KeyCtrl && mSelection.contains(key));
				}
				mDragging = mSelection.contains(key);
				if (mDragging) {
					frame = cell;
					result.seek = true;
				}
			}
		}
		if (name == mTrack) {
			draw->AddRectFilled({ origin.x, y }, { x(count), y + rowHeight }, ImGui::GetColorU32(ImGuiCol_HeaderActive, .35f));
		}
		draw->PushClipRect({ origin.x, y }, { start - 8, y + rowHeight }, true);
		auto value = propertyValue(track, name);
		const bool valid = value && (keys.empty() || value->index() == keys.front().value.index());
		auto text = label(track);
		draw->AddText({ origin.x + 3, y + 3 }, valid ? ImGui::GetColorU32(ImGuiCol_Text) : IM_COL32(255, 140, 74, 255), text.c_str());
		draw->PopClipRect();
		if (row == index && ImGui::IsItemHovered() && io.MousePos.x < start - 8) {
			ImGui::SetTooltip("%s\n%s", text.c_str(), name.c_str());
		}
		for (const auto& k : keys) {
			if ((k.frame < first || k.frame >= end) && !mDragging) {
				continue;
			}
			const bool selected = mSelection.contains({ name, k.frame });
			float px = x(k.frame), py = y + rowHeight / 2;
			if (selected && mDragging) {
				px += mDragDelta * mFrameWidth;
			}
			draw->AddQuadFilled({ px, py - 6 }, { px + 5, py }, { px, py + 6 }, { px - 5, py },
				selected ? ImGui::GetColorU32(selectedKeyColor) : ImGui::GetColorU32(ImGuiCol_PlotHistogram));
		}
	}
	draw->AddLine({ x(frame), origin.y }, { x(frame), origin.y + height }, IM_COL32(255, 104, 95, 255), 2.f);
	if (mDragging && !ImGui::IsMouseDown(0)) {
		if (mDragDelta && move(animation, mDragDelta, status)) {
			result.changed = true;
			result.seek = true;
			frame = mActive->second;
		}
		mDragging = false;
		mDragDelta = 0;
	}
	ImGui::EndChild();
}

bool TimelineKeys::drawInspector(Descriptor& animation, std::string& status) {
	if (!mActive) {
		return false;
	}
	auto& keys = animation.trackFrames.at(mActive->first);
	auto it = findKey(keys, mActive->second);
	if (it == keys.end()) {
		return false;
	}
	ImGui::PushID(mActive->first.c_str());
	ImGui::PushID(mActive->second);
	ImGui::TextUnformatted(label(animation.tracks.at(mActive->first)).c_str());
	int target = it->frame;
	ImGui::SetNextItemWidth(100);
	if (ImGui::InputInt("Key frame", &target, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue) && target != it->frame) {
		ImGui::PopID();
		ImGui::PopID();
		if (target < 0) {
			status = "Invalid key frame";
			return false;
		}
		return move(animation, target - it->frame, status);
	}
	ImGui::SameLine();
	ImGui::SetNextItemWidth(245);
	bool changed = std::visit(
		[](auto& v) {
			using T = std::decay_t<decltype(v)>;
			if constexpr (std::is_same_v<T, float>) {
				return ImGui::DragFloat("Value", &v, .01f);
			}
			else if constexpr (std::is_same_v<T, int>) {
				return ImGui::DragInt("Value", &v);
			}
			else if constexpr (std::is_same_v<T, bool>) {
				return ImGui::Checkbox("Value", &v);
			}
			else if constexpr (std::is_same_v<T, std::string>) {
				return ImGui::InputText("Value", &v);
			}
			else if constexpr (std::is_same_v<T, MATH::Vector2f>) {
				return ImGui::DragFloat2("Value", &v.x, .01f);
			}
			else if constexpr (std::is_same_v<T, MATH::Vector3f>) {
				return ImGui::DragFloat3("Value", &v.x, .01f);
			}
			else {
				return ImGui::DragFloat4("Value", &v.x, .01f);
			}
		},
		it->value);
	if (channels(it->value)) {
		using Type = ANIMATION::InterpolationType;
		ImGui::SetNextItemWidth(200);
		if (ImGui::BeginCombo("Outgoing interpolation", magic_enum::enum_name(it->curveType).data())) {
			for (auto type : magic_enum::enum_values<Type>()) {
				if (ImGui::Selectable(magic_enum::enum_name(type).data(), type == it->curveType)) {
					it->curveType = type;
					changed = true;
				}
			}
			ImGui::EndCombo();
		}
		if (it->curveType == Type::CUSTOM) {
			auto& curve = it->curve;
			float points[5] = { curve.mLeftTangent.x, curve.mLeftTangent.y, curve.mRightTangent.x, curve.mRightTangent.y };
			ImGui::Bezier("Curve", points);
			if (points[0] != curve.mLeftTangent.x || points[1] != curve.mLeftTangent.y || points[2] != curve.mRightTangent.x
				|| points[3] != curve.mRightTangent.y) {
				curve.mLeftTangent = { points[0], points[1] };
				curve.mRightTangent = { points[2], points[3] };
				changed = true;
			}
		}
	}
	ImGui::PopID();
	ImGui::PopID();
	return changed;
}

bool TimelineKeys::drawCurve(Descriptor& animation) {
	auto& keys = animation.trackFrames.at(mTrack);
	if (keys.empty() || !channels(keys.front().value)) {
		ImGui::TextDisabled("Select a numeric track with keys");
		return false;
	}
	int n = channels(keys.front().value);
	mChannel = std::min(mChannel, n - 1);
	const char* names[] = { "X", "Y", "Z", "W" };
	for (int i = 0; i < n && n > 1; ++i) {
		ImGui::RadioButton(names[i], &mChannel, i);
		ImGui::SameLine();
	}
	auto value = [&](const Frame& k) { return channelValue(k.value, mChannel); };
	auto bounds = std::ranges::minmax_element(keys, {}, value);
	float lo = value(*bounds.min), hi = value(*bounds.max);
	ImGui::TextDisabled("%.3f ... %.3f   Drag a point vertically", lo, hi);
	const auto origin = ImGui::GetCursorScreenPos();
	const float width = std::max(ImGui::GetContentRegionAvail().x, 80.f);
	constexpr float height = 140;
	ImGui::InvisibleButton("##channels", { width, height });
	auto* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(origin, { origin.x + width, origin.y + height }, ImGui::GetColorU32(ImGuiCol_FrameBg), ImGui::GetStyle().FrameRounding);
	draw->PushClipRect(origin, { origin.x + width, origin.y + height }, true);
	float scale = std::max(hi - lo, .1f) / (height - 38);
	auto point = [&](float frame, float v) {
		return ImVec2 { origin.x + 8 + (width - 16) * frame / std::max(1.f, animation.framesCount - 1),
			origin.y + height / 2 - (v - (lo + hi) / 2) / scale };
	};
	const auto color = ImGui::GetColorU32(ImGuiCol_PlotLines);
	for (size_t i = 1; i < keys.size(); ++i) {
		const auto& a = keys[i - 1];
		const auto& b = keys[i];
		auto last = point(a.frame, value(a));
		for (int j = 1; j <= 48; ++j) {
			float t = j / 48.f;
			float ease = a.curveType == ANIMATION::InterpolationType::CUSTOM ? MATH::CURVES::evaluateAtTime(a.curve, t)
																			 : ANIMATION::getEasingOrLinear(a.curveType)(t);
			auto p = point(std::lerp(float(a.frame), float(b.frame), t), std::lerp(value(a), value(b), ease));
			draw->AddLine(last, p, color, 2);
			last = p;
		}
	}
	bool changed = false;
	for (auto& k : keys) {
		const auto p = point(k.frame, value(k));
		const Key key { mTrack, k.frame };
		draw->AddCircleFilled(p, 5, mSelection.contains(key) ? ImGui::GetColorU32(selectedKeyColor) : color);
		auto mouse = ImGui::GetIO().MousePos;
		if (ImGui::IsItemHovered() && std::abs(mouse.x - p.x) < 7 && std::abs(mouse.y - p.y) < 7) {
			ImGui::SetTooltip("%d   %.4f", k.frame, value(k));
			if (ImGui::IsItemClicked()) {
				select(key);
				mDraggingValue = true;
				mDragScale = scale;
				mDragValue = value(k);
			}
		}
		if (mDraggingValue && ImGui::IsItemActive() && mActive == key) {
			float next = mDragValue - ImGui::GetMouseDragDelta().y * mDragScale;
			if (next != value(k)) {
				setChannel(k.value, mChannel, next);
				changed = true;
			}
		}
	}
	if (!ImGui::IsMouseDown(0)) {
		mDraggingValue = false;
	}
	draw->PopClipRect();
	return changed;
}
}
#endif
