#include "scriptEditor.h"

#ifdef USE_EDITOR
#include "editorTheme.h"
#include "imguiHelper/TextEditor.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "scriptModule/scriptVfsPath.h"
#include "utilsModule/stringUtils.h"
#if USE_IKIGAI_SCRIPT
#include "scriptModule/scriptBreakpoint.h"
#include <Library/debug/DebugExpression.hpp>
#endif
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	constexpr auto windowTitle = "Script Editor###script-editor";

	bool isSource(std::string_view path) {
		return path.ends_with(".lua") || path.ends_with(".ik");
	}

	TextEditor::LanguageDefinition ikigaiLanguage() {
		auto language = TextEditor::LanguageDefinition::C();
		language.mName = "IkigaiScript";
		language.mIdentifiers.clear();
		language.mKeywords = { "fun", "var", "if", "else", "return", "while", "for", "in", "break", "continue", "true", "false", "null", "class",
			"this", "import", "as", "const", "defer", "match", "enum", "coro", "yield", "await", "spawn" };
		return language;
	}

	void goToLine(TextEditor& editor, int line) {
		if (line > 0 && line <= editor.GetTotalLines()) {
			const TextEditor::Coordinates cursor(line - 1, 0);
			editor.SetSelection(cursor, cursor);
			editor.SetCursorPosition(cursor);
		}
	}

#if USE_IKIGAI_SCRIPT
	using namespace IkigaiScript;
	namespace SceneDebug = SCRIPTING::SCRIPT_DEBUG;

	void drawValue(const DebugValue& value) {
		ImGui::PushID(&value);
		const bool leaf = value.children.empty();
		const bool expanded
			= ImGui::TreeNodeEx("value", leaf ? ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen : 0, "%s", value.name.c_str());
		ImGui::SameLine();
		ImGui::TextDisabled("%s", value.type.c_str());
		ImGui::SameLine();
		if (value.changed) {
			ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, .78f, .32f, 1.f));
		}
		ImGui::TextUnformatted(value.value.c_str());
		if (value.changed) {
			ImGui::PopStyleColor();
		}
		if (!leaf && expanded) {
			for (const auto& child : value.children) {
				drawValue(child);
			}
			if (value.truncated) {
				ImGui::TextDisabled("More entries omitted");
			}
			ImGui::TreePop();
		}
		ImGui::PopID();
	}

	void drawValues(const char* title, const std::vector<DebugValue>& values) {
		if (!values.empty() && ImGui::CollapsingHeader(title, ImGuiTreeNodeFlags_DefaultOpen)) {
			for (const auto& value : values) {
				drawValue(value);
			}
		}
	}
#endif
}

struct ScriptEditor::State {
	TextEditor editor {};
	bool visible = false;
	bool focus = false;
	bool lua = false;
	bool playing = false;
	bool bom = false;
	bool crlf = false;
	std::string directory = "/scripts";
#if USE_JSON_VIEWS && (USE_LUA || USE_IKIGAI_SCRIPT)
	std::string windowId = "MyTools";
	std::string windowPath;
	int windowScope = 0;
	bool inCheatPanel = false;
#endif
#if USE_IKIGAI_SCRIPT
	DebugSession session {};
	TextEditor::Breakpoints points {};
	std::optional<DebugSnapshot> snapshot {};
	std::string message {};
	std::string watch {};
	std::size_t frame = 0;
	std::uint64_t pauseNumber = 0;
	bool vm = false;
	bool breakOnError = true;
	bool hasRun = false;
#endif
};

ScriptEditor::ScriptEditor()
	: mState(std::make_unique<State>()) {
	mState->editor.SetShowWhitespaces(false);
	auto palette = TextEditor::GetDarkPalette();
	using Color = TextEditor::PaletteIndex;
	palette[static_cast<unsigned>(Color::Identifier)] = IM_COL32(210, 222, 239, 255);
	palette[static_cast<unsigned>(Color::Comment)] = IM_COL32(136, 177, 134, 255);
	palette[static_cast<unsigned>(Color::MultiLineComment)] = palette[static_cast<unsigned>(Color::Comment)];
	palette[static_cast<unsigned>(Color::Breakpoint)] = IM_COL32(249, 78, 86, 42);
	mState->editor.SetPalette(palette);
	ApplyTextEditorTheme(mState->editor);
}

ScriptEditor::~ScriptEditor() {
#if USE_IKIGAI_SCRIPT
	SceneDebug::disarm();
#endif
}

void ScriptEditor::show() {
	mState->visible = true;
	mState->focus = true;
	syncBreakpoints();
}

bool ScriptEditor::focused() const {
	return mState->visible && resourceWindowFocused(windowTitle);
}

bool ScriptEditor::debugging() const {
#if USE_IKIGAI_SCRIPT
	const auto state = mState->session.state();
	return state == DebugState::Paused || state == DebugState::Running;
#else
	return false;
#endif
}

void ScriptEditor::open(std::string path) {
	show();
	if (debugging()) {
		mStatus = "Stop the standalone debugger before opening another script.";
		return;
	}
	requestReplace([this, path = std::move(path)] {
		if (!isSource(path)) {
			throw std::runtime_error("Select a .ik or .lua source file.");
		}
		auto bytes = ResourceDocument::read(path);
		if (bytes.find('\0') != std::string::npos) {
			throw std::runtime_error("Cannot edit binary data.");
		}
		auto source = UTILS::NormalizeTextInput(bytes);
		replace(path, std::move(source), std::move(bytes));
	});
}

void ScriptEditor::create(bool lua) {
	requestReplace([this, lua] {
		mState->lua = lua;
		replace({}, lua ? "local Script = {}\n\nfunction Script:OnUpdate(dt)\nend\n\nreturn Script\n" : "fun OnUpdate(dt) {\n}\n", {});
	});
}

void ScriptEditor::replace(std::string path, std::string text, std::optional<std::string> original) {
	auto& s = *mState;
#if USE_JSON_VIEWS && (USE_LUA || USE_IKIGAI_SCRIPT)
	s.windowPath.clear();
#endif
	if (!path.empty()) {
		s.lua = path.ends_with(".lua");
	}
	s.bom = original && original->starts_with("\xef\xbb\xbf");
	s.crlf = original && original->find("\r\n") != std::string::npos;
	s.editor.SetLanguageDefinition(s.lua ? TextEditor::LanguageDefinition::Lua() : ikigaiLanguage());
	s.editor.SetBreakpoints({});
	s.editor.SetExecutionLine(0);
#if USE_IKIGAI_SCRIPT
	s.editor.SetBreakpointGutter(!s.lua);
	s.snapshot.reset();
	s.message.clear();
	s.hasRun = false;
	s.watch.clear();
#endif
	mDocument.reset(std::move(path), std::move(text), std::move(original));
	restored();
	mStatus.clear();
	syncBreakpoints();
}

void ScriptEditor::restored() {
	mState->editor.SetText(mDocument.current().get_ref<const std::string&>());
	goToLine(mState->editor, 1);
}

std::string ScriptEditor::suggestedPath() const {
#if USE_JSON_VIEWS && (USE_LUA || USE_IKIGAI_SCRIPT)
	if (mDocument.path().empty() && !mState->windowPath.empty()) {
		return mState->windowPath;
	}
#endif
	return mDocument.path().empty() ? (mState->lua ? "/scripts/NewScript.lua" : "/scripts/NewScript.ik") : mDocument.path();
}

void ScriptEditor::save(const std::string& path, SaveMode) {
	const auto target = RESOURCES::FileSystem::normalizePath(path);
	if (!target.starts_with("/scripts/") || !target.ends_with(mState->lua ? ".lua" : ".ik") || target.ends_with(".generated.ik")) {
		throw std::runtime_error("Save under /scripts/ with the original language extension. Generated files belong to Visual Scripting.");
	}
	const auto& source = mDocument.current().get_ref<const std::string&>();
	std::string bytes = mState->bom ? "\xef\xbb\xbf" : "";
	for (const char c : source) {
		if (c == '\n' && mState->crlf) {
			bytes += '\r';
		}
		bytes += c;
	}
	mDocument.writeExact(target, std::move(bytes), source);
}

void ScriptEditor::saved() {
	syncBreakpoints();
}

void ScriptEditor::setPlaying(bool playing) {
	auto& s = *mState;
	s.playing = playing;
#if USE_IKIGAI_SCRIPT
	s.hasRun = false;
	clearSceneBreakpoint();
	syncBreakpoints();
#endif
}

void ScriptEditor::clearSceneBreakpoint() {
#if USE_IKIGAI_SCRIPT
	mState->snapshot.reset();
	mState->message.clear();
	mState->editor.SetExecutionLine(0);
#endif
}

void ScriptEditor::syncBreakpoints() {
#if USE_IKIGAI_SCRIPT
	auto& s = *mState;
	s.points = s.editor.GetBreakpoints();
	if (s.playing && s.visible && !s.lua && !s.points.empty() && !mDocument.dirty() && !mDocument.empty()) {
		SceneDebug::arm(mDocument.path(), mDocument.current().get<std::string>(), s.points);
	}
	else {
		SceneDebug::disarm();
	}
	if (!s.playing && !s.lua) {
		s.session.clearBreakpoints();
		for (int line : s.points) {
			s.session.setBreakpoint(suggestedPath(), line);
		}
	}
#endif
}

bool ScriptEditor::takeSceneBreakpoint() {
#if USE_IKIGAI_SCRIPT
	auto& s = *mState;
	if (auto hit = SceneDebug::takeHit()) {
		s.visible = s.focus = true;
		s.snapshot = std::move(hit->snapshot);
		s.frame = 0;
		s.message = "Play  |  Instance " + std::to_string(hit->runtimeId) + "  |  Before line " + std::to_string(hit->line)
			+ "  |  Scene pauses after the frame";
		s.editor.SetExecutionLine(hit->line);
		goToLine(s.editor, hit->line);
		return true;
	}
#endif
	return false;
}

void ScriptEditor::drawToolbar() {
	auto& s = *mState;
	const bool locked = busy() || debugging() || s.playing;
	ImGui::BeginDisabled(locked);
	if (ImGui::Button("New .ik")) {
		create(false);
	}
	ImGui::SameLine();
	if (ImGui::Button("New Lua")) {
		create(true);
	}
#if USE_JSON_VIEWS && (USE_LUA || USE_IKIGAI_SCRIPT)
	ImGui::SameLine();
	if (ImGui::Button("New UI")) {
		ImGui::OpenPopup("New UI window");
	}
	if (ImGui::BeginPopup("New UI window")) {
		static constexpr const char* scopes[] = { "editor", "cheats", "shared" };
		ImGui::InputText("Window ID", &s.windowId);
		ImGui::Combo("Scope", &s.windowScope, scopes, IM_ARRAYSIZE(scopes));
		const bool cheats = std::string_view(scopes[s.windowScope]) == "cheats";
		if (cheats) {
			ImGui::Checkbox("Embed in Cheats panel (F2)", &s.inCheatPanel);
		}
		const bool valid = !s.windowId.empty() && s.windowId.size() <= 64
			&& s.windowId.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos;
		if (!valid) {
			ImGui::TextDisabled("Use 1 to 64 letters (A-Z, a-z), digits, underscores or hyphens.");
		}
#if !USE_CHEATS
		if (cheats) {
			ImGui::TextDisabled("Enable USE_CHEATS to display this window.");
		}
#endif
		ImGui::BeginDisabled(!valid);
		auto newWindow = [&](bool lua) {
			const auto path = std::string(SCRIPTING::WindowScriptRoot) + scopes[s.windowScope] + "/" + s.windowId + (lua ? ".lua" : ".ik");
			const auto registration = (cheats && s.inCheatPanel ? "UI.RegisterCheat(\"" : "UI.RegisterWindow(\"") + s.windowId + "\", \"" + s.windowId
				+ "\", \"Draw\", \"camera\")";
			requestReplace([this, lua, path, registration] {
				mState->lua = lua;
				const auto body = lua ? "function Draw()\n    UI.Text(Host.Get(\"camera.status\"))\nend\n\n"
									  : "fun Draw() {\n    UI.Text(Host.Get(\"camera.status\"));\n}\n\n";
				replace({}, body + registration + (lua ? "\n" : ";\n"), {});
				mState->windowPath = path;
			});
			ImGui::CloseCurrentPopup();
		};
#if USE_LUA
		if (ImGui::Button("Lua")) {
			newWindow(true);
		}
#endif
#if USE_LUA && USE_IKIGAI_SCRIPT
		ImGui::SameLine();
#endif
#if USE_IKIGAI_SCRIPT
		if (ImGui::Button("IkigaiScript")) {
			newWindow(false);
		}
#endif
		ImGui::EndDisabled();
		ImGui::EndPopup();
	}
#endif
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(busy() || debugging());
	if (ImGui::Button("Open")) {
		ImGui::OpenPopup("Open script");
	}
	if (ImGui::BeginPopup("Open script")) {
		ImGui::TextUnformatted(s.directory.c_str());
		if (s.directory != "/scripts" && ImGui::Selectable("../", false, ImGuiSelectableFlags_NoAutoClosePopups)) {
			s.directory.resize(s.directory.rfind('/'));
		}
		run([&] {
			const auto entries = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().listLiveDirectory(s.directory);
			for (const auto& entry : entries) {
				if (!entry.isDirectory && !isSource(entry.path)) {
					continue;
				}
				const auto label = entry.isDirectory ? entry.name + "/" : entry.name;
				if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_NoAutoClosePopups)) {
					if (entry.isDirectory) {
						s.directory = entry.path;
					}
					else {
						ImGui::CloseCurrentPopup();
						open(entry.path);
					}
				}
			}
		});
		ImGui::EndPopup();
	}
	ImGui::EndDisabled();
	if (mDocument.empty()) {
		return;
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(locked);
	const auto& io = ImGui::GetIO();
	const bool saveKey = focused() && io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_S, false)
		&& !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
	if (ImGui::Button("Save") || (!locked && saveKey && !io.KeyShift)) {
		dispatch(ResourceAction::Save);
	}
	ImGui::SameLine();
	if (ImGui::Button("Save as") || (!locked && saveKey && io.KeyShift)) {
		dispatch(ResourceAction::SaveAs);
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(mDocument.path().empty());
	if (ImGui::Button("Reload")) {
		open(mDocument.path());
	}
	ImGui::EndDisabled();
	ImGui::EndDisabled();
	ImGui::TextDisabled("%s%s%s", mDocument.dirty() ? "* " : "", suggestedPath().c_str(),
		s.playing										  ? "   (read only during Play)"
			: mDocument.path().ends_with(".generated.ik") ? "   (generated, read only)"
														  : "");
}

void ScriptEditor::drawDebugger() {
#if USE_IKIGAI_SCRIPT
	auto& s = *mState;
	if (suggestedPath().starts_with(SCRIPTING::WindowScriptRoot)) {
		ImGui::TextDisabled("Save to reload the UI script.");
		return;
	}
	auto& session = s.session;
	const auto status = session.status();
	const bool paused = status.state == DebugState::Paused;
	const bool running = status.state == DebugState::Running;
	const bool active = paused || running;
	const auto shortcut = [&](ImGuiKey key) { return focused() && !busy() && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(key, false); };

	if (!s.playing) {
		if (paused && status.pauseNumber != s.pauseNumber) {
			s.pauseNumber = status.pauseNumber;
			s.frame = 0;
			s.snapshot = session.snapshot();
			if (const auto location = session.location()) {
				s.message = status.reason + "  |  " + location->source + ":" + std::to_string(location->line);
				if (location->source == suggestedPath()) {
					s.editor.SetExecutionLine(location->line);
					goToLine(s.editor, location->line);
				}
			}
		}
		if (!paused) {
			s.snapshot.reset();
			s.editor.SetExecutionLine(0);
		}
		if (!active) {
			ImGui::BeginDisabled(busy());
			const bool runScript = ImGui::Button("Run");
			ImGui::SameLine();
			const bool debug = ImGui::Button("Debug");
			ImGui::SetItemTooltip("Pause on entry. Standalone runs execute top-level code without engine bindings or scene callbacks.");
			if (runScript || debug) {
				syncBreakpoints();
				s.pauseNumber = 0;
				s.hasRun = true;
				s.message.clear();
				session.setBreakOnException(s.breakOnError);
				session.start(mDocument.current().get<std::string>(), suggestedPath(), debug, s.vm ? DebugBackend::Vm : DebugBackend::Ast);
			}
			ImGui::SameLine();
			ImGui::Checkbox("VM", &s.vm);
			ImGui::SetItemTooltip("Use bytecode instead of the AST interpreter");
			ImGui::SameLine();
			ImGui::Checkbox("Break on error", &s.breakOnError);
			ImGui::EndDisabled();
		}
		else {
			if (paused) {
				if (ImGui::Button("Continue")) {
					session.resume();
				}
				ImGui::SameLine();
				if (ImGui::Button("Into") || (shortcut(ImGuiKey_F11) && !ImGui::GetIO().KeyShift)) {
					session.stepInto();
				}
				ImGui::SameLine();
				if (ImGui::Button("Over") || shortcut(ImGuiKey_F10)) {
					session.stepOver();
				}
				ImGui::SameLine();
				if (ImGui::Button("Out") || (shortcut(ImGuiKey_F11) && ImGui::GetIO().KeyShift)) {
					session.stepOut();
				}
				ImGui::SameLine();
				if (ImGui::Button("To cursor")) {
					session.runToCursor(suggestedPath(), s.editor.GetCursorPosition().mLine + 1);
				}
			}
			else if (ImGui::Button("Pause")) {
				session.pause();
			}
			ImGui::SameLine();
			if (ImGui::Button("Stop")) {
				session.requestStop();
			}
		}
	}
	if (ImGui::SmallButton("Breakpoint (F9)") || shortcut(ImGuiKey_F9)) {
		auto points = s.points;
		const int line = s.editor.GetCursorPosition().mLine + 1;
		if (!points.erase(line)) {
			points.insert(line);
		}
		s.editor.SetBreakpoints(points);
		syncBreakpoints();
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Clear all")) {
		s.editor.SetBreakpoints({});
		syncBreakpoints();
	}
	ImGui::SameLine();
	ImGui::TextDisabled("%zu  |  %s", s.points.size(),
		s.playing								  ? (mDocument.dirty() ? "Unsaved: breakpoints inactive" : "Play callbacks")
			: !s.hasRun							  ? "Standalone (no scene)"
			: paused							  ? "Paused"
			: running							  ? "Running"
			: status.state == DebugState::Error	  ? "Error"
			: status.state == DebugState::Stopped ? "Stopped"
												  : "Finished");

	if (!s.snapshot && !s.hasRun) {
		return;
	}
	const auto height = std::clamp(ImGui::GetContentRegionAvail().y * .36f, 70.f, 310.f);
	if (ImGui::BeginChild("Inspection", ImVec2(0.f, height), ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeY)) {
		if (s.snapshot) {
			ImGui::TextWrapped("%s", s.message.c_str());
		}
		if (s.hasRun) {
			const auto error = paused ? session.exception() : session.error();
			if (!error.empty()) {
				ImGui::TextWrapped("%s", error.c_str());
			}
		}
		if (ImGui::BeginTabBar("Debugger")) {
			if (s.snapshot && ImGui::BeginTabItem("Stack & variables")) {
				auto& snapshot = *s.snapshot;
				for (std::size_t i = 0; i < snapshot.stack.size(); ++i) {
					const auto& frame = snapshot.stack[i];
					ImGui::PushID(static_cast<int>(i));
					const auto label = frame.name + "  " + frame.location.source + ":" + std::to_string(frame.location.line);
					if (ImGui::Selectable(label.c_str(), s.frame == i)) {
						s.frame = i;
						if (frame.location.source.empty() || frame.location.source == suggestedPath()) {
							goToLine(s.editor, frame.location.line);
						}
					}
					ImGui::PopID();
				}
				if (s.frame < snapshot.stack.size()) {
					const auto& frame = snapshot.stack[s.frame];
					if (frame.self) {
						drawValue(*frame.self);
					}
					drawValues("Arguments", frame.arguments);
					drawValues("Locals", frame.locals);
					drawValues("Globals", snapshot.globalsFor(frame));
				}
				ImGui::EndTabItem();
			}
			if (s.snapshot && ImGui::BeginTabItem("Watch")) {
				ImGui::InputTextWithHint("##expr", "Expression in selected frame", &s.watch);
				if (!s.watch.empty()) {
					const auto result = evaluateDebugExpression(s.watch, *s.snapshot, s.frame);
					if (result.error.empty()) {
						drawValue(result.value);
					}
					else {
						ImGui::TextWrapped("%s", result.error.c_str());
					}
				}
				ImGui::EndTabItem();
			}
			if (s.hasRun && ImGui::BeginTabItem("Output")) {
				ImGui::TextUnformatted(session.output().c_str());
				ImGui::EndTabItem();
			}
			ImGui::EndTabBar();
		}
	}
	ImGui::EndChild();
#endif
}

void ScriptEditor::draw() {
	auto& s = *mState;
	drawDialogs();
	if (!s.visible) {
		return;
	}
	if (s.focus) {
		ImGui::SetNextWindowFocus();
		s.focus = false;
	}
	ImGui::SetNextWindowSize({ 820.f, 620.f }, ImGuiCond_FirstUseEver);
	bool openWindow = true;
	if (ImGui::Begin(windowTitle, &openWindow, mDocument.dirty() ? ImGuiWindowFlags_UnsavedDocument : 0)) {
		drawToolbar();
		if (!mStatus.empty()) {
			ImGui::TextWrapped("%s", mStatus.c_str());
		}
		if (mDocument.empty()) {
			ImGui::TextDisabled("Open a script or double-click a .ik or .lua file in the Asset Browser.");
		}
		else {
			if (!s.lua) {
				drawDebugger();
			}
			s.editor.SetReadOnly(s.playing || busy() || debugging() || mDocument.path().ends_with(".generated.ik"));
			const auto cursor = s.editor.GetCursorPosition();
			ImGui::TextDisabled("%s  |  Ln %d, Col %d", s.lua ? "Lua" : "IkigaiScript", cursor.mLine + 1, cursor.mColumn + 1);
			s.editor.Render("Source", ImVec2(0.f, std::max(100.f, ImGui::GetContentRegionAvail().y)), true);
			if (s.editor.IsTextChanged()) {
				// GetText includes a synthetic newline after the final row.
				auto text = s.editor.GetText();
				if (!text.empty() && text.back() == '\n') {
					text.pop_back();
				}
				// TextEditor owns character-level undo. Keep one working revision for document dialogs.
				mDocument.record(std::move(text), 1);
				mStatus.clear();
#if USE_IKIGAI_SCRIPT
				s.hasRun = false;
#endif
			}
#if USE_IKIGAI_SCRIPT
			if (!s.lua && s.points != s.editor.GetBreakpoints()) {
				syncBreakpoints();
			}
#endif
		}
	}
	ImGui::End();
	if (!openWindow) {
		requestReplace([this] {
#if USE_IKIGAI_SCRIPT
			mState->session.requestStop();
			SceneDebug::disarm();
#endif
			if (mDocument.dirty()) {
				mDocument = {};
			}
			mState->visible = false;
		});
	}
}
}
#endif
