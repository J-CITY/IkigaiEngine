#include "shaderEditor.h"
#ifdef USE_EDITOR
#include "imgui.h"
#include "materialEditor.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/fileWatcher.h"
#include "resourceModule/serviceManager.h"
#include "shaderApply.h"
#include "shaderCompiler.h"
#include "shaderPreview.h"
#include "utilsModule/stringUtils.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <future>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	constexpr auto title = "Shader Editor";
	using Stage = RENDER::ShaderType;
	constexpr std::pair<std::string_view, Stage> stages[] { { ".frag", Stage::FRAGMENT }, { ".vert", Stage::VERTEX }, { ".comp", Stage::COMPUTE },
		{ ".geom", Stage::GEOMETRY }, { ".tesc", Stage::TESSELLATION_CONTROL }, { ".tese", Stage::TESSELLATION_EVALUATION }, { ".mesh", Stage::MESH },
		{ ".rgen", Stage::RAYGEN }, { ".rchit", Stage::CLOSEST_HIT }, { ".rahit", Stage::ANY_HIT }, { ".rmiss", Stage::MISS },
		{ ".rcall", Stage::CALLABLE }, { ".rint", Stage::INTERSECTION } };
	std::string fileName(const std::string& path) {
		return path.substr(path.find_last_of('/') + 1);
	}
	bool fileLink(const std::string& path, bool selected = false) {
		ImGui::PushID(path.c_str());
		auto label = path.starts_with("/shaders/") ? path.substr(9) : path;
		const bool clicked = ImGui::Selectable(label.c_str(), selected);
		ImGui::SetItemTooltip("%s", path.c_str());
		ImGui::PopID();
		return clicked;
	}
}

struct ShaderEditor::State {
	explicit State(ShaderEditor& editor, MaterialEditor& material)
		: owner(editor)
		, material(material) { }
	ShaderEditor& owner;
	MaterialEditor& material;
	ShaderPreview preview {};
	ShaderCatalog catalog {};
	std::future<ShaderCatalog> scanning {};
	bool visible = false;
	bool focus = false;
	bool initialized = false;
	bool showFiles = true;
	bool showPreview = true;
	bool sources = false;
	bool compileRequested = false;
	bool applyRequested = false;
	std::string filter {};
	std::string program {};
	std::string active {};
	std::string status {};
	std::vector<ShaderIssue> errors {};
	std::vector<std::string> users {};
	std::vector<std::string> includes {};
	int layers = 0;
	Stage stage = Stage::FRAGMENT;

	void refresh() {
		if (!scanning.valid()) {
			scanning = std::async(std::launch::async, [] {
				ShaderCatalog result;
				result.refresh();
				return result;
			});
		}
	}

	void select(const std::string& path) {
		if (program != path) {
			preview.reset();
			program = path;
			status.clear();
			errors.clear();
			layers = 0;
			if (!path.empty() && catalog.programs.at(path).resource.supportsPbrLayers && material.draft().ShaderPath == path) {
				layers = std::min(3, static_cast<int>(material.draft().PbrLayers.Layers.size()));
			}
		}
		includes = path.empty() ? std::vector<std::string> {} : catalog.includes(path);
	}

	void syncSource() {
		active = owner.documents.activePath();
		catalog.updateIncludes(owner.documents.buffers());
		users = active.empty() ? std::vector<std::string> {} : catalog.users(active);
		if (!active.empty() && std::ranges::find(users, program) == users.end()) {
			select(users.empty() ? "" : users.front());
		}
		if (program.empty()) {
			auto name = std::string_view(active);
			if (name.ends_with(".glsl")) {
				name.remove_suffix(5);
			}
			stage = Stage::FRAGMENT;
			for (const auto& [ext, type] : stages) {
				if (name.ends_with(ext)) {
					stage = type;
					break;
				}
			}
			errors.clear();
			status.clear();
		}
		else {
			includes = catalog.includes(program);
		}
	}

	void pollCatalog() {
		if (scanning.valid() && scanning.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
			try {
				auto next = scanning.get();
				for (const auto& [path, item] : catalog.programs) {
					// A descriptor opened explicitly may be under a mount alias that isn't
					// enumerated by the parent directory, or next to an exported material.
					if (!next.programs.contains(path) && RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().isFileExist(path)) {
						next.index(path);
					}
				}
				catalog = std::move(next);
				initialized = true;
				users.clear();
				if (!catalog.programs.contains(program)) {
					select("");
				}
				if (program.empty() || (!catalog.programs.at(program).binary && catalog.programs.at(program).error.empty())) {
					syncSource();
				}
			} catch (const std::exception& error) {
				status = error.what();
			}
		}
	}

	void open(const std::string& path) {
		if (!path.ends_with(".shader")) {
			owner.documents.open(path);
			// Shader Graph exports the descriptor beside its material, also outside /shaders.
			if (!path.starts_with("/shaders/")) {
				const auto folder = std::filesystem::path(path).parent_path().generic_string();
				for (const auto& entry : RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().listLiveDirectory(folder)) {
					if (!entry.isDirectory && entry.path.ends_with(".shader") && !catalog.programs.contains(entry.path)) {
						catalog.index(entry.path);
					}
				}
			}
			syncSource();
			return;
		}
		catalog.index(path);
		select(path);
		users.clear();
		errors.clear();
		status.clear();
		const auto& item = catalog.programs.at(path);
		if (!item.error.empty() || item.binary) {
			status = item.binary ? "Binary program. Stage information only." : item.error;
			return;
		}
		const RENDER::RayTracingShader* first = nullptr;
		for (const auto& input : item.stages) {
			if (!input.Path.empty() && input.Language == "GLSL" && (!first || input.Stage == Stage::FRAGMENT)) {
				first = &input;
			}
		}
		if (first) {
			owner.documents.open(first->Path);
			syncSource();
		}
		else {
			status = "This program has no external GLSL sources.";
		}
	}

	void compile(RENDER::Renderer& renderer) {
		ShaderProgram standalone;
		auto buffers = owner.documents.buffers();
		const bool stageOnly = program.empty();
		if (stageOnly) {
			standalone.resource.path = active;
			auto& input = standalone.stages.emplace_back();
			input.Stage = stage;
			input.Path = active;
		}
		else {
			catalog.index(program);
			catalog.updateIncludes(buffers);
			users = catalog.users(active);
			includes = catalog.includes(program);
		}
		auto build = CompileShaderProgram(renderer, stageOnly ? standalone : catalog.programs.at(program), layers, buffers, stageOnly);
		errors = std::move(build.errors);
		if (!errors.empty()) {
			status = "Compilation failed. Previous preview retained.";
			return;
		}
		status = "Compiled " + std::to_string(build.stages) + (build.stages == 1 ? " stage" : " stages");
		status += build.shader ? " on the active backend" : " to SPIR-V";
		status += "  |  " + fileName(stageOnly ? active : program);
		if (build.shader) {
			preview.setShader(std::move(build.shader), material);
		}
	}

	void drawFiles() {
		ImGui::SetNextItemWidth(-1.f);
		ImGui::InputTextWithHint("##ShaderFilter", "Filter by path", &filter);
		if (ImGui::RadioButton("Programs", !sources)) {
			sources = false;
		}
		ImGui::SameLine();
		if (ImGui::RadioButton("Sources", sources)) {
			sources = true;
		}
		const auto query = UTILS::ToLower(filter);
		std::string clicked;
		if (ImGui::BeginChild("Files", { 0.f, std::max(100.f, ImGui::GetContentRegionAvail().y * .49f) },
				ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeY, ImGuiWindowFlags_HorizontalScrollbar)) {
			const auto entry = [&](const std::string& path) {
				if ((query.empty() || UTILS::ToLower(path).find(query) != std::string::npos)
					&& fileLink(path, path == (sources ? active : program))) {
					clicked = path;
				}
			};
			if (sources) {
				for (const auto& path : catalog.sources) {
					entry(path);
				}
			}
			else {
				for (const auto& [path, item] : catalog.programs) {
					entry(path);
				}
			}
		}
		ImGui::EndChild();
		ImGui::BeginDisabled(scanning.valid());
		if (ImGui::SmallButton(scanning.valid() ? "Indexing..." : "Refresh files")) {
			refresh();
		}
		ImGui::EndDisabled();
		if (!program.empty()) {
			const auto& item = catalog.programs.at(program);
			if (owner.inspect) {
				ImGui::SameLine();
				if (ImGui::SmallButton("Descriptor")) {
					owner.inspect(program);
				}
			}
			if (!item.resource.pbrLayerVariant.empty() && ImGui::SmallButton("Open layered variant")) {
				clicked = item.resource.pbrLayerVariant;
			}
			ImGui::SeparatorText("Stages");
			for (const auto& input : item.stages) {
				ImGui::BeginDisabled(item.binary || input.Path.empty() || input.Language != "GLSL");
				ImGui::PushID(&input);
				const auto label = input.Name + "   " + fileName(input.Path);
				if (ImGui::Selectable(label.c_str(), input.Path == active)) {
					clicked = input.Path;
				}
				ImGui::SetItemTooltip("%s", input.Path.c_str());
				ImGui::PopID();
				ImGui::EndDisabled();
			}
			if (!includes.empty() && ImGui::CollapsingHeader("Includes", ImGuiTreeNodeFlags_DefaultOpen)) {
				ImGui::PushID("Includes");
				for (const auto& file : includes) {
					if (fileLink(file, file == active)) {
						clicked = file;
					}
				}
				ImGui::PopID();
			}
		}
		if (!clicked.empty()) {
			owner.open(clicked);
		}
	}

	void toolbar(bool compact) {
		ImGui::Checkbox("Files", &showFiles);
		ImGui::SameLine();
		if (compact) {
			if (ImGui::Button("Preview")) {
				ImGui::OpenPopup("Preview");
			}
			if (ImGui::BeginPopup("Preview")) {
				ImGui::BeginChild("Preview surface", { 280.f, 400.f });
				preview.draw();
				ImGui::EndChild();
				ImGui::EndPopup();
			}
		}
		else {
			ImGui::Checkbox("Preview", &showPreview);
			ImGui::SameLine();
		}
		const bool layered = !program.empty() && catalog.programs.at(program).resource.supportsPbrLayers;
		const auto& style = ImGui::GetStyle();
		const float actions
			= ImGui::CalcTextSize("Compile").x + ImGui::CalcTextSize("Compile & Apply").x + 4.f * style.FramePadding.x + 2.f * style.ItemSpacing.x;
		const float available = ImGui::GetContentRegionAvail().x - (layered ? 96.f + style.ItemSpacing.x : 0.f);
		const bool wrap = available < 100.f + actions;
		ImGui::SetNextItemWidth(std::max(80.f, available - (wrap ? 0.f : actions)));
		if (program.empty()) {
			if (ImGui::BeginCombo("##stage", active.empty() ? "Open a shader or source" : RENDER::ShaderResource::toStr.at(stage).c_str())) {
				for (const auto& [ext, type] : stages) {
					if (ImGui::Selectable(RENDER::ShaderResource::toStr.at(type).c_str(), type == stage)) {
						stage = type;
					}
				}
				ImGui::EndCombo();
			}
			ImGui::SetItemTooltip("Standalone stage. Shared includes compile as part of a program.");
		}
		else {
			if (ImGui::BeginCombo("##program", program.c_str())) {
				for (const auto& path : users) {
					if (ImGui::Selectable(path.c_str(), program == path)) {
						select(path);
					}
				}
				ImGui::EndCombo();
			}
			ImGui::SetItemTooltip("Programs using this source (%zu)", users.size());
			if (layered) {
				ImGui::SameLine();
				ImGui::SetNextItemWidth(96.f);
				if (ImGui::SliderInt("##layers", &layers, 0, 3, "Layers %d", ImGuiSliderFlags_AlwaysClamp)) {
					preview.reset();
				}
				ImGui::SetItemTooltip("IKIGAI_PBR_LAYER_COUNT");
			}
		}
		if (!wrap) {
			ImGui::SameLine();
		}
		const auto& io = ImGui::GetIO();
		const bool shortcut = owner.focused() && io.KeyCtrl && !io.KeyAlt && !io.AppFocusLost && ImGui::IsKeyPressed(ImGuiKey_Enter, false);
		const bool enabled = !owner.documents.busy() && (!program.empty() ? !catalog.programs.at(program).binary : !active.empty());
		ImGui::BeginDisabled(!enabled);
		if (ImGui::Button("Compile") || (enabled && shortcut && !io.KeyShift)) {
			compileRequested = true;
			status = "Compiling...";
		}
		ImGui::SetItemTooltip("Ctrl+Enter  |  Compile open buffers without saving or changing the scene");
		ImGui::EndDisabled();
		if (ImGui::GetContentRegionAvail().x >= actions) {
			ImGui::SameLine();
		}
		const bool applicable = enabled && !program.empty() && !active.empty() && catalog.programs.at(program).resource.Shaders.empty();
		ImGui::BeginDisabled(!applicable);
		if (ImGui::Button("Compile & Apply") || (applicable && shortcut && io.KeyShift)) {
			applyRequested = true;
			status = "Preparing scene shaders...";
		}
		ImGui::SetItemTooltip("Ctrl+Shift+Enter  |  Update loaded programs and their variants without saving");
		ImGui::EndDisabled();
	}

	void output() {
		ImGui::SeparatorText("Compiler");
		if (ImGui::BeginChild("Diagnostics", {}, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
			ImGui::TextUnformatted(status.empty() ? "Compile uses all open buffers. Save writes only the active file." : status.c_str());
			for (const auto& issue : errors) {
				ImGui::PushID(&issue);
				if (issue.line > 0) {
					const auto label = issue.stage + "   " + issue.path + ":" + std::to_string(issue.line);
					if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_None, { ImGui::CalcTextSize(label.c_str()).x, 0.f })) {
						try {
							owner.documents.open(issue.path, issue.line);
						} catch (const std::exception& error) {
							status = error.what();
						}
					}
					ImGui::SameLine();
				}
				else {
					ImGui::TextDisabled("%s", issue.stage.c_str());
					ImGui::SameLine();
				}
				ImGui::TextColored({ 1.f, .52f, .41f, 1.f }, "%s", issue.message.c_str());
				ImGui::PopID();
			}
		}
		ImGui::EndChild();
	}
};

ShaderEditor::ShaderEditor(MaterialEditor& material)
	: mState(std::make_unique<State>(*this, material)) {
	documents.beforeSave
		= [](const std::string& path, const std::string& bytes) { RESOURCES::FileWatcher::getInstance()->expectEditorWrite(path, bytes); };
}
ShaderEditor::~ShaderEditor() = default;

void ShaderEditor::show() {
	mState->visible = true;
	mState->focus = true;
	if (!mState->initialized) {
		mState->refresh();
	}
}
void ShaderEditor::open(std::string path) {
	show();
	try {
		mState->open(RESOURCES::FileSystem::normalizePath(std::move(path)));
	} catch (const std::exception& error) {
		mState->status = error.what();
	}
}
bool ShaderEditor::focused() const {
	return mState->visible && resourceWindowFocused(title);
}
void ShaderEditor::beginFrame() {
	mState->preview.beginFrame();
}
void ShaderEditor::applyPending(RENDER::Renderer& renderer, RENDER::GameRendererInterface& game, bool canApply) {
	auto& s = *mState;
	if (!std::exchange(s.applyRequested, false)) {
		return;
	}
	s.errors.clear();
	if (!canApply || documents.busy() || s.active != documents.activePath() || s.program.empty()) {
		s.status = "Apply cancelled. Wait for a stable scene and source selection.";
		return;
	}
	ShaderApplyResult applied;
	try {
		auto buffers = documents.buffers();
		s.catalog.index(s.program);
		s.catalog.updateIncludes(buffers);
		s.users = s.catalog.users(s.active);
		s.includes = s.catalog.includes(s.program);
		applied = ApplyShaderProgram(renderer, game, s.program, s.layers, s.active, std::move(buffers), documents.changedSources());
	} catch (const std::exception& error) {
		s.status = error.what();
		return;
	}
	s.errors = std::move(applied.errors);
	if (!s.errors.empty()) {
		s.status = "Apply failed. Scene and preview unchanged.";
		return;
	}
	documents.applied(applied.sources);
	s.status = "Applied to " + std::to_string(applied.instances) + (applied.instances == 1 ? " loaded shader, " : " loaded shaders, ")
		+ std::to_string(applied.variants) + (applied.variants == 1 ? " variant." : " variants.") + " Files unchanged.";
	if (!applied.warning.empty()) {
		s.status += " " + applied.warning;
	}
	try {
		s.preview.setShader(std::move(applied.preview), s.material);
	} catch (const std::exception& error) {
		s.status += std::string(" Preview unavailable: ") + error.what();
	}
}
void ShaderEditor::renderPreview(RENDER::Renderer& renderer) {
	auto& s = *mState;
	if (std::exchange(s.compileRequested, false)) {
		try {
			s.compile(renderer);
		} catch (const std::exception& error) {
			s.status = error.what();
		}
	}
	s.preview.render(renderer);
}
void ShaderEditor::draw() {
	auto& s = *mState;
	documents.poll();
	s.pollCatalog();
	if (!s.visible) {
		return;
	}
	const auto area = ImGui::GetMainViewport()->WorkSize;
	ImGui::SetNextWindowSize({ std::min(1200.f, area.x * .93f), std::min(800.f, area.y * .88f) }, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetWorkCenter(), ImGuiCond_FirstUseEver, { .5f, .5f });
	if (std::exchange(s.focus, false)) {
		ImGui::SetNextWindowFocus();
	}
	if (ImGui::Begin(title, &s.visible, ImGuiWindowFlags_NoScrollbar)) {
		if (s.active != documents.activePath()) {
			s.syncSource();
		}
		const float width = ImGui::GetContentRegionAvail().x;
		const bool compact = width <= (s.showFiles ? 870.f : 620.f);
		s.toolbar(compact);
		const bool side = s.showPreview && !compact;
		const auto height = std::max(110.f, ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing() * 5.5f);
		if (s.showFiles) {
			if (ImGui::BeginChild("Browser", { std::min(280.f, width * .25f), height }, ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeX,
					ImGuiWindowFlags_HorizontalScrollbar)) {
				s.drawFiles();
			}
			ImGui::EndChild();
			ImGui::SameLine();
		}
		const auto previewWidth = std::min(282.f, width * .25f);
		if (ImGui::BeginChild("Documents", { side ? -previewWidth : 0.f, height }, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
			documents.draw();
		}
		ImGui::EndChild();
		if (side) {
			ImGui::SameLine();
			if (ImGui::BeginChild("Material preview", { 0.f, height }, ImGuiChildFlags_Borders)) {
				s.preview.draw();
			}
			ImGui::EndChild();
		}
		s.output();
	}
	ImGui::End();
}
}
#endif
