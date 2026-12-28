#include "scriptUi.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"
#include <algorithm>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace IKIGAI::UI {
namespace {
	constexpr std::size_t MaxDepth = 32;
	constexpr float MaxCoordinate = 1000000.f;
	constexpr float MaxCanvasSize = 16384.f;
	constexpr std::size_t MaxComboItems = 4096;

	void checkId(const std::string& id) {
		if (id.empty() || id.find('\0') != std::string::npos || id.find("###") != std::string::npos) {
			throw std::invalid_argument("Expected a non-empty ID without NUL or ###");
		}
	}

	struct Call {
		std::string_view name;
		const std::vector<Json>& args;

		void expect(std::size_t min, std::size_t max) const {
			if (args.size() < min || args.size() > max) {
				throw std::invalid_argument("UI." + std::string(name) + " expects "
					+ (min == max ? std::to_string(min) : std::to_string(min) + " to " + std::to_string(max)) + " arguments");
			}
		}
		void expect(std::size_t count) const {
			expect(count, count);
		}
		const std::string& text(std::size_t index) const {
			const auto& value = args.at(index);
			CheckValue(ValueType::String, value);
			const auto& result = value.get_ref<const std::string&>();
			if (result.find('\0') != std::string::npos) {
				throw std::invalid_argument("UI strings cannot contain NUL");
			}
			return result;
		}
		bool boolean(std::size_t index) const {
			const auto& value = args.at(index);
			CheckValue(ValueType::Boolean, value);
			return value.get<bool>();
		}
		int integer(std::size_t index) const {
			const auto& value = args.at(index);
			CheckValue(ValueType::Integer, value);
			const auto number = value.get<int64_t>();
			// ImGui slider arithmetic requires bounds within half the signed range.
			if (number < std::numeric_limits<int>::min() / 2 || number > std::numeric_limits<int>::max() / 2) {
				throw std::out_of_range("UI integer outside the supported range");
			}
			return static_cast<int>(number);
		}
		float number(std::size_t index, float limit = std::numeric_limits<float>::max() / 2) const {
			const auto& value = args.at(index);
			CheckValue(ValueType::Number, value);
			const auto number = value.get<double>();
			if (number < -limit || number > limit) {
				throw std::out_of_range("UI number outside the supported range");
			}
			return static_cast<float>(number);
		}
		ImU32 color(std::size_t index) const {
			const auto& value = text(index);
			if ((value.size() != 7 && value.size() != 9) || value.front() != '#') {
				throw std::invalid_argument("Expected #RRGGBB or #RRGGBBAA");
			}
			const auto* end = value.data() + value.size();
			unsigned int rgba = 0;
			const auto result = std::from_chars(value.data() + 1, end, rgba, 16);
			if (result.ec != std::errc {} || result.ptr != end) {
				throw std::invalid_argument("Expected hexadecimal color digits");
			}
			if (value.size() == 7) {
				rgba = (rgba << 8) | 0xffu;
			}
			return ImGui::GetColorU32(IM_COL32(rgba >> 24, (rgba >> 16) & 0xffu, (rgba >> 8) & 0xffu, rgba & 0xffu));
		}
	};
}

std::span<const std::string_view> ScriptUi::functions() {
	static constexpr std::string_view names[] = { "Text", "Button", "Checkbox", "InputText", "SliderFloat", "SliderInt", "Combo", "SameLine",
		"Separator", "BeginGroup", "EndGroup", "BeginRow", "EndRow", "WidgetId", "BeginCanvas", "EndCanvas", "Line", "Rect", "DrawText", "MouseX",
		"MouseY", "Hovered", "Clicked", "Active" };
	return names;
}

ScriptUi::ScriptUi(const std::string& nodeId)
	: mNodeId(nodeId) {
	checkId(nodeId);
	const auto* context = ImGui::GetCurrentContext();
	if (!context || !context->WithinFrameScope || !context->CurrentWindow || context->CurrentWindow->SkipItems) {
		throw std::logic_error("Script UI requires a visible window in an active ImGui frame");
	}
	mLayout.reserve(MaxDepth);
	ImGui::PushID(mNodeId.c_str());
	mDrawing = true;
}

ScriptUi::~ScriptUi() noexcept {
	unwind();
}

void ScriptUi::unwind() noexcept {
	if (!mDrawing) {
		return;
	}
	while (!mLayout.empty()) {
		if (mLayout.back().scope == Scope::Canvas) {
			mCanvas.drawList->PopClipRect();
		}
		else {
			ImGui::EndGroup();
		}
		mLayout.pop_back();
	}
	ImGui::PopID();
	mDrawing = false;
}

void ScriptUi::finish() {
	if (!mDrawing) {
		throw std::logic_error("Script UI draw already finished");
	}
	const bool balanced = mLayout.empty();
	unwind();
	if (!balanced) {
		throw std::logic_error("Unclosed UI group, row or canvas");
	}
}

void ScriptUi::nextItem() {
	if (!mLayout.empty()) {
		auto& parent = mLayout.back();
		mSameLine |= parent.scope == Scope::Row && parent.hasItem;
		parent.hasItem = true;
	}
	if (mSameLine) {
		ImGui::SameLine();
		mSameLine = false;
	}
}

void ScriptUi::nextControl(const std::string& label) {
	checkId(label);
	if (!mControlIds.insert(ImGui::GetID(label.c_str())).second) {
		throw std::invalid_argument("Duplicate UI control ID '" + label + "'");
	}
	nextItem();
}

void ScriptUi::begin(Scope scope) {
	if (mLayout.size() >= MaxDepth) {
		throw std::logic_error("UI nesting limit exceeded");
	}
	if (scope != Scope::Canvas) {
		nextItem();
		ImGui::BeginGroup();
	}
	mLayout.push_back({ scope });
}

void ScriptUi::end(Scope scope) {
	if (mLayout.empty() || mLayout.back().scope != scope) {
		throw std::logic_error("Mismatched UI group, row or canvas");
	}
	if (scope == Scope::Canvas) {
		mCanvas.drawList->PopClipRect();
		mCanvas = {};
	}
	else {
		ImGui::EndGroup();
	}
	mSameLine = false;
	mLayout.pop_back();
}

Json ScriptUi::drawCanvas(std::string_view name, const std::vector<Json>& args) {
	const Call call { name, args };
	if (name == "EndCanvas") {
		call.expect(0);
		end(Scope::Canvas);
		return nullptr;
	}
	if (name == "MouseX" || name == "MouseY") {
		call.expect(0);
		const auto mouse = ImGui::GetMousePos();
		if (!ImGui::IsMousePosValid(&mouse)) {
			return -1.f;
		}
		return name == "MouseX" ? mouse.x - mCanvas.originX : mouse.y - mCanvas.originY;
	}
	if (name == "Hovered" || name == "Clicked" || name == "Active") {
		call.expect(0);
		return name == "Hovered" ? mCanvas.hovered : name == "Clicked" ? mCanvas.clicked : mCanvas.active;
	}
	const auto point = [&](std::size_t index) {
		return ImVec2 { mCanvas.originX + call.number(index, MaxCoordinate), mCanvas.originY + call.number(index + 1, MaxCoordinate) };
	};
	if (name == "DrawText") {
		call.expect(4);
		mCanvas.drawList->AddText(point(0), call.color(3), call.text(2).c_str());
		return nullptr;
	}
	if (name != "Line" && name != "Rect") {
		throw std::logic_error("UI." + std::string(name) + " is unavailable inside a canvas");
	}
	call.expect(5, 6);
	const auto first = point(0);
	const auto second = point(2);
	const auto color = call.color(4);
	if (name == "Line") {
		const float thickness = args.size() == 6 ? call.number(5, 256.f) : 1.f;
		if (thickness <= 0.f) {
			throw std::invalid_argument("Line thickness must be positive");
		}
		mCanvas.drawList->AddLine(first, second, color, thickness);
	}
	else {
		const ImVec2 min { std::min(first.x, second.x), std::min(first.y, second.y) };
		const ImVec2 max { std::max(first.x, second.x), std::max(first.y, second.y) };
		if (args.size() == 6 && call.boolean(5)) {
			mCanvas.drawList->AddRectFilled(min, max, color);
		}
		else {
			mCanvas.drawList->AddRect(min, max, color);
		}
	}
	return nullptr;
}

Json ScriptUi::invoke(std::string_view name, const std::vector<Json>& args) {
	if (!mDrawing) {
		throw std::logic_error("Script UI is outside the draw callback");
	}
	const Call call { name, args };
	if (name == "WidgetId") {
		call.expect(0);
		return mNodeId;
	}
	if (mCanvas.drawList) {
		return drawCanvas(name, args);
	}
	if (name == "BeginCanvas") {
		call.expect(3);
		const auto& id = call.text(0);
		const ImVec2 size { call.number(1, MaxCanvasSize), call.number(2, MaxCanvasSize) };
		if (size.x < 1.f || size.y < 1.f) {
			throw std::invalid_argument("Canvas dimensions must be at least one pixel");
		}
		if (mLayout.size() >= MaxDepth) {
			throw std::logic_error("UI nesting limit exceeded");
		}
		nextControl(id);
		ImGui::InvisibleButton(id.c_str(), size);
		const auto origin = ImGui::GetItemRectMin();
		mCanvas = { ImGui::GetWindowDrawList(), origin.x, origin.y, ImGui::IsItemHovered(ImGuiHoveredFlags_NoNavOverride),
			ImGui::IsItemClicked(ImGuiMouseButton_Left), ImGui::IsItemActive() };
		mCanvas.drawList->PushClipRect(origin, ImGui::GetItemRectMax(), true);
		begin(Scope::Canvas);
	}
	else if (name == "Text") {
		call.expect(1);
		const auto& text = call.text(0);
		nextItem();
		ImGui::TextUnformatted(text.c_str());
	}
	else if (name == "Button") {
		call.expect(1);
		const auto& label = call.text(0);
		nextControl(label);
		return ImGui::Button(label.c_str());
	}
	else if (name == "Checkbox") {
		call.expect(2);
		const auto& label = call.text(0);
		bool value = call.boolean(1);
		nextControl(label);
		ImGui::Checkbox(label.c_str(), &value);
		return value;
	}
	else if (name == "InputText") {
		call.expect(2);
		const auto& label = call.text(0);
		auto value = call.text(1);
		nextControl(label);
		ImGui::InputText(label.c_str(), &value);
		return value;
	}
	else if (name == "SliderFloat" || name == "SliderInt") {
		call.expect(4);
		const auto& label = call.text(0);
		const auto slider = [&]<typename T>(T value, T min, T max) {
			if (min >= max || value < min || value > max) {
				throw std::invalid_argument("Slider requires min < max and a value within the bounds");
			}
			nextControl(label);
			if constexpr (std::is_same_v<T, float>) {
				ImGui::SliderFloat(label.c_str(), &value, min, max, "%.3f", ImGuiSliderFlags_AlwaysClamp);
			}
			else {
				ImGui::SliderInt(label.c_str(), &value, min, max, "%d", ImGuiSliderFlags_AlwaysClamp);
			}
			return value;
		};
		if (name == "SliderFloat") {
			return slider(call.number(1), call.number(2), call.number(3));
		}
		return slider(call.integer(1), call.integer(2), call.integer(3));
	}
	else if (name == "Combo") {
		call.expect(3, MaxComboItems + 2);
		const auto& label = call.text(0);
		int index = call.integer(1);
		std::vector<const char*> items;
		items.reserve(args.size() - 2);
		for (std::size_t i = 2; i < args.size(); ++i) {
			items.push_back(call.text(i).c_str());
		}
		if (index < 0 || static_cast<std::size_t>(index) >= items.size()) {
			throw std::out_of_range("Combo index must be zero-based and within the list");
		}
		nextControl(label);
		ImGui::Combo(label.c_str(), &index, items.data(), static_cast<int>(items.size()));
		return index;
	}
	else if (name == "SameLine") {
		call.expect(0);
		mSameLine = true;
	}
	else if (name == "Separator") {
		call.expect(0);
		nextItem();
		ImGui::Separator();
	}
	else if (name == "BeginGroup" || name == "BeginRow") {
		call.expect(0);
		begin(name == "BeginGroup" ? Scope::Group : Scope::Row);
	}
	else if (name == "EndGroup" || name == "EndRow") {
		call.expect(0);
		end(name == "EndGroup" ? Scope::Group : Scope::Row);
	}
	else {
		throw std::logic_error("Unknown UI function or missing BeginCanvas for UI." + std::string(name));
	}
	return nullptr;
}
}
