#include "renderPipelineEditor.h"
#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "imgui.h"
#include "imguiViewsModule/viewHost.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "renderModule/renderGraph/pipelinePreparation.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/jsonLoader.h"
#include "resourceModule/serviceManager.h"
#include <algorithm>
#include <filesystem>
#include <magic_enum.hpp>
#include <set>
#include <stdexcept>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	using Backend = RENDER::RenderSettings::Backend;
	constexpr auto viewPath = "/ui/windows/render-pipeline.json";
	Backend target(int index) {
		switch (index) {
		case 1:
			return Backend::OPENGL;
		case 2:
			return Backend::VULKAN;
		case 3:
			return Backend::DIRECTX12;
		case 4:
			return Backend::METAL;
		default:
			return RENDER::DriverInterface::settings.backend;
		}
	}
	std::string normalize(const std::string& path) {
		auto result = RESOURCES::FileSystem::normalizePath(path);
		if (!result.ends_with(".json") || result.ends_with(".particle.json")) {
			throw std::invalid_argument("Choose a pipeline .json path");
		}
		return result;
	}
	RENDER::GameRendererInterface* activeRenderer() {
		if (!RESOURCES::ServiceManager::Check<RENDER::GameRendererInterface>()) {
			return nullptr;
		}
		return &RESOURCES::ServiceManager::Get<RENDER::GameRendererInterface>();
	}
	RENDER::RenderGraphPipeline::Descriptor parsePipeline(const nlohmann::json& data, const std::string& path) {
		auto parsed = UTILS::FromJsonStr<RENDER::RenderGraphPipeline::Descriptor>(data.dump(), path);
		if (parsed.isErr()) {
			throw std::runtime_error(parsed.unwrapErr().text);
		}
		return parsed.unwrap();
	}
	bool isActive(const std::string& path) {
		const auto* renderer = activeRenderer();
		if (!renderer || path.empty()) {
			return false;
		}
		try {
			return RESOURCES::FileSystem::normalizePath(renderer->getCurrentPipeline().mPipelineAsset) == path;
		} catch (const std::runtime_error&) {
			return false;
		}
	}
}
std::shared_ptr<RenderPipelineEditor> RenderPipelineEditor::registerView(UI::ViewHost& host) {
	auto pipelineController = std::make_shared<RenderPipelineEditor>();
	host.store.factories["render_pipeline_editor"] = [pipelineController] { return pipelineController; };
	host.registerWidget(
		"pipeline.sections", [](const UI::Node&, UI::Controller& binding) { static_cast<RenderPipelineEditor&>(binding).drawSections(); },
		"render_pipeline_editor");
	host.registerWidget(
		"pipeline.details", [](const UI::Node&, UI::Controller& binding) { static_cast<RenderPipelineEditor&>(binding).drawDetails(); },
		"render_pipeline_editor");
	host.registerWidget(
		"pipeline.schedule", [](const UI::Node&, UI::Controller& binding) { static_cast<RenderPipelineEditor&>(binding).drawSchedule(); },
		"render_pipeline_editor");
	host.registerWidget(
		"pipeline.canvas", [](const UI::Node&, UI::Controller& binding) { static_cast<RenderPipelineEditor&>(binding).drawCanvas(); },
		"render_pipeline_editor");
	host.manageWindow(viewPath);
	return pipelineController;
}
RenderPipelineEditor::RenderPipelineEditor() {
	mStatus = "Open a pipeline or create a new graph";
	properties.emplace("pipeline.path",
		Property { UI::ValueType::String, [this] { return Json(mPathInput); }, [this](const Json& v) { mPathInput = v.get<std::string>(); }, {} });
	properties.emplace("pipeline.status",
		Property { UI::ValueType::String,
		[this] {
			return Json((mDocument.empty() ? std::string {}
										   : ((mDocument.dirty() || mJsonChanged) ? "* " : "")
									+ (mDocument.path().empty() ? std::string("Untitled") : mDocument.path()) + "  |  ")
				+ (mDocument.saving() ? "Saving..." : mStatus));
		},
		{}, {} });
	const auto enabled = [this](const char* key, auto getter) {
		properties.emplace(key, Property { UI::ValueType::Boolean, [this, getter] { return Json(!busy() && getter()); }, {}, {} });
	};
	enabled("pipeline.available", [] { return true; });
	enabled("pipeline.editable", [this] { return !mDocument.empty(); });
	enabled("pipeline.reloadable", [this] { return !mDocument.path().empty(); });
	enabled("pipeline.canUndo", [this] { return mDocument.canUndo() || mJsonChanged; });
	enabled("pipeline.canRedo", [this] { return mDocument.canRedo() && !mJsonChanged; });
	enabled("pipeline.canApply", [this] {
		return !mDocument.empty() && !mDocument.dirty() && !mJsonChanged && mError.empty() && target(mBackend) == target(0) && mApplyPath.empty()
			&& isActive(mDocument.path());
	});
	const auto command = [this](std::string key, auto fn) {
		commands.emplace("pipeline." + key, Command { {}, [this, fn](const Json&) {
														 if (!busy()) {
															 run(fn);
														 }
													 } });
	};
	command("open", [this] { openResource(mPathInput); });
	command("new", [this] { newGraph(); });
	command("reload", [this] { reload(); });
	command("active", [this] {
		auto* renderer = activeRenderer();
		if (!renderer || renderer->getCurrentPipeline().mPipelineAsset.empty()) {
			throw std::runtime_error("No active pipeline asset");
		}
		openResource(renderer->getCurrentPipeline().mPipelineAsset);
	});
	command("save", [this] { handle(ResourceAction::Save); });
	command("saveAs", [this] { handle(ResourceAction::SaveAs); });
	command("undo", [this] { handle(ResourceAction::Undo); });
	command("redo", [this] { handle(ResourceAction::Redo); });
	command("validate", [this] {
		if (finishEdits()) {
			validate();
		}
	});
	command("apply", [this] { requestApply(ApplyMode::Settings); });
	command("applyGraph", [this] { requestApply(ApplyMode::Graph); });
	command("fit", [this] { mFit = true; });
	command("layout", [this] { mLayout = true; });
}
const RenderPipelineEditor::Json& RenderPipelineEditor::source() const {
	return mDocument.current();
}
const RenderPipelineEditor::Json& RenderPipelineEditor::entries(const Json& data, const std::string& section) {
	static const Json empty = Json::array();
	auto it = data.find(section);
	return it != data.end() && it->is_array() ? *it : empty;
}
RenderPipelineEditor::Json& RenderPipelineEditor::array(Json& data, const std::string& section) {
	if (!data.contains(section)) {
		data[section] = Json::array();
	}
	auto& result = data.at(section);
	if (!result.is_array()) {
		throw std::runtime_error("Expected an array in " + section);
	}
	return result;
}
std::string RenderPipelineEditor::field(const Json& data, const char* key, std::string fallback) {
	auto it = data.find(key);
	return it != data.end() && it->is_string() ? it->get<std::string>() : fallback;
}
bool RenderPipelineEditor::flag(const Json& data, const char* key, bool fallback) {
	auto it = data.find(key);
	return it != data.end() && it->is_boolean() ? it->get<bool>() : fallback;
}
bool RenderPipelineEditor::explicitGraph(const Json& data) {
	return data.contains("Graph") && flag(data.at("Graph"), "Enabled");
}
std::string RenderPipelineEditor::name(const Json& item, size_t index) {
	return field(item, "Name", "[" + std::to_string(index) + "]");
}
std::string RenderPipelineEditor::uniqueName(const Json& data, const std::string& section, std::string base) {
	auto taken
		= [&](const std::string& n) { return std::ranges::any_of(entries(data, section), [&](const auto& e) { return field(e, "Name") == n; }); };
	std::string result = base;
	for (size_t i = 2; taken(result); ++i) {
		result = base + std::to_string(i);
	}
	return result;
}
void RenderPipelineEditor::newGraph(std::string suggested) {
	if (!finishEdits()) {
		return;
	}
	requestReplace([this, suggested] {
		mSuggestion = suggested.empty() ? "/renderPipeline/new.json" : suggested;
		mPathInput = mSuggestion;
		// A real, portable off-screen target and a pass presenting its contents.
		auto initial = Json::parse(R"({
          "Name":"NewPipeline",
          "Textures":[{"Name":"Color","Resource":{"Width":0,"Height":0,"TexType":"TEXTURE_2D","PixelType":"RGBA_INT","Channels":4,"UseMipmap":false}},
                      {"Name":"Depth","Resource":{"TexType":"DEPTH","PixelType":"DEPTH32_FLOAT","Channels":1,"UseMipmap":false}}],
          "FrameBuffers":[{"Name":"Target","Textures":["Color"],"Depth":"Depth"}],
          "Stages":[{"Name":"Scene","Draw":"FORWARD","FrameBuffer":"Target"},
                    {"Name":"Present","Draw":"QUAD","Material":"/materials/render/portable/copy.mat","Uniforms":{"Scene":"Color"},"ClearDepth":false}]
        })");
		if (target(mBackend) == Backend::VULKAN || target(mBackend) == Backend::DIRECTX12) {
			initial["Graph"] = { { "Enabled", true } };
			auto& stages = initial["Stages"];
			stages[0]["ResourceUses"].push_back({ { "Resource", "Color" }, { "Version", 1 }, { "Access", "ATTACHMENT_WRITE" } });
			stages[0]["ResourceUses"].push_back({ { "Resource", "Depth" }, { "Version", 1 }, { "Access", "ATTACHMENT_WRITE" } });
			stages[1]["ResourceUses"].push_back({ { "Resource", "Color" }, { "Version", 1 }, { "Access", "SAMPLED" } });
		}
		mDocument.reset({}, std::move(initial), std::nullopt);
		mApplyPath.clear();
		resetCanvas();
		select("Pipeline");
		validate();
	});
}
void RenderPipelineEditor::load(const std::string& input) {
	const auto path = normalize(input);
	auto bytes = ResourceDocument::read(path);
	auto data = Json::parse(bytes);
	if (!data.is_object() || !data.contains("Stages")) {
		throw std::runtime_error("Expected a render pipeline with Stages");
	}
	mDocument.reset(path, std::move(data), std::move(bytes));
	mApplyPath.clear();
	mPathInput = path;
	mSuggestion.clear();
	resetCanvas();
	select("Pipeline");
	validate();
}
bool RenderPipelineEditor::openResource(const std::string& input) {
	if (busy() || !finishEdits()) {
		return false;
	}
	if (mDocument.dirty()) {
		requestReplace([this, path = input] { load(path); });
		return false;
	}
	bool opened = false;
	run([&] {
		load(input);
		opened = true;
	});
	return opened;
}
void RenderPipelineEditor::reload() {
	if (!mDocument.path().empty()) {
		openResource(mDocument.path());
	}
}
void RenderPipelineEditor::handle(ResourceAction action) {
	if (busy()) {
		return;
	}
	if (action == ResourceAction::Undo && mJsonChanged) {
		syncSelection();
		validate();
		return;
	}
	if (finishEdits()) {
		dispatch(action);
	}
}
std::string RenderPipelineEditor::suggestedPath() const {
	if (mDocument.path().empty()) {
		return mSuggestion;
	}
	auto path = std::filesystem::path(mDocument.path());
	return (path.parent_path() / (path.stem().string() + "-copy.json")).generic_string();
}
void RenderPipelineEditor::save(const std::string& path, SaveMode) {
	auto output = normalize(path);
	inspect(source());
	mDocument.write(output, source().dump(2), source());
}
void RenderPipelineEditor::saved() {
	mPathInput = mDocument.path();
	mStatus = "Saved. Use Apply graph to rebuild the active pipeline.";
}
void RenderPipelineEditor::requestApply(ApplyMode mode) {
	if (mDocument.empty() || mDocument.dirty() || mJsonChanged || target(mBackend) != target(0) || !isActive(mDocument.path())) {
		throw std::runtime_error("Apply requires the saved active pipeline on the current backend");
	}
	mDocument.verifySource();
	inspect(source());
	mApplyPath = mDocument.path();
	mApplyMode = mode;
	mStatus = mode == ApplyMode::Graph ? "Graph rebuild queued" : "Settings reload queued";
}
void RenderPipelineEditor::beginFrame() {
	poll();
	if (mApplyPath.empty()) {
		return;
	}
	auto path = std::exchange(mApplyPath, {});
	run([&] {
		auto* renderer = dynamic_cast<RENDER::GameRenderer*>(activeRenderer());
		if (!renderer || mDocument.path() != path || mDocument.dirty() || mJsonChanged || busy() || target(mBackend) != target(0)
			|| !isActive(path)) {
			throw std::runtime_error("Apply requires the saved active pipeline on the current backend");
		}
		mDocument.verifySource();
		if (mApplyMode == ApplyMode::Graph) {
			renderer->applyPipelineGraph(parsePipeline(source(), path));
			mStatus = "Active render graph rebuilt";
		}
		else {
			renderer->reloadPipelineSettings();
			mStatus = "Active pipeline settings reloaded";
		}
	});
}
void RenderPipelineEditor::record(Json next, unsigned gesture) {
	if (!next.is_object()) {
		throw std::runtime_error("Pipeline root must be an object");
	}
	mDocument.record(std::move(next), gesture);
	restored();
}
void RenderPipelineEditor::restored() {
	syncSelection();
	validate();
}
void RenderPipelineEditor::select(const std::string& section, std::optional<size_t> index, bool focus) {
	if (!finishEdits()) {
		return;
	}
	mSection = section;
	mIndex = index;
	mFocusNode = focus && index.has_value();
	syncSelection();
}
const RenderPipelineEditor::Json* RenderPipelineEditor::selectedValue(const Json& data) const {
	if (mSection == "Pipeline") {
		return &data;
	}
	auto it = data.find(mSection);
	if (it == data.end()) {
		return nullptr;
	}
	if (!mIndex) {
		return &*it;
	}
	return it->is_array() && *mIndex < it->size() ? &it->at(*mIndex) : nullptr;
}
RenderPipelineEditor::Json* RenderPipelineEditor::selectedValue(Json& data) const {
	return const_cast<Json*>(selectedValue(std::as_const(data)));
}
void RenderPipelineEditor::syncSelection() {
	mJsonChanged = false;
	auto* value = selectedValue(source());
	if (!value && mIndex) {
		mIndex.reset();
		value = selectedValue(source());
	}
	mEditText = value ? value->dump(2) : "{}";
}
bool RenderPipelineEditor::finishEdits() {
	if (!mJsonChanged) {
		return true;
	}
	try {
		auto next = source();
		auto* selected = selectedValue(next);
		if (!selected) {
			selected = &next[mSection];
		}
		*selected = Json::parse(mEditText);
		record(std::move(next));
		return true;
	} catch (const std::exception& error) {
		mStatus = std::string("Fix JSON or use Revert text: ") + error.what();
		return false;
	}
}
void RenderPipelineEditor::drawWindow(UI::ViewHost& host) {
	auto it = host.store.windows.find(viewPath);
	if (it != host.store.windows.end() && it->second.instance) {
		auto& visible = it->second.instance->open;
		if (visible) {
			mVisible = true;
			host.drawWindow(viewPath);
		}
		if (mVisible && !visible) {
			if (finishEdits()) {
				requestReplace([this, &host] {
					resetCanvas();
					mDocument = {};
					mApplyPath.clear();
					mVisible = false;
					mPathInput.clear();
					mError.clear();
					mStatus = "Open a pipeline or create a new graph";
					auto entry = host.store.windows.find(viewPath);
					if (entry != host.store.windows.end() && entry->second.instance) {
						entry->second.instance->open = false;
					}
				});
			}
			visible = mVisible;
		}
	}
	drawDialogs();
}
void RenderPipelineEditor::inspect(const Json& data) {
	const auto desc = parsePipeline(data, mDocument.path());
	auto checkNames = [](const auto& items, const char* title) {
		std::set<std::string> seen;
		for (const auto& item : items) {
			if (item.Name.empty() || !seen.insert(item.Name).second) {
				throw std::runtime_error(std::string("Empty or duplicate ") + title + " name: " + item.Name);
			}
		}
		return seen;
	};
	checkNames(desc.Stages, "pass");
	checkNames(desc.StartStages, "startup pass");
	checkNames(desc.LightPasses, "light pass");
	checkNames(desc.Textures, "texture");
	checkNames(desc.Buffers, "buffer");
	if (!data.contains("Stages") || !data.at("Stages").is_array() || desc.Stages.empty()) {
		throw std::runtime_error("Add at least one frame pass");
	}
	for (const auto& stage : entries(data, "Stages")) {
		for (const auto& use : entries(stage, "ResourceUses")) {
			if (!use.contains("Version") || !use.at("Version").is_number_integer() || use.at("Version") < 0 || use.at("Version") > UINT32_MAX) {
				throw std::runtime_error("Invalid resource version in " + field(stage, "Name"));
			}
		}
	}
	auto ready = RENDER::PreparePipeline(desc, target(mBackend));
	const auto& resolved = ready.descriptor;
	const auto textures = checkNames(resolved.Textures, "resolved texture");
	const auto frames = checkNames(resolved.FrameBuffers, "framebuffer");
	for (const auto& frame : resolved.FrameBuffers) {
		for (const auto& attachment : frame.Textures) {
			if (!textures.contains(attachment)) {
				throw std::runtime_error("Unknown texture " + attachment + " in framebuffer " + frame.Name);
			}
		}
		if (!frame.Depth.empty() && !textures.contains(frame.Depth)) {
			throw std::runtime_error("Unknown depth texture " + frame.Depth + " in framebuffer " + frame.Name);
		}
	}
	auto checkStages = [&](const auto& stages) {
		for (const auto& stage : stages) {
			if (!stage.FrameBuffer.empty() && !frames.contains(stage.FrameBuffer)) {
				throw std::runtime_error("Unknown framebuffer " + stage.FrameBuffer + " in " + stage.Name);
			}
		}
	};
	checkStages(resolved.StartStages);
	checkStages(resolved.Stages);
	for (const auto& pass : resolved.LightPasses) {
		checkStages(pass.InitStages);
		checkStages(pass.CaptureStages);
		checkStages(pass.PrepareStages);
		checkStages(pass.ResolveStages);
	}
	mPassNames.clear();
	for (const auto& stage : resolved.Stages) {
		mPassNames.push_back(stage.Name);
	}
	mPlan = std::move(ready.plan);
	mError.clear();
}
void RenderPipelineEditor::validate() {
	if (mDocument.empty()) {
		return;
	}
	try {
		inspect(source());
		mStatus = explicitGraph(source()) ? "Explicit graph validated" : "Ordered pipeline validated";
	} catch (const std::exception& ex) {
		mPlan = {};
		mPassNames.clear();
		mError = ex.what();
		mStatus = "Validation failed. See Diagnostics.";
	}
}
void RenderPipelineEditor::locateError() {
	size_t best = 0;
	std::string section;
	size_t index = 0;
	for (auto key : { "Stages", "StartStages", "FrameBuffers", "Textures", "Buffers", "LightPasses" }) {
		const auto& items = entries(source(), key);
		for (size_t i = 0; i < items.size(); ++i) {
			const auto n = field(items[i], "Name");
			if (n.size() > best && mError.find(n) != std::string::npos) {
				best = n.size();
				section = key;
				index = i;
			}
		}
	}
	if (best) {
		select(section, index);
	}
	else {
		select("Graph");
	}
}
void RenderPipelineEditor::drawPlan() {
	auto focus = [&](const std::string& section, const std::string& label) {
		const auto& items = entries(source(), section);
		for (size_t i = 0; i < items.size(); ++i) {
			if (field(items[i], "Name") == label) {
				select(section, i);
				return;
			}
		}
	};
	auto link = [&](const std::string& section, const std::string& label) {
		if (ImGui::SmallButton(label.c_str())) {
			focus(section, label);
		}
	};
	for (size_t i = 0; i < mPlan.Schedule.size(); ++i) {
		const auto& pass = mPlan.Schedule[i];
		ImGui::PushID(static_cast<int>(i));
		ImGui::TextDisabled("%02zu", i);
		ImGui::SameLine();
		link("Stages", mPassNames.at(pass.Id));
		ImGui::SameLine();
		ImGui::Text("%s%s", pass.ExecutionQueue == RENDER::GRAPH::Queue::ASYNC_COMPUTE ? "Async compute" : "Graphics",
			pass.WaitForCompute ? "   Wait for compute" : "");
		if (!pass.Barriers.empty()) {
			ImGui::SameLine();
			if (ImGui::TreeNode("##barriers", "%zu barriers", pass.Barriers.size())) {
				for (const auto& b : pass.Barriers) {
					const auto* before = b.Before ? magic_enum::enum_name(b.Before->Mode).data() : "initial";
					const auto* producer = b.Before ? mPassNames.at(b.Before->Pass).c_str() : "external";
					ImGui::Text("%s   %s / %s -> %s%s", mPlan.ResourceNames.at(b.Resource).c_str(), producer, before,
						magic_enum::enum_name(b.After).data(), b.Uav ? "   UAV" : "");
				}
				ImGui::TreePop();
			}
		}
		ImGui::PopID();
	}
	if (!mPlan.Culled.empty()) {
		ImGui::SeparatorText("Culled passes");
		for (auto id : mPlan.Culled) {
			link("Stages", mPassNames.at(id));
		}
	}
	if (!mPlan.TransientLifetimes.empty()) {
		ImGui::SeparatorText("Transient resources   /   first to last pass");
		for (const auto& life : mPlan.TransientLifetimes) {
			link("Textures", life.Name);
			ImGui::SameLine();
			ImGui::Text("%zu - %zu", life.First, life.Last);
			ImGui::SameLine();
			const auto p = ImGui::GetCursorScreenPos();
			const float width = std::max(1.f, ImGui::GetContentRegionAvail().x);
			const float unit = width / static_cast<float>(mPlan.Schedule.size());
			auto* draw = ImGui::GetWindowDrawList();
			draw->AddRectFilled(p, { p.x + width, p.y + 14 }, ImGui::GetColorU32(ImGuiCol_FrameBg), ImGui::GetStyle().GrabRounding);
			draw->AddRectFilled({ p.x + unit * life.First, p.y }, { p.x + unit * (life.Last + 1), p.y + 14 }, IM_COL32(68, 177, 157, 255),
				ImGui::GetStyle().GrabRounding);
			ImGui::Dummy({ width, 14 });
		}
	}
}
void RenderPipelineEditor::drawProfiler() {
	auto* game = dynamic_cast<RENDER::GameRenderer*>(activeRenderer());
	if (!game || !isActive(mDocument.path())) {
		ImGui::TextDisabled("Open the active pipeline for live GPU statistics.");
		return;
	}
	auto stats = game->gpuProfile();
	bool enabled = stats.Enabled;
	if (ImGui::Checkbox("Profile active GPU passes", &enabled)) {
		game->enableGpuProfiling(enabled);
	}
	ImGui::SameLine();
	if (ImGui::Button("Reset samples")) {
		game->resetGpuProfile();
	}
	if (!stats.Supported) {
		ImGui::TextDisabled("Timestamp queries unavailable.");
	}
	ImGui::TextDisabled("Live pipeline only. Pending %zu, dropped %llu", stats.PendingSamples, static_cast<unsigned long long>(stats.DroppedSamples));
	for (const auto& t : stats.Stages) {
		ImGui::Text("%-28s  %.3f ms mean    %.3f ms p95    %llu samples", t.Name.c_str(), t.MeanMilliseconds, t.Percentile95Milliseconds,
			static_cast<unsigned long long>(t.Samples));
	}
}
void RenderPipelineEditor::drawSchedule() {
	if (mDocument.empty()) {
		return;
	}
	if (mJsonChanged) {
		ImGui::TextDisabled("Apply or revert the JSON draft to refresh the schedule.");
	}
	ImGui::BeginDisabled(mJsonChanged);
	if (!mError.empty()) {
		ImGui::TextColored({ 1, .55f, .35f, 1 }, "Diagnostics");
		ImGui::SameLine();
		if (ImGui::SmallButton("Locate")) {
			locateError();
		}
		ImGui::TextWrapped("%s", mError.c_str());
	}
	if (ImGui::BeginTabBar("##pipeline_tabs")) {
		if (ImGui::BeginTabItem("Execution plan")) {
			if (mError.empty()) {
				drawPlan();
			}
			ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("GPU timings")) {
			run([&] { drawProfiler(); });
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
	}
	ImGui::EndDisabled();
}
void RenderPipelineEditor::drawPreview() {
	if (mSection != "Textures" || !mIndex) {
		return;
	}
	auto* game = activeRenderer();
	if (!game || !isActive(mDocument.path())) {
		ImGui::TextDisabled("Preview available for active pipeline only.");
		return;
	}
	const auto& pipeline = game->getCurrentPipeline();
	const auto* item = selectedValue(source());
	if (!item) {
		return;
	}
	auto key = field(*item, "Name");
	auto it = pipeline.mTextures.find(key);
	if (pipeline.mAliasedTextures.contains(key) || it == pipeline.mTextures.end() || !it->second) {
		ImGui::TextDisabled("Pass-local or unavailable texture");
		return;
	}
	const auto& texture = it->second;
	if (texture->getType() != RENDER::TextureType::TEXTURE_2D && texture->getType() != RENDER::TextureType::DEPTH) {
		ImGui::TextDisabled("Preview supports 2D and depth textures");
		return;
	}
	float width = std::min(350.f, ImGui::GetContentRegionAvail().x);
	if (width <= 0 || !texture->getWidth()) {
		return;
	}
	ImGui::Text("Live target  %zu x %zu", texture->getWidth(), texture->getHeight());
	if (auto id = texture->getImguiId()) {
		const bool flip = target(0) == Backend::OPENGL;
		ImGui::Image(reinterpret_cast<ImTextureID>(id), { width, width * texture->getHeight() / texture->getWidth() },
			flip ? ImVec2 { 0, 1 } : ImVec2 { 0, 0 }, flip ? ImVec2 { 1, 0 } : ImVec2 { 1, 1 });
	}
}
}
#endif
