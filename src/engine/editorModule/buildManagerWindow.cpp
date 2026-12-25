#include "buildManagerWindow.h"

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "buildPipelineRunner.h"
#include "imgui.h"
#include "imguiViewsModule/viewHost.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include "utilsModule/stringUtils.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <serdepp/attribute/default.hpp>
#include <string_view>
#include <utility>
#include <vector>

namespace IKIGAI::EDITOR {
namespace {
	constexpr auto ViewPath = "/ui/windows/build-manager.json";
	constexpr auto ControllerName = "build_manager";

	enum class Platform : int { Windows, Linux, MacOS, Web, Android, IOS, Quest };
	enum class Configuration : int { Debug, Release };
	enum class Action { Validate, Import, Cook, Build, Run };
	enum class Severity { Error, Warning };
	constexpr Platform HostPlatform =
#if defined(_WIN32)
		Platform::Windows;
#elif defined(__APPLE__)
		Platform::MacOS;
#else
		Platform::Linux;
#endif

	struct Backend {
		const char* name;
		const char* label;
		uint8_t bit;
	};
	constexpr uint8_t OpenGL = 1u << 0;
	constexpr uint8_t Vulkan = 1u << 1;
	constexpr uint8_t DirectX = 1u << 2;
	constexpr uint8_t Metal = 1u << 3;
	constexpr std::array Backends {
		Backend { "opengl", "OpenGL", OpenGL },
		Backend { "vulkan", "Vulkan", Vulkan },
		Backend { "dx12", "DirectX 12", DirectX },
		Backend { "metal", "Metal", Metal },
	};
	constexpr std::array PlatformNames { "windows", "linux", "macos", "web", "android", "ios", "quest" };
	constexpr std::array ConfigurationNames { "Debug", "Release" };
	// Keep the choices in sync with ikigai_configure_engine_options in cmake/EngineOptions.cmake.
	constexpr std::array<uint8_t, PlatformNames.size()> AllowedBackends {
		OpenGL | Vulkan | DirectX,
		OpenGL | Vulkan,
		OpenGL | Vulkan | Metal,
		OpenGL,
		OpenGL,
		OpenGL | Metal,
		OpenGL | Vulkan,
	};
	constexpr int DefaultMipFloor = 128;
	constexpr int MaxMipFloor = 16384;
	constexpr std::size_t MaxRecipeSize = 512 * 1024;

	struct Recipe {
		int version = 1;
		std::string importer {};
		std::string source {};
		std::string output {};
		int floor = DefaultMipFloor;
		bool repeat = false;
		std::map<std::string, std::string> published {};

		template <class Context> static constexpr auto serde(Context& context, Recipe& value) {
			return serde::serde_struct(context, value)
				.field(&Recipe::version, "version")
				.field(&Recipe::importer, "importer")
				.field(&Recipe::source, "source")
				.field(&Recipe::output, "output")
				.field(&Recipe::floor, "floor", serde::attribute::default_ { DefaultMipFloor })
				.field(&Recipe::repeat, "repeat", serde::attribute::default_ { false })
				.field(&Recipe::published, "published", serde::attribute::default_ { std::map<std::string, std::string> {} });
		}
	};

	struct LogLine {
		std::string_view text {};
		std::optional<Severity> severity {};
	};

	constexpr const char* actionToken(Action action) {
		switch (action) {
		case Action::Validate:
			return "validate";
		case Action::Import:
			return "import";
		case Action::Cook:
			return "cook";
		case Action::Build:
			return "build";
		case Action::Run:
			return "run";
		}
		return "";
	}

	constexpr const char* actionLabel(Action action) {
		switch (action) {
		case Action::Validate:
			return "Validation";
		case Action::Import:
			return "Import";
		case Action::Cook:
			return "Cooking";
		case Action::Build:
			return "Build";
		case Action::Run:
			return "Build & Run";
		}
		return "";
	}

	bool isPng(std::string_view path) {
		return path.starts_with('/') && UTILS::ToLower(path).ends_with(".png");
	}

	std::optional<Severity> severityOf(std::string_view line) {
		if (line.starts_with("[error]")) {
			return Severity::Error;
		}
		if (line.starts_with("[warning]")) {
			return Severity::Warning;
		}
		return {};
	}
}

struct BuildManagerWindow::State {
	UI::ViewHost* host = nullptr;
	BuildPipelineRunner pipeline {};
	Platform platform = HostPlatform;
	Configuration configuration = Configuration::Debug;
	uint8_t backends = OpenGL;
	bool focusRequested = false;
	bool expandImport = false;
	bool savedRecipe = false;
	bool repeat = false;
	bool scrollOutput = false;
	int mipFloor = DefaultMipFloor;
	int severityFilter = 0;
	std::string source {};
	std::string recipeError {};
	std::string status {};
	std::string startedImport {};
	std::optional<Action> activeAction {};
	std::string log {};
	std::string reportPath {};
	std::vector<LogLine> lines {};
	ImGuiTextFilter diagnosticFilter {};

	bool canStart() const {
		return !pipeline.running() && backends != 0;
	}

	bool canRun() const {
		return canStart() && (platform == HostPlatform || platform == Platform::Web);
	}

	void setPlatform(Platform value) {
		platform = value;
		backends &= AllowedBackends[static_cast<std::size_t>(platform)];
		if (platform == Platform::Quest && backends == (OpenGL | Vulkan)) {
			backends = OpenGL;
		}
	}

	void loadRecipe() {
		savedRecipe = false;
		recipeError.clear();
		mipFloor = DefaultMipFloor;
		repeat = false;
		if (!isPng(source) || !RESOURCES::ServiceManager::Check<RESOURCES::FileSystem>()) {
			return;
		}
		try {
			auto& files = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
			const auto file = files.getLiveFile(source + ".import.json");
			if (!file || !file->isValid()) {
				return;
			}
			if (file->getSize() > MaxRecipeSize) {
				recipeError = "The import recipe is too large to display.";
				return;
			}
			const auto recipe = DATA::readDescriptor<Recipe>(UI::Json::parse(file->readStr()));
			if (recipe.version != 1 || recipe.importer != "png" || recipe.source != source || recipe.floor < 1 || recipe.floor > MaxMipFloor) {
				recipeError = "The saved PNG recipe is invalid.";
				return;
			}
			mipFloor = recipe.floor;
			repeat = recipe.repeat;
			savedRecipe = true;
		} catch (const std::exception& error) {
			recipeError = "Could not read the PNG recipe. ";
			recipeError += error.what();
		}
	}

	void start(Action action, bool selectedSource = false, bool applyRecipeSettings = false) {
		if (!canStart() || (action == Action::Run && !canRun()) || (selectedSource && !isPng(source))) {
			return;
		}
		std::vector<std::string> arguments { actionToken(action), "--platform", PlatformNames[static_cast<std::size_t>(platform)], "--config",
			ConfigurationNames[static_cast<std::size_t>(configuration)], "--backends" };
		for (const auto& backend : Backends) {
			if ((backends & backend.bit) != 0) {
				arguments.emplace_back(backend.name);
			}
		}
		if (selectedSource) {
			arguments.insert(arguments.end(), { "--source", source });
			if (applyRecipeSettings) {
				if (mipFloor < 1 || mipFloor > MaxMipFloor) {
					return;
				}
				arguments.insert(arguments.end(), { "--floor", std::to_string(mipFloor), repeat ? "--repeat" : "--no-repeat" });
			}
		}
		reportPath.clear();
		lines.clear();
		log.clear();
		startedImport.clear();
		activeAction.reset();
		scrollOutput = true;
		if (pipeline.start(arguments)) {
			activeAction = action;
			status = std::string(actionLabel(action)) + " in progress";
			if (action == Action::Import) {
				startedImport = source;
			}
		}
		else {
			status = std::string(actionLabel(action)) + " could not start";
		}
	}

	void poll() {
		pipeline.poll();
		if (!activeAction || pipeline.running()) {
			return;
		}
		const int code = pipeline.exitCode();
		status = actionLabel(*activeAction);
		if (code == 0) {
			status += " completed";
		}
		else {
			status += " failed with exit code " + std::to_string(code);
		}
		activeAction.reset();
		if (code == 0 && !startedImport.empty() && source == startedImport) {
			loadRecipe();
		}
		startedImport.clear();
	}

	void drawBackends() {
		ImGui::SeparatorText("Graphics backends");
		const auto available = AllowedBackends[static_cast<std::size_t>(platform)];
		const float rightEdge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
		bool first = true;
		for (const auto& backend : Backends) {
			if ((available & backend.bit) == 0) {
				continue;
			}
			if (!first) {
				const auto width = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(backend.label).x;
				if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= rightEdge) {
					ImGui::SameLine();
				}
			}
			first = false;
			const bool selected = (backends & backend.bit) != 0;
			if (platform == Platform::Quest) {
				if (ImGui::RadioButton(backend.label, selected)) {
					backends = backend.bit;
				}
			}
			else {
				bool checked = selected;
				if (ImGui::Checkbox(backend.label, &checked)) {
					if (checked) {
						backends |= backend.bit;
					}
					else {
						backends &= static_cast<uint8_t>(~backend.bit);
					}
				}
			}
		}
		if (backends == 0) {
			ImGui::TextDisabled("Select a graphics backend.");
		}
		if (platform != HostPlatform && platform != Platform::Web) {
			ImGui::TextDisabled("Build & Run is available for this desktop and Web.");
		}
	}

	void drawImport() {
		if (std::exchange(expandImport, false)) {
			ImGui::SetNextItemOpen(true);
		}
		if (!ImGui::CollapsingHeader("PNG import")) {
			return;
		}
		ImGui::BeginDisabled(pipeline.running());
		ImGui::InputTextWithHint("Source", "/textures/example.png", &source);
		bool reload = ImGui::IsItemDeactivatedAfterEdit();
		if (ImGui::BeginDragDropTarget()) {
			const auto* payload = ImGui::AcceptDragDropPayload("DND_TEXTURE_PATH");
			if (payload && payload->DataSize > 1) {
				const std::string_view dropped(static_cast<const char*>(payload->Data), static_cast<std::size_t>(payload->DataSize) - 1);
				if (isPng(dropped)) {
					source.assign(dropped);
					reload = true;
				}
			}
			ImGui::EndDragDropTarget();
		}
		if (reload) {
			loadRecipe();
		}
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.f);
		ImGui::InputInt("Mip size floor", &mipFloor);
		ImGui::SameLine();
		ImGui::Checkbox("Repeat sampling", &repeat);
		if (!recipeError.empty()) {
			ImGui::TextWrapped("%s", recipeError.c_str());
		}
		const bool validFloor = 1 <= mipFloor && mipFloor <= MaxMipFloor;
		if (!validFloor) {
			ImGui::TextDisabled("Mip size floor must be between 1 and %d.", MaxMipFloor);
		}
		ImGui::BeginDisabled(!canStart() || !isPng(source));
		ImGui::BeginDisabled(!validFloor);
		if (ImGui::Button(savedRecipe ? "Apply import settings" : "Import PNG")) {
			start(Action::Import, true, true);
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(!savedRecipe);
		if (ImGui::Button("Reimport saved recipe")) {
			start(Action::Import, true);
		}
		ImGui::EndDisabled();
		if (ImGui::Button("Validate PNG")) {
			start(Action::Validate, true);
		}
		ImGui::SameLine();
		if (ImGui::Button("Cook PNG")) {
			start(Action::Cook, true);
		}
		ImGui::EndDisabled();
		ImGui::EndDisabled();
	}

	void updateLog() {
		if (log == pipeline.output()) {
			return;
		}
		log = pipeline.output();
		lines.clear();
		constexpr std::string_view reportPrefix = "Report: ";
		std::string_view remaining(log);
		while (!remaining.empty()) {
			const auto split = remaining.find('\n');
			auto line = remaining.substr(0, split);
			if (line.ends_with('\r')) {
				line.remove_suffix(1);
			}
			lines.push_back({ line, severityOf(line) });
			if (line.starts_with(reportPrefix) && (split != std::string_view::npos || !pipeline.running())) {
				reportPath = line.substr(reportPrefix.size());
			}
			if (split == std::string_view::npos) {
				break;
			}
			remaining.remove_prefix(split + 1);
		}
		scrollOutput = true;
	}

	void drawOutput() {
		if (log.empty()) {
			ImGui::TextDisabled(pipeline.running() ? "Waiting for output..." : "Run an action to see the log.");
		}
		else {
			if (ImGui::Button("Copy log")) {
				ImGui::SetClipboardText(log.c_str());
			}
			if (ImGui::BeginChild("log", {}, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
				const float lineHeight = ImGui::GetTextLineHeightWithSpacing();
				const bool follow = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - lineHeight;
				ImGuiListClipper clipper;
				clipper.Begin(static_cast<int>(lines.size()), lineHeight);
				while (clipper.Step()) {
					for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index) {
						const auto line = lines[index].text;
						ImGui::TextUnformatted(line.data(), line.data() + line.size());
					}
				}
				if (follow && scrollOutput) {
					ImGui::SetScrollY(lineHeight * static_cast<float>(lines.size()));
				}
				scrollOutput = false;
			}
			ImGui::EndChild();
		}
	}

	void drawDiagnostics() {
		constexpr const char* SeverityItems[] { "All severities", "Errors", "Warnings" };
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.f);
		ImGui::Combo("##severity", &severityFilter, SeverityItems, static_cast<int>(std::size(SeverityItems)));
		ImGui::SameLine();
		diagnosticFilter.Draw("Search", ImGui::GetFontSize() * 11.f);

		unsigned errors = 0;
		unsigned warnings = 0;
		std::vector<std::string_view> filtered;
		for (const auto& line : lines) {
			if (!line.severity) {
				continue;
			}
			const bool error = *line.severity == Severity::Error;
			errors += error;
			warnings += !error;
			if ((severityFilter == 1 && !error) || (severityFilter == 2 && error)) {
				continue;
			}
			if (diagnosticFilter.PassFilter(line.text.data(), line.text.data() + line.text.size())) {
				filtered.push_back(line.text);
			}
		}
		ImGui::TextDisabled("%u errors, %u warnings", errors, warnings);
		if (filtered.empty()) {
			if (errors || warnings) {
				ImGui::TextDisabled("No matching diagnostics.");
			}
			return;
		}
		if (ImGui::BeginChild("diagnostics", {}, ImGuiChildFlags_Borders)) {
			for (const auto line : filtered) {
				ImGui::PushTextWrapPos(0.f);
				ImGui::TextUnformatted(line.data(), line.data() + line.size());
				ImGui::PopTextWrapPos();
			}
		}
		ImGui::EndChild();
	}

	void drawReport() {
		updateLog();
		if (!status.empty()) {
			ImGui::TextWrapped("%s", status.c_str());
		}
		if (!reportPath.empty()) {
			if (ImGui::SmallButton("Copy report path")) {
				ImGui::SetClipboardText(reportPath.c_str());
			}
			ImGui::SameLine();
			ImGui::TextWrapped("%s", reportPath.c_str());
		}
		if (ImGui::BeginTabBar("build-report")) {
			if (ImGui::BeginTabItem("Output")) {
				drawOutput();
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Diagnostics")) {
				drawDiagnostics();
				ImGui::EndTabItem();
			}
			ImGui::EndTabBar();
		}
	}
};

BuildManagerWindow::BuildManagerWindow()
	: mState(std::make_unique<State>()) { }

BuildManagerWindow::~BuildManagerWindow() = default;

void BuildManagerWindow::registerView(UI::ViewHost& host) {
	mState->host = &host;
	auto controller = std::make_shared<UI::Controller>();
	auto* state = mState.get();
	controller->properties["build.idle"] = { UI::ValueType::Boolean, [state] { return !state->pipeline.running(); }, {}, {} };
	controller->properties["build.canStart"] = { UI::ValueType::Boolean, [state] { return state->canStart(); }, {}, {} };
	controller->properties["build.canRun"] = { UI::ValueType::Boolean, [state] { return state->canRun(); }, {}, {} };
	controller->properties["build.configuration"] = {
		UI::ValueType::Integer,
		[state] { return static_cast<int>(state->configuration); },
		[state](const UI::Json& value) {
			const int index = value.get<int>();
			if (!state->pipeline.running() && index >= 0 && index < static_cast<int>(ConfigurationNames.size())) {
				state->configuration = static_cast<Configuration>(index);
			}
		},
		{},
	};
	controller->properties["build.platform"] = {
		UI::ValueType::Integer,
		[state] { return static_cast<int>(state->platform); },
		[state](const UI::Json& value) {
			const int index = value.get<int>();
			if (!state->pipeline.running() && index >= 0 && index < static_cast<int>(PlatformNames.size())) {
				state->setPlatform(static_cast<Platform>(index));
			}
		},
		{},
	};
	controller->commands["build.validate"] = { {}, [state](const UI::Json&) { state->start(Action::Validate); } };
	controller->commands["build.cook"] = { {}, [state](const UI::Json&) { state->start(Action::Cook); } };
	controller->commands["build.build"] = { {}, [state](const UI::Json&) { state->start(Action::Build); } };
	controller->commands["build.run"] = { {}, [state](const UI::Json&) { state->start(Action::Run); } };
	host.store.factories[ControllerName] = [controller] { return controller; };
	host.registerWidget("build.backends", [state](const UI::Node&, UI::Controller&) { state->drawBackends(); });
	host.registerWidget("build.import", [state](const UI::Node&, UI::Controller&) { state->drawImport(); });
	host.registerWidget("build.report", [state](const UI::Node&, UI::Controller&) { state->drawReport(); });
	host.manageWindow(ViewPath);
}

void BuildManagerWindow::poll() {
	mState->poll();
}

void BuildManagerWindow::draw() {
	if (auto* host = mState->host) {
		const auto found = host->store.windows.find(ViewPath);
		if (found != host->store.windows.end() && found->second.instance && found->second.instance->open) {
			if (std::exchange(mState->focusRequested, false)) {
				ImGui::SetNextWindowFocus();
			}
			host->drawWindow(ViewPath);
		}
	}
}

void BuildManagerWindow::show() {
	if (auto* host = mState->host) {
		const auto found = host->store.windows.find(ViewPath);
		if (found != host->store.windows.end() && found->second.instance) {
			found->second.instance->open = true;
			mState->focusRequested = true;
		}
		else {
			mState->focusRequested = host->open(ViewPath);
		}
	}
}

void BuildManagerWindow::inspectAsset(std::string vfsPath) {
	if (!isPng(vfsPath)) {
		return;
	}
	mState->source = std::move(vfsPath);
	mState->loadRecipe();
	mState->expandImport = true;
	show();
}
}
#endif
