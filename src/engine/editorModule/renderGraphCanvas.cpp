#include "renderPipelineEditor.h"
#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "imgui.h"
#include "imguiHelper/nodeEditor/imgui_node_editor.h"
#include "misc/cpp/imgui_stdlib.h"
#include <algorithm>
#include <magic_enum.hpp>
#include <map>
#include <set>
#include <stdexcept>

namespace IKIGAI::EDITOR {
namespace {
	namespace ed = ax::NodeEditor;
	using Access = RENDER::GRAPH::Access;
	constexpr ImVec4 readColor { .4f, .83f, .94f, 1 };
	constexpr ImVec4 writeColor { .97f, .68f, .37f, 1 };
	constexpr ImVec4 orderColor { .77f, .65f, .96f, 1 };
	constexpr ImVec4 targetColor { .39f, .85f, .62f, 1 };
	struct Node {
		std::string section;
		size_t index;
		std::string label;
		size_t id;
		ed::PinId pin(bool output) const {
			return ed::PinId(id + (output ? 2 : 1));
		}
		bool pass() const {
			return section == "Stages" || section == "StartStages";
		}
		bool resource() const {
			return section == "Textures" || section == "Buffers";
		}
	};
	struct Edge {
		size_t owner;
		std::string key;
		size_t index;
		std::string binding {};
	};
}
struct RenderPipelineEditor::Canvas {
	ed::EditorContext* editor = nullptr;
	std::set<size_t> positioned;
	std::string binding {};
	Canvas() {
		ed::Config config;
		config.SettingsFile = nullptr;
		config.NavigateButtonIndex = ImGuiMouseButton_Middle;
		config.EnableSmoothZoom = true;
		editor = ed::CreateEditor(&config);
	}
	~Canvas() {
		ed::DestroyEditor(editor);
	}

	static void connect(RenderPipelineEditor& view, const Node& from, const Node& to) {
		auto next = view.source();
		auto& source = next.at(from.section).at(from.index);
		auto& target = next.at(to.section).at(to.index);
		auto append = [](Json& owner, const char* key, const Json& item) {
			auto& list = array(owner, key);
			if (std::find(list.begin(), list.end(), item) != list.end()) {
				throw std::runtime_error("This connection already exists");
			}
			list.push_back(item);
		};
		if (from.pass() && to.section == "FrameBuffers") {
			source["FrameBuffer"] = to.label;
		}
		else if (from.section == "FrameBuffers" && to.section == "Textures") {
			if (target.contains("Resource") && field(target.at("Resource"), "TexType") == "DEPTH") {
				source["Depth"] = to.label;
			}
			else {
				append(source, "Textures", to.label);
			}
		}
		else if (from.resource() && to.pass() && (!explicitGraph(next) || to.section == "StartStages")) {
			if (!view.mCanvas || view.mCanvas->binding.empty()) {
				throw std::runtime_error("Enter a shader binding name before connecting a resource");
			}
			const char* key = from.section == "Textures" ? "Uniforms" : "BufferLinks";
			auto& bindings = target[key];
			auto existing = bindings.find(view.mCanvas->binding);
			if (existing != bindings.end() && !existing->is_string()) {
				throw std::runtime_error("This uniform already contains a constant");
			}
			bindings[view.mCanvas->binding] = from.label;
		}
		else if (!explicitGraph(next)) {
			throw std::runtime_error("Ordered passes use Up / Down. Enable Graph for After and versioned access.");
		}
		else if (from.section == "Stages" && to.section == "Stages") {
			append(target, "After", from.label);
		}
		else if ((from.section == "Stages" && to.resource()) || (to.section == "Stages" && from.resource())) {
			const bool write = from.pass();
			const auto& resource = write ? to : from;
			const auto& data = write ? target : source;
			auto access = write ? Access::ATTACHMENT_WRITE : Access::SAMPLED;
			if (resource.section == "Buffers") {
				access = field(data, "Type", "UNIFORM") == "UNIFORM" ? Access::UNIFORM : write ? Access::STORAGE_WRITE : Access::STORAGE_READ;
			}
			else if (write && field(source, "Draw") == "COMPUTE") {
				access = Access::STORAGE_WRITE;
			}
			if (view.mLinkAccess) {
				access = magic_enum::enum_values<Access>().at(view.mLinkAccess - 1);
			}
			if (RENDER::GRAPH::IsWrite(access) != write) {
				throw std::runtime_error("Reads point to a pass. Writes point to a resource.");
			}
			append(write ? source : target, "ResourceUses",
				{ { "Resource", resource.label }, { "Access", std::string(magic_enum::enum_name(access)) }, { "Version", view.mLinkVersion } });
		}
		else {
			throw std::runtime_error("Connect a frame pass to a resource, framebuffer or another frame pass.");
		}
		// Drag edits are transactional. The inspector can also hold a partially authored contract.
		view.inspect(next);
		view.mDocument.record(std::move(next));
		view.syncSelection();
		view.mStatus = "Connected";
	}
};

void RenderPipelineEditor::resetCanvas() {
	mCanvas.reset();
	mFit = true;
	mLayout = true;
}

void RenderPipelineEditor::drawCanvas() {
	const char* targets[] = { "Active backend", "OpenGL", "Vulkan", "DirectX 12", "Metal" };
	ImGui::SetNextItemWidth(145);
	if (ImGui::Combo("##backend", &mBackend, targets, IM_ARRAYSIZE(targets))) {
		validate();
	}
	ImGui::SetItemTooltip("Validation target. New creates an explicit graph for Vulkan and DX12.");
	if (mDocument.empty()) {
		return;
	}
	if (!mCanvas) {
		mCanvas = std::make_shared<Canvas>();
	}
	const bool explicitMode = explicitGraph(source());
	ImGui::SameLine();
	ImGui::TextDisabled("%s", explicitMode ? "Explicit" : "Ordered");
	if (explicitMode) {
		ImGui::SameLine();
		ImGui::SetNextItemWidth(170);
		auto label = mLinkAccess ? magic_enum::enum_names<Access>().at(mLinkAccess - 1).data() : "Auto access";
		if (ImGui::BeginCombo("##access", label)) {
			int i = 0;
			if (ImGui::Selectable("Auto access", !mLinkAccess)) {
				mLinkAccess = 0;
			}
			for (auto mode : magic_enum::enum_names<Access>()) {
				++i;
				if (ImGui::Selectable(mode.data(), mLinkAccess == i)) {
					mLinkAccess = i;
				}
			}
			ImGui::EndCombo();
		}
		ImGui::SameLine();
		ImGui::SetNextItemWidth(95);
		if (ImGui::InputInt("Version", &mLinkVersion)) {
			mLinkVersion = std::max(0, mLinkVersion);
		}
	}
	else {
		ImGui::SameLine();
		ImGui::SetNextItemWidth(210);
		ImGui::InputTextWithHint("##binding", "Shader binding name", &mCanvas->binding);
		ImGui::SetItemTooltip("Enter a uniform or buffer name, then drag a resource output to a pass.");
	}
	ImGui::TextColored(orderColor, "Order");
	ImGui::SameLine();
	ImGui::TextColored(readColor, "Read");
	ImGui::SameLine();
	ImGui::TextColored(writeColor, "Write");
	ImGui::SameLine();
	ImGui::TextColored(targetColor, "Target");
	ImGui::SameLine();
	ImGui::TextDisabled("| Drag pins, Del unlink, MMB pan, wheel zoom");

	auto* previous = ed::GetCurrentEditor();
	ed::SetCurrentEditor(mCanvas->editor);
	const bool editable = !busy() && !mJsonChanged;
	ed::EnableShortcuts(editable);
	ed::Begin("Render graph canvas");
	std::vector<Node> nodes;
	std::map<std::pair<std::string, std::string>, size_t> lookup;
	float heights[3] = {};
	size_t group = 0;
	for (const std::string section : { "Stages", "StartStages", "Buffers", "Textures", "FrameBuffers" }) {
		const auto& items = entries(source(), section);
		++group;
		for (size_t i = 0; i < items.size(); ++i) {
			// Separate id ranges keep other columns stationary on insertion.
			Node n { section, i, name(items[i], i), (i * 6 + group) * 4 };
			lookup.emplace(std::pair(section, n.label), nodes.size());
			nodes.push_back(n);
			const auto& item = items[i];
			const auto id = ed::NodeId(n.id);
			const int column = n.pass() ? 1 : n.resource() ? 0 : 2;
			const auto color = n.pass() ? orderColor : n.resource() ? readColor : targetColor;
			if (mCanvas->positioned.insert(n.id).second || mLayout) {
				ed::SetNodePosition(id, { column * 370.f, heights[column] });
			}
			ed::BeginNode(id);
			ImGui::TextColored(color, "%s  /  %zu", section.c_str(), i + 1);
			ImGui::TextUnformatted(n.label.c_str());
			ed::BeginPin(n.pin(false), ed::PinKind::Input);
			ed::PinPivotAlignment({ 0, .5f });
			ImGui::TextColored(readColor, "> In");
			ed::EndPin();
			ImGui::SameLine(148);
			ed::BeginPin(n.pin(true), ed::PinKind::Output);
			ed::PinPivotAlignment({ 1, .5f });
			ImGui::TextColored(writeColor, "Out >");
			ed::EndPin();
			if (n.pass()) {
				ImGui::TextDisabled("%s%s", field(item, "Draw").c_str(), flag(item, "Enabled", true) ? "" : "  (disabled)");
				for (auto& use : entries(item, "ResourceUses")) {
					auto mode = field(use, "Access");
					auto access = magic_enum::enum_cast<Access>(mode);
					auto version = use.contains("Version") ? use.at("Version").dump() : "?";
					ImGui::TextColored(access && RENDER::GRAPH::IsWrite(*access) ? writeColor : readColor, "%s @%s  %s",
						field(use, "Resource").c_str(), version.c_str(), mode.c_str());
				}
				for (auto& dep : entries(item, "After")) {
					if (dep.is_string()) {
						ImGui::TextColored(orderColor, "After %s", dep.get_ref<const std::string&>().c_str());
					}
				}
			}
			else if (section == "Textures") {
				ImGui::TextDisabled("%s%s", field(item, "Size", "DISPLAY").c_str(),
					flag(item, "Transient")		? "  transient"
						: flag(item, "History") ? "  history"
												: "");
			}
			else if (section == "Buffers") {
				ImGui::TextDisabled("%s", field(item, "Type", "UNIFORM").c_str());
			}
			ed::EndNode();
			heights[column] += std::max(132.f, ed::GetNodeSize(id).y + 32.f);
		}
	}
	mFit |= mLayout;
	mLayout = false;
	std::vector<Edge> edges;
	for (size_t i = 0; i < nodes.size(); ++i) {
		const auto& n = nodes[i];
		const auto& item = source().at(n.section).at(n.index);
		auto link = [&](const std::string& section, const std::string& name, bool output, ImVec4 color, const std::string& key = "",
						size_t index = SIZE_MAX, const std::string& binding = {}) {
			if (name.empty()) {
				return;
			}
			auto it = lookup.find({ section, name });
			if (it == lookup.end() && section == "Textures") {
				it = lookup.find({ "Buffers", name });
			}
			if (it == lookup.end() && section == "Textures" && name.ends_with("Previous")) {
				it = lookup.find({ "Textures", name.substr(0, name.size() - 8) });
			}
			if (it == lookup.end()) {
				return;
			}
			const auto& other = nodes[it->second];
			edges.push_back({ i, key, index, binding });
			ed::Link(ed::LinkId(edges.size() * 4 + 3), (output ? n : other).pin(true), (output ? other : n).pin(false), color, 2.f);
		};
		auto links = [&](const char* key, const char* section, bool output, ImVec4 color) {
			const auto& list = entries(item, key);
			for (size_t j = 0; j < list.size(); ++j) {
				if (list[j].is_string()) {
					link(section, list[j].get_ref<const std::string&>(), output, color, key, j);
				}
			}
		};
		if (n.pass()) {
			if (n.index && (!explicitMode || n.section == "StartStages")) {
				link(n.section, nodes[i - 1].label, false, orderColor);
			}
			links("After", "Stages", false, orderColor);
			link("FrameBuffers", field(item, "FrameBuffer"), true, targetColor, "FrameBuffer");
			const auto& uses = entries(item, "ResourceUses");
			for (size_t j = 0; j < uses.size(); ++j) {
				auto mode = magic_enum::enum_cast<Access>(field(uses[j], "Access"));
				bool write = mode && RENDER::GRAPH::IsWrite(*mode);
				link("Textures", field(uses[j], "Resource"), write, write ? writeColor : readColor, "ResourceUses", j);
			}
			links("Reads", "Textures", false, readColor);
			links("Writes", "Textures", true, writeColor);
			for (auto key : { "Uniforms", "BufferLinks", "Bindings" }) {
				if (!item.contains(key) || !item.at(key).is_object()) {
					continue;
				}
				for (const auto& [binding, value] : item.at(key).items()) {
					if (!value.is_string()) {
						continue;
					}
					const auto& sources = value.get_ref<const std::string&>();
					size_t begin = 0;
					for (;;) {
						const auto end = sources.find(',', begin);
						auto input = sources.substr(begin, end - begin);
						if (std::none_of(uses.begin(), uses.end(), [&](auto& use) { return field(use, "Resource") == input; })) {
							const bool single = begin == 0 && end == std::string::npos;
							link(std::string_view(key) == "BufferLinks" ? "Buffers" : "Textures", input, false, readColor, single ? key : "",
								SIZE_MAX, binding);
						}
						if (end == std::string::npos) {
							break;
						}
						begin = end + 1;
					}
				}
			}
		}
		else if (n.section == "FrameBuffers") {
			links("Textures", "Textures", true, targetColor);
			link("Textures", field(item, "Depth"), true, targetColor, "Depth");
		}
	}
	if (mFocusNode) {
		for (auto& n : nodes) {
			if (mSection == n.section && mIndex == n.index) {
				ed::SelectNode(ed::NodeId(n.id));
				ed::NavigateToSelection();
				mFit = false;
				break;
			}
		}
		mFocusNode = false;
	}
	else if (editable && ed::HasSelectionChanged()) {
		ed::NodeId id;
		if (ed::GetSelectedNodes(&id, 1) > 0) {
			for (auto& n : nodes) {
				if (id.Get() == n.id) {
					select(n.section, n.index, false);
					break;
				}
			}
		}
	}
	if (mFit) {
		ed::NavigateToContent();
		mFit = false;
	}
	const Node* from = nullptr;
	const Node* to = nullptr;
	std::set<size_t, std::greater<>> removed;
	if (editable) {
		if (ed::BeginCreate()) {
			ed::PinId first, second;
			if (ed::QueryNewLink(&first, &second) && first && second) {
				if (first.Get() % 4 == 1) {
					std::swap(first, second);
				}
				if (first.Get() % 4 == 2 && second.Get() % 4 == 1 && first.Get() / 4 != second.Get() / 4) {
					if (ed::AcceptNewItem()) {
						for (auto& n : nodes) {
							if (first == n.pin(true)) {
								from = &n;
							}
							if (second == n.pin(false)) {
								to = &n;
							}
						}
					}
				}
				else {
					ed::RejectNewItem();
				}
			}
		}
		ed::EndCreate();
		if (ed::BeginDelete()) {
			ed::LinkId id;
			while (ed::QueryDeletedLink(&id)) {
				auto index = id.Get() / 4 - 1;
				if (index < edges.size() && !edges[index].key.empty()) {
					if (ed::AcceptDeletedItem()) {
						removed.insert(index);
					}
				}
				else {
					ed::RejectDeletedItem();
				}
			}
			ed::NodeId node;
			while (ed::QueryDeletedNode(&node)) {
				ed::RejectDeletedItem();
			}
		}
		ed::EndDelete();
	}
	ed::End();
	ed::SetCurrentEditor(previous);
	if (from && to) {
		run([&] { Canvas::connect(*this, *from, *to); });
	}
	else if (!removed.empty()) {
		auto next = source();
		for (auto index : removed) {
			auto& edge = edges[index];
			auto& owner = nodes[edge.owner];
			auto& item = next.at(owner.section).at(owner.index);
			if (!edge.binding.empty()) {
				item.at(edge.key).erase(edge.binding);
			}
			else if (edge.index == SIZE_MAX) {
				item.erase(edge.key);
			}
			else {
				item.at(edge.key).erase(edge.index);
			}
		}
		record(std::move(next));
	}
}
}
#endif
