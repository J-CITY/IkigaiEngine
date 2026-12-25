#include "shaderGraphEditor.h"
#ifdef USE_EDITOR
#include "editorRender.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "shaderGraph.h"
#include "shaderGraphCanvas.h"
#include "shaderGraphExport.h"
#include "shaderGraphPreview.h"
#include "utilsModule/stringUtils.h"
#if USE_JSON_VIEWS && !defined(OCULUS)
#include "imguiViewsModule/viewHost.h"
#endif
#include <stdexcept>
#include <string_view>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	using Json = ResourceDocument::Json;
	constexpr auto viewPath = "/ui/windows/shader-graph-editor.json";
	constexpr auto windowTitle = "Shader Graph Editor###json-view/shader_graph_editor";
	constexpr auto defaultPath = "/shaderGraphs/new.shadergraph";
	constexpr auto extension = std::string_view(".shadergraph");

	std::string graphPath(const std::string& path) {
		auto result = RESOURCES::FileSystem::normalizePath(path);
		if (!UTILS::ToLower(result).ends_with(extension)) {
			throw std::invalid_argument("Expected a .shadergraph asset path");
		}
		return result;
	}

	std::string materialPath(const std::string& graph) {
		const auto start = graph.find_last_of('/') + 1;
		const auto name = graph.substr(start, graph.size() - start - extension.size());
		return "/materials/" + name + ".mat";
	}
}

struct ShaderGraphEditor::State {
	SHADER_GRAPH::Graph graph {};
	SHADER_GRAPH::CompileResult compiled {};
	ShaderGraphCanvas canvas {};
	ShaderGraphPreview preview {};
	std::string path = defaultPath;
	std::string newPath = defaultPath;
	std::string exportPath = "/materials/new.mat";
	bool visible = false;
#if USE_JSON_VIEWS && !defined(OCULUS)
	UI::ViewHost* host = nullptr;
#endif
};

ShaderGraphEditor::ShaderGraphEditor()
	: mState(std::make_unique<State>()) { }
ShaderGraphEditor::~ShaderGraphEditor() = default;

std::string ShaderGraphEditor::title() const {
	if (mDocument.empty()) {
		return "Open a .shadergraph or create a graph";
	}
	return (mDocument.path().empty() ? std::string("Untitled shader graph") : mDocument.path()) + (mDocument.dirty() ? " *" : "");
}
bool ShaderGraphEditor::focused() const {
	return resourceWindowFocused(windowTitle);
}
const SHADER_GRAPH::Graph& ShaderGraphEditor::graph() const {
	return mState->graph;
}
const SHADER_GRAPH::CompileResult& ShaderGraphEditor::compileResult() const {
	return mState->compiled;
}
void ShaderGraphEditor::show() {
	if (mState->visible) {
		return;
	}
	mState->visible = true;
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (mState->host) {
		mState->host->open(viewPath);
	}
#endif
}
void ShaderGraphEditor::load(const std::string& path) {
	auto bytes = ResourceDocument::read(path);
	auto graph = SHADER_GRAPH::deserialize(bytes);
	auto snapshot = Json::parse(SHADER_GRAPH::serialize(graph));
	mDocument.reset(path, std::move(snapshot), std::move(bytes));
	mState->graph = std::move(graph);
	mState->path = path;
	mState->exportPath = materialPath(path);
	mState->canvas.reset();
	mState->preview.reset();
	compile();
}
void ShaderGraphEditor::open(std::string path) {
	show();
	run([&] {
		const auto target = graphPath(path);
		if (target == mDocument.path()) {
			return;
		}
		requestReplace([this, target] {
			load(target);
			mStatus = "Opened " + target;
		});
	});
}
void ShaderGraphEditor::newGraph(std::string initialPath) {
	show();
	run([&] {
		const auto target = initialPath.empty() ? std::string(defaultPath) : graphPath(initialPath);
		requestReplace([this, target] {
			auto graph = SHADER_GRAPH::makeExampleGraph();
			mDocument.reset({}, Json::parse(SHADER_GRAPH::serialize(graph)), std::nullopt);
			mState->graph = std::move(graph);
			mState->newPath = target;
			mState->path = target;
			mState->exportPath = materialPath(target);
			mState->canvas.reset();
			mState->preview.reset();
			compile();
			mStatus.clear();
		});
	});
}
void ShaderGraphEditor::reload() {
	if (mDocument.path().empty()) {
		mStatus = "Save or open a shader graph before reloading.";
		return;
	}
	requestReplace([this] {
		const auto target = mDocument.path();
		load(target);
		mStatus = "Reloaded " + target;
	});
}
void ShaderGraphEditor::close() {
	requestReplace([this] {
		mState->visible = false;
		mState->canvas.reset();
		mState->preview.reset();
		mState->graph = {};
		mState->compiled = {};
		mDocument = {};
		mStatus.clear();
#if USE_JSON_VIEWS && !defined(OCULUS)
		if (mState->host) {
			auto it = mState->host->store.windows.find(viewPath);
			if (it != mState->host->store.windows.end() && it->second.instance) {
				it->second.instance->open = false;
			}
		}
#endif
	});
}
void ShaderGraphEditor::compile() {
	mState->preview.invalidate();
	try {
		mState->compiled = SHADER_GRAPH::compile(mState->graph);
	} catch (const std::exception& error) {
		mState->compiled = {};
		mState->compiled.diagnostics.push_back({ 0, error.what() });
	}
}
void ShaderGraphEditor::record() {
	if (busy() || mDocument.empty()) {
		return;
	}
	auto snapshot = Json::parse(SHADER_GRAPH::serialize(mState->graph));
	if (snapshot == mDocument.current()) {
		return;
	}
	mDocument.record(std::move(snapshot));
	compile();
	mStatus.clear();
}
void ShaderGraphEditor::finishEdits() {
	if (!busy() && !mDocument.empty()) {
		mState->canvas.finishEdits(mState->graph, [this](const char*) { record(); });
	}
}
void ShaderGraphEditor::requestReplace(std::function<void()> action) {
	finishEdits();
	ResourceEditor::requestReplace(std::move(action));
}
void ShaderGraphEditor::dispatch(ResourceAction action) {
	finishEdits();
	ResourceEditor::dispatch(action);
}
void ShaderGraphEditor::editGraph(SHADER_GRAPH::Graph graph) {
	if (busy() || mDocument.empty()) {
		return;
	}
	run([&] {
		mState->graph = SHADER_GRAPH::deserialize(SHADER_GRAPH::serialize(graph));
		mState->canvas.reset();
		record();
	});
}
void ShaderGraphEditor::save(const std::string& path, SaveMode mode) {
	const auto target = graphPath(path);
	if (mode == SaveMode::Copy && target == mDocument.path()) {
		throw std::invalid_argument("Choose a new path for Save As.");
	}
	const auto bytes = SHADER_GRAPH::serialize(mState->graph);
	// The editable graph can contain disconnected ports or other compiler diagnostics.
	SHADER_GRAPH::deserialize(bytes);
	mDocument.write(target, bytes, Json::parse(bytes));
	mStatus = "Saving...";
}
void ShaderGraphEditor::restored() {
	mState->graph = SHADER_GRAPH::deserialize(mDocument.current().dump());
	mState->canvas.reset();
	compile();
	mStatus.clear();
}
void ShaderGraphEditor::saved() {
	mState->path = mDocument.path();
}
std::string ShaderGraphEditor::suggestedPath() const {
	if (mDocument.path().empty()) {
		return mState->newPath;
	}
	return mDocument.path().substr(0, mDocument.path().size() - extension.size()) + "-copy.shadergraph";
}
void ShaderGraphEditor::exportMaterial() {
	if (busy() || mDocument.empty()) {
		return;
	}
	finishEdits();
	run([&] {
		if (!mState->compiled.succeeded() || !mState->preview.currentReady()) {
			throw std::runtime_error("Fix the graph or wait for the current GPU preview before exporting.");
		}
		const auto path = ExportShaderGraph(mState->compiled, mState->exportPath);
		EditorRender::GlobalState.mResPath = path;
		EditorRender::GlobalState.mResType = File::FileType::MATERIAL;
		mStatus = "Exported " + path;
	});
}
void ShaderGraphEditor::beginFrame() {
	mState->preview.beginFrame(mState->visible && !mDocument.empty());
}
void ShaderGraphEditor::renderPreview(RENDER::Renderer& renderer) {
	if (mState->visible && !mDocument.empty()) {
		mState->preview.render(renderer, mState->compiled);
	}
}
void ShaderGraphEditor::drawCanvas() {
	if (!mDocument.empty()) {
		mState->canvas.drawCanvas(mState->graph, [this](const char*) { record(); }, !busy());
	}
}
void ShaderGraphEditor::drawProperties() {
	if (!mDocument.empty()) {
		mState->canvas.drawProperties(mState->graph, [this](const char*) { record(); }, !busy());
	}
}
void ShaderGraphEditor::drawDiagnostics() {
	if (mDocument.empty()) {
		return;
	}
	ImGui::TextUnformatted("Diagnostics");
	if (mState->compiled.succeeded()) {
		ImGui::TextUnformatted(mState->compiled.material.IsDeferred ? "PBR: Deferred (four G-buffer outputs)" : "Unlit: Forward (one color output)");
	}
	for (size_t i = 0; i < mState->compiled.diagnostics.size(); ++i) {
		const auto& diagnostic = mState->compiled.diagnostics[i];
		ImGui::PushID(static_cast<int>(i));
		if (diagnostic.nodeId != 0) {
			const auto label = "Node " + std::to_string(diagnostic.nodeId);
			if (ImGui::Selectable(label.c_str())) {
				mState->canvas.selectNode(diagnostic.nodeId);
			}
		}
		ImGui::TextWrapped("%s", diagnostic.message.c_str());
		ImGui::PopID();
	}
	const auto& error = mState->preview.error();
	if (!error.empty()) {
		ImGui::TextWrapped("GPU: %s", error.c_str());
	}
}
void ShaderGraphEditor::drawPreview() {
	if (!mDocument.empty()) {
		if (mState->compiled.succeeded()) {
			ImGui::TextUnformatted(mState->compiled.material.IsDeferred ? "Deferred material preview" : "Forward material preview");
		}
		mState->preview.draw();
	}
}

void ShaderGraphEditor::registerView([[maybe_unused]] UI::ViewHost& host) {
#if USE_JSON_VIEWS && !defined(OCULUS)
	mState->host = &host;
	host.manageWindow(viewPath);
	auto controller = std::make_shared<UI::Controller>();
	host.store.factories["shader_graph_editor"] = [controller] { return controller; };
	controller->properties["shaderGraph.path"]
		= { UI::ValueType::String, [this] { return mState->path; }, [this](const Json& value) { mState->path = value.get<std::string>(); }, {} };
	controller->properties["shaderGraph.exportPath"] = { UI::ValueType::String, [this] { return mState->exportPath; },
		[this](const Json& value) { mState->exportPath = value.get<std::string>(); }, {} };
	controller->properties["shaderGraph.title"] = { UI::ValueType::String, [this] { return title(); }, {}, {} };
	controller->properties["shaderGraph.status"] = { UI::ValueType::String, [this] { return mStatus; }, {}, {} };
	controller->properties["shaderGraph.available"] = { UI::ValueType::Boolean, [this] { return !busy(); }, {}, {} };
	controller->properties["shaderGraph.hasDocument"] = { UI::ValueType::Boolean, [this] { return !busy() && !mDocument.empty(); }, {}, {} };
	controller->properties["shaderGraph.canReload"] = { UI::ValueType::Boolean, [this] { return !busy() && !mDocument.path().empty(); }, {}, {} };
	controller->properties["shaderGraph.canUndo"] = { UI::ValueType::Boolean, [this] { return !busy() && mDocument.canUndo(); }, {}, {} };
	controller->properties["shaderGraph.canRedo"] = { UI::ValueType::Boolean, [this] { return !busy() && mDocument.canRedo(); }, {}, {} };
	controller->properties["shaderGraph.canExport"] = { UI::ValueType::Boolean,
		[this] { return !busy() && !mDocument.empty() && mState->compiled.succeeded() && mState->preview.currentReady(); }, {}, {} };
	controller->commands["shaderGraph.open"] = { {}, [this](const Json&) { open(mState->path); } };
	controller->commands["shaderGraph.new"] = { {}, [this](const Json&) { newGraph(); } };
	controller->commands["shaderGraph.reload"] = { {}, [this](const Json&) { reload(); } };
	controller->commands["shaderGraph.save"] = { {}, [this](const Json&) { dispatch(ResourceAction::Save); } };
	controller->commands["shaderGraph.saveAs"] = { {}, [this](const Json&) { dispatch(ResourceAction::SaveAs); } };
	controller->commands["shaderGraph.undo"] = { {}, [this](const Json&) { dispatch(ResourceAction::Undo); } };
	controller->commands["shaderGraph.redo"] = { {}, [this](const Json&) { dispatch(ResourceAction::Redo); } };
	controller->commands["shaderGraph.export"] = { {}, [this](const Json&) { exportMaterial(); } };
	host.registerWidget("shaderGraph.canvas", [this](const UI::Node&, UI::Controller&) { drawCanvas(); });
	host.registerWidget("shaderGraph.properties", [this](const UI::Node&, UI::Controller&) { drawProperties(); });
	host.registerWidget("shaderGraph.diagnostics", [this](const UI::Node&, UI::Controller&) { drawDiagnostics(); });
	host.registerWidget("shaderGraph.preview", [this](const UI::Node&, UI::Controller&) { drawPreview(); });
#endif
}
void ShaderGraphEditor::drawToolbar() {
	ImGui::TextUnformatted(title().c_str());
	ImGui::BeginDisabled(busy());
	ImGui::InputText("Asset", &mState->path);
	ImGui::SameLine();
	if (ImGui::Button("Open")) {
		open(mState->path);
	}
	ImGui::SameLine();
	if (ImGui::Button("New")) {
		newGraph();
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(mDocument.path().empty());
	if (ImGui::Button("Reload")) {
		reload();
	}
	ImGui::EndDisabled();
	ImGui::BeginDisabled(mDocument.empty());
	if (ImGui::Button("Save")) {
		dispatch(ResourceAction::Save);
	}
	ImGui::SameLine();
	if (ImGui::Button("Save As")) {
		dispatch(ResourceAction::SaveAs);
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(!mDocument.canUndo());
	if (ImGui::Button("Undo")) {
		dispatch(ResourceAction::Undo);
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!mDocument.canRedo());
	if (ImGui::Button("Redo")) {
		dispatch(ResourceAction::Redo);
	}
	ImGui::EndDisabled();
	ImGui::InputText("New material path", &mState->exportPath);
	ImGui::SameLine();
	ImGui::BeginDisabled(!mState->compiled.succeeded() || !mState->preview.currentReady());
	if (ImGui::Button("Export material")) {
		exportMaterial();
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Export requires a successful current GPU preview and a new material path.");
	ImGui::EndDisabled();
	ImGui::EndDisabled();
	ImGui::TextWrapped("%s", mStatus.c_str());
}
void ShaderGraphEditor::draw() {
	auto& state = *mState;
	bool handled = false;
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (state.host) {
		auto it = state.host->store.windows.find(viewPath);
		if (it != state.host->store.windows.end() && it->second.instance) {
			auto& visible = it->second.instance->open;
			if (visible) {
				state.visible = true;
				state.host->drawWindow(viewPath);
			}
			if (state.visible && !visible) {
				close();
			}
			visible = state.visible;
			handled = true;
		}
	}
#endif
	if (!handled && state.visible) {
		bool visible = true;
		ImGui::SetNextWindowSize({ 1200, 760 }, ImGuiCond_FirstUseEver);
		if (ImGui::Begin(windowTitle, &visible)) {
			drawToolbar();
			const auto size = ImGui::GetContentRegionAvail();
			if (ImGui::BeginChild("Graph workspace", { size.x * .64f, 0 })) {
				if (ImGui::BeginChild("Canvas", { 0, size.y * .78f })) {
					drawCanvas();
				}
				ImGui::EndChild();
				drawDiagnostics();
			}
			ImGui::EndChild();
			ImGui::SameLine();
			if (ImGui::BeginChild("Inspector")) {
				if (ImGui::BeginChild("Properties", { 0, size.y * .48f })) {
					drawProperties();
				}
				ImGui::EndChild();
				drawPreview();
			}
			ImGui::EndChild();
		}
		ImGui::End();
		if (!visible) {
			close();
		}
	}
	drawDialogs();
}
}
#endif
