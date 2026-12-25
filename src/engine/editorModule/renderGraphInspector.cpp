#include "renderPipelineEditor.h"
#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "renderModule/gameRenderer.h"
#include <algorithm>
#include <magic_enum.hpp>

namespace IKIGAI::EDITOR {
namespace {
	template <class Enum> std::vector<std::string> choices() {
		std::vector<std::string> values;
		for (auto label : magic_enum::enum_names<Enum>()) {
			values.emplace_back(label);
		}
		return values;
	}
	bool chooser(const char* key, std::string& value, const std::vector<std::string>& values) {
		bool changed = false;
		if (ImGui::BeginCombo(key, value.empty() ? "(none)" : value.c_str())) {
			int i = 0;
			for (const auto& option : values) {
				ImGui::PushID(i++);
				if (ImGui::Selectable(option.empty() ? "(none)" : option.c_str(), option == value)) {
					value = option;
					changed = true;
				}
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		return changed;
	}
}
void RenderPipelineEditor::add(const std::string& section) {
	if (!finishEdits()) {
		return;
	}
	auto next = source();
	auto& list = array(next, section);
	Json item = Json::object();
	if (section == "Stages" || section == "StartStages") {
		item["Draw"] = "CLEAR";
	}
	if (section == "Textures") {
		item["Resource"] = { { "UseMipmap", false }, { "Channels", 4 } };
	}
	if (section == "Buffers") {
		item["Size"] = 64;
	}
	if (section == "FrameBuffers") {
		item["Textures"] = Json::array();
	}
	if (section == "LightPasses") {
		for (auto key : { "InitStages", "CaptureStages", "ResolveStages" }) {
			item[key] = Json::array();
		}
	}
	item["Name"] = uniqueName(next, section, section == "Stages" ? "Pass" : section.substr(0, section.size() - 1));
	auto index = list.size();
	list.push_back(std::move(item));
	record(std::move(next));
	select(section, index);
}
void RenderPipelineEditor::drawSections() {
	if (mDocument.empty()) {
		ImGui::TextWrapped("Choose New, Open or Active to begin.");
		return;
	}
	ImGui::BeginDisabled(busy());
	ImGui::SetNextItemWidth(-1);
	ImGui::InputTextWithHint("##filter", "Find by name", &mFilter);
	for (auto key : { "Pipeline", "Graph", "Execution", "Settings" }) {
		if (ImGui::Selectable(key, mSection == key)) {
			select(key);
		}
	}
	for (const std::string section : { "Stages", "Textures", "FrameBuffers", "Buffers", "StartStages", "LightPasses" }) {
		ImGui::PushID(section.c_str());
		ImGui::Separator();
		if (ImGui::SmallButton("+")) {
			run([&] { add(section); });
		}
		ImGui::SameLine();
		const auto& items = entries(source(), section);
		const bool expanded = ImGui::TreeNodeEx("##list", ImGuiTreeNodeFlags_DefaultOpen, "%s (%zu)", section.c_str(), items.size());
		if (expanded) {
			for (size_t i = 0; i < items.size(); ++i) {
				auto label = name(items[i], i);
				if (!mFilter.empty() && label.find(mFilter) == std::string::npos) {
					continue;
				}
				ImGui::PushID(static_cast<int>(i));
				bool clicked = ImGui::Selectable(label.c_str(), mSection == section && mIndex == i);
				ImGui::PopID();
				if (clicked) {
					select(section, i);
					break;
				}
			}
			ImGui::TreePop();
		}
		ImGui::PopID();
	}
	ImGui::EndDisabled();
}
void RenderPipelineEditor::drawDetails() {
	if (mDocument.empty()) {
		return;
	}
	ImGui::BeginDisabled(busy());
	ImGui::SeparatorText(mSection.c_str());
	ImGui::PushID(mSection.c_str());
	ImGui::PushID(static_cast<int>(mIndex.value_or(SIZE_MAX)));
	ImGui::BeginDisabled(mJsonChanged);
	if (mIndex) {
		const size_t index = *mIndex;
		int move = 0;
		if (ImGui::SmallButton("Up") && index > 0) {
			move = -1;
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Down") && index + 1 < entries(source(), mSection).size()) {
			move = 1;
		}
		ImGui::SameLine();
		bool duplicate = ImGui::SmallButton("Duplicate");
		ImGui::SameLine();
		bool remove = ImGui::SmallButton("Remove");
		if (move || duplicate || remove) {
			auto next = source();
			auto& list = next.at(mSection);
			if (remove) {
				list.erase(index);
			}
			else if (duplicate) {
				auto copy = list.at(index);
				if (copy.is_object()) {
					copy["Name"] = uniqueName(next, mSection, name(copy, index) + "Copy");
				}
				list.push_back(std::move(copy));
				mIndex = list.size() - 1;
			}
			else {
				mIndex = index + move;
				std::swap(list.at(index), list.at(*mIndex));
			}
			record(std::move(next));
			mFocusNode = true;
		}
	}
	ImGui::PushItemWidth(-116);
	run([this] {
		drawForm();
		drawPreview();
	});
	ImGui::PopItemWidth();
	ImGui::EndDisabled();
	if (ImGui::CollapsingHeader("Advanced JSON")) {
		if (ImGui::InputTextMultiline("##source", &mEditText, { -1, 260 }, ImGuiInputTextFlags_AllowTabInput)) {
			mJsonChanged = true;
		}
		if (ImGui::Button("Apply JSON")) {
			finishEdits();
		}
		ImGui::SameLine();
		if (ImGui::Button("Revert text")) {
			syncSelection();
			validate();
		}
	}
	ImGui::PopID();
	ImGui::PopID();
	ImGui::EndDisabled();
	if (!ImGui::IsAnyItemActive()) {
		mDocument.endGesture();
	}
}

void RenderPipelineEditor::drawForm() {
	auto* selected = selectedValue(source());
	if (selected && !selected->is_object()) {
		return;
	}
	// Keep unexposed fields in the original document, including project extensions.
	const Json empty = Json::object();
	const Json& initial = selected ? *selected : empty;
	Json item = Json::object();
	if (mSection == "Pipeline") {
		for (auto key : { "Name", "SettingsAsset", "TemporalJitter", "DirectXrOutput" }) {
			if (initial.contains(key)) {
				item[key] = initial.at(key);
			}
		}
	}
	else {
		item = initial;
	}
	bool changed = false;
	unsigned gesture = 0;
	auto edit = [&] {
		changed = true;
		if (ImGui::IsItemActive()) {
			gesture = ImGui::GetItemID();
		}
	};
	auto input = [&](const char* key) {
		auto value = field(item, key);
		if (ImGui::InputText(key, &value)) {
			item[key] = value;
			edit();
		}
	};
	auto check = [&](Json& data, const char* key, bool fallback = false) {
		auto value = flag(data, key, fallback);
		if (ImGui::Checkbox(key, &value)) {
			data[key] = value;
			edit();
		}
	};
	auto number = [&](Json& data, const char* key, int fallback = 0, int minimum = 0) {
		int value = data.contains(key) && data.at(key).is_number_integer() ? data.at(key).get<int>() : fallback;
		if (ImGui::InputInt(key, &value)) {
			data[key] = std::max(minimum, value);
			edit();
		}
	};
	auto combo = [&](Json& data, const char* key, const auto& options, std::string fallback = "") {
		auto value = field(data, key, fallback);
		if (chooser(key, value, options)) {
			data[key] = value;
			edit();
		}
	};
	auto names = [&](const char* section) {
		std::vector<std::string> result = { "" };
		for (auto& entry : entries(source(), section)) {
			result.push_back(field(entry, "Name"));
			if (flag(entry, "History")) {
				result.push_back(result.back() + "Previous");
			}
		}
		return result;
	};
	auto resources = names("Textures");
	auto buffers = names("Buffers");
	resources.insert(resources.end(), buffers.begin() + 1, buffers.end());
	auto list = [&](const char* key, const auto& options) {
		if (item.contains(key) && !item.at(key).is_array()) {
			throw std::runtime_error(std::string("Expected array in ") + key);
		}
		ImGui::PushID(key);
		ImGui::SeparatorText(key);
		const auto& values = entries(item, key);
		for (size_t i = 0; i < values.size(); ++i) {
			ImGui::PushID(static_cast<int>(i));
			std::string current = values[i].is_string() ? values[i].get<std::string>() : "";
			ImGui::SetNextItemWidth(-30);
			if (chooser("##value", current, options)) {
				item[key][i] = current;
				edit();
			}
			ImGui::SameLine();
			bool remove = ImGui::SmallButton("x");
			ImGui::PopID();
			if (remove) {
				item[key].erase(i);
				changed = true;
				break;
			}
		}
		std::string value;
		if (chooser("Add", value, options) && !value.empty() && std::find(values.begin(), values.end(), value) == values.end()) {
			item[key].push_back(value);
			changed = true;
		}
		ImGui::PopID();
	};
	if (mIndex || mSection == "Pipeline") {
		input("Name");
	}
	if (mSection == "Pipeline") {
		input("SettingsAsset");
		check(item, "TemporalJitter");
		check(item, "DirectXrOutput");
		ImGui::TextWrapped("Save the active pipeline first. Apply graph rebuilds passes and targets between frames. Apply settings only reloads "
						   "Settings and SettingsAsset.");
	}
	else if (mSection == "Graph") {
		check(item, "Enabled");
		check(item, "Aliasing");
		ImGui::TextWrapped("Explicit passes require Vulkan or DX12. Imported inputs start at version 0. Each write creates the next version.");
		list("Imports", resources);
		list("Exports", resources);
	}
	else if (mSection == "Execution") {
		for (auto key : { "AsyncCompute", "GpuShadowViews", "GpuMaterialTable", "GpuGeometryPool" }) {
			check(item, key);
		}
	}
	else if (mSection == "Settings") {
		number(item, "MaterialAnisotropy", 1, 1);
		ImGui::TextWrapped("Edit texture and material overrides under Advanced JSON.");
	}
	else if (mSection == "Textures") {
		input("Path");
		combo(item, "Size", choices<RENDER::RenderGraphPipeline::TextureDesc::SizeBase>(), "DISPLAY");
		float scale = item.contains("Scale") && item.at("Scale").is_number() ? item.at("Scale").get<float>() : 1.f;
		if (ImGui::DragFloat("Scale", &scale, .01f, .01f, 16.f, "%.2f", ImGuiSliderFlags_AlwaysClamp)) {
			item["Scale"] = scale;
			edit();
		}
		for (auto key : { "Persistent", "Transient", "History", "FullMipChain" }) {
			check(item, key);
		}
		auto& resource = item["Resource"];
		combo(resource, "TexType", choices<RENDER::TextureType>(), "TEXTURE_2D");
		combo(resource, "PixelType", choices<RENDER::PixelFormat>(), "RGBA_INT");
		for (auto key : { "Width", "Height", "Depth", "Channels", "MipMapCount" }) {
			number(resource, key);
		}
		check(resource, "Storage");
		check(resource, "UseMipmap", true);
		if (resource.is_null() && !initial.contains("Resource")) {
			item.erase("Resource");
		}
	}
	else if (mSection == "Buffers") {
		combo(item, "Type", choices<RENDER::RenderGraphPipeline::BufferType>(), "UNIFORM");
		for (auto key : { "Size", "Count", "Stride" }) {
			number(item, key);
		}
	}
	else if (mSection == "FrameBuffers") {
		list("Textures", names("Textures"));
		combo(item, "Depth", names("Textures"));
		number(item, "Layer");
		number(item, "Mip");
	}
	else if (mSection == "LightPasses") {
		input("ShadowProviderStage");
		number(item, "ShadowBudget", -1, -1);
		number(item, "VolumeLightLimit", -1, -1);
	}
	else if (mSection == "Stages" || mSection == "StartStages") {
		combo(item, "Draw", choices<RENDER::DrawContent>());
		input("Material");
		combo(item, "FrameBuffer", names("FrameBuffers"));
		for (auto key : { "Enabled", "ClearColor", "ClearDepth" }) {
			check(item, key, true);
		}
		for (auto bindings : { "Uniforms", "BufferLinks", "Bindings" }) {
			if (!item.contains(bindings) || !item.at(bindings).is_object()) {
				continue;
			}
			if (!ImGui::TreeNode(bindings)) {
				continue;
			}
			for (auto& [key, value] : item[bindings].items()) {
				if (!value.is_string()) {
					continue;
				}
				auto inputName = value.get<std::string>();
				if (ImGui::InputText(key.c_str(), &inputName)) {
					value = inputName;
					edit();
				}
			}
			ImGui::TreePop();
		}
		if (field(item, "Draw") == "COMPUTE") {
			input("Program");
			combo(item, "DispatchTexture", names("Textures"));
		}
		if (mSection == "Stages" && (explicitGraph(source()) || item.contains("After") || item.contains("ResourceUses"))) {
			check(item, "SideEffect");
			combo(item, "Queue", choices<RENDER::GRAPH::Queue>(), "GRAPHICS");
			list("After", names("Stages"));
			ImGui::SeparatorText("Resource uses");
			const auto size = entries(item, "ResourceUses").size();
			for (size_t i = 0; i < size; ++i) {
				auto& use = item["ResourceUses"][i];
				ImGui::PushID(static_cast<int>(i));
				if (use.is_object()) {
					combo(use, "Resource", resources);
					combo(use, "Access", choices<RENDER::GRAPH::Access>());
					number(use, "Version");
				}
				bool remove = ImGui::SmallButton("Remove use");
				ImGui::PopID();
				if (remove) {
					item["ResourceUses"].erase(i);
					changed = true;
					break;
				}
				ImGui::Separator();
			}
			if (ImGui::Button("Add use")) {
				array(item, "ResourceUses")
					.push_back({ { "Resource", resources.size() > 1 ? resources[1] : "" }, { "Access", "SAMPLED" }, { "Version", 1 } });
				changed = true;
			}
		}
	}
	if (!changed) {
		return;
	}
	auto next = source();
	if (mSection == "Pipeline") {
		next.update(item);
	}
	else if (mIndex) {
		next[mSection][*mIndex] = std::move(item);
	}
	else {
		next[mSection] = std::move(item);
	}
	record(std::move(next), gesture);
}
}
#endif
