#include "shaderDocuments.h"

#ifdef USE_EDITOR
#include "editorTheme.h"
#include "imguiHelper/TextEditor.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "shaderCompiler.h"
#include "utilsModule/stringUtils.h"
#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	using Position = TextEditor::Coordinates;

	bool isSourceText(std::string_view bytes) {
		// TextEditor advances by UTF-8 sequence length while coloring the source.
		for (const char* next = bytes.data(); next < bytes.data() + bytes.size();) {
			unsigned codepoint = 0;
			const int size = ImTextCharFromUtf8(&codepoint, next, bytes.data() + bytes.size());
			if (size <= 0 || codepoint == 0 || (codepoint == IM_UNICODE_CODEPOINT_INVALID && std::string_view(next, size) != "\xef\xbf\xbd")) {
				return false;
			}
			next += size;
		}
		return true;
	}

	// TextEditor counts display columns. GLSL search and replacement use UTF-8 byte offsets.
	void advance(Position& position, char byte, int tabSize) {
		if (byte == '\n') {
			++position.mLine;
			position.mColumn = 0;
		}
		else if (byte == '\t') {
			position.mColumn += tabSize - position.mColumn % tabSize;
		}
		else if ((byte & 0xc0) != 0x80) {
			++position.mColumn;
		}
	}

	Position positionAt(std::string_view source, size_t offset, int tabSize) {
		Position position;
		for (const char byte : source.substr(0, offset)) {
			advance(position, byte, tabSize);
		}
		return position;
	}

	size_t offsetAt(std::string_view source, Position target, int tabSize) {
		Position position;
		size_t offset = 0;
		for (const char byte : source) {
			if (position >= target && (byte & 0xc0) != 0x80) {
				break;
			}
			advance(position, byte, tabSize);
			++offset;
		}
		return offset;
	}
}

struct ShaderDocuments::Tab final : ResourceEditor {
	explicit Tab(ShaderDocuments& owner, const std::string& path)
		: documents(owner) {
		editor.SetLanguageDefinition(TextEditor::LanguageDefinition::GLSL());
		editor.SetShowWhitespaces(false);
		ApplyTextEditorTheme(editor);
		load(path);
	}

	const std::string& text() const {
		return mDocument.current().get_ref<const std::string&>();
	}

	void load(const std::string& path) {
		auto bytes = ResourceDocument::read(path);
		if (bytes.starts_with("\x03\x02\x23\x07") || !isSourceText(bytes)) {
			throw std::runtime_error("Expected UTF-8 shader source: " + path);
		}
		auto source = UTILS::NormalizeTextInput(bytes);
		bom = bytes.starts_with("\xef\xbb\xbf");
		crlf = bytes.find("\r\n") != std::string::npos;
		mDocument.reset(path, std::move(source), std::move(bytes));
		editor.SetText(text());
		goToLine(1);
		mStatus.clear();
	}

	void setSelection(Position start, Position end) {
		editor.SetSelection(start, end);
		// Repeated jumps must scroll back even if the caret stayed at the same position.
		if (editor.GetCursorPosition() == end) {
			editor.SetCursorPosition({ 0, end.mColumn == 0 ? 1 : 0 });
		}
		editor.SetCursorPosition(end);
		editor.SetCursorPosition(editor.GetCursorPosition());
	}

	void goToLine(int line) {
		const Position position(std::clamp(line, 1, editor.GetTotalLines()) - 1, 0);
		setSelection(position, position);
	}

	void save(const std::string& path, SaveMode) override {
		mDocument.verifySource();
		std::string bytes = bom ? "\xef\xbb\xbf" : "";
		for (const char byte : text()) {
			if (crlf && byte == '\n') {
				bytes += '\r';
			}
			bytes += byte;
		}
		if (documents.beforeSave) {
			documents.beforeSave(path, bytes);
		}
		mDocument.writeExact(path, std::move(bytes), text());
	}

	std::string suggestedPath() const override {
		return mDocument.path();
	}

	void saved() override {
		documents.mOutOfSync.insert(mDocument.path());
	}

	void restored() override {
		const auto cursor = editor.GetCursorPosition();
		editor.SetText(text());
		const Position position(std::min(cursor.mLine, editor.GetTotalLines() - 1), cursor.mColumn);
		setSelection(position, position);
		mStatus.clear();
	}

	void select(size_t offset, size_t length) {
		const auto start = positionAt(text(), offset, editor.GetTabSize());
		const auto end = positionAt(text(), offset + length, editor.GetTabSize());
		setSelection(start, end);
	}

	void find(bool previous = false) {
		if (query.empty()) {
			return;
		}
		const auto cursor = offsetAt(text(), editor.GetCursorPosition(), editor.GetTabSize());
		size_t match = std::string::npos;
		if (previous) {
			const size_t selected = editor.GetSelectedText() == query ? query.size() : 0;
			if (cursor > selected) {
				match = text().rfind(query, cursor - selected - 1);
			}
			if (match == std::string::npos) {
				match = text().rfind(query);
			}
		}
		else {
			match = text().find(query, cursor);
			if (match == std::string::npos) {
				match = text().find(query);
			}
		}
		if (match == std::string::npos) {
			mStatus = "No matches.";
			return;
		}
		select(match, query.size());
		mStatus.clear();
	}

	void replace(bool all) {
		if (query.empty()) {
			return;
		}
		const auto cursor = offsetAt(text(), editor.GetCursorPosition(), editor.GetTabSize());
		if (!all && (editor.GetSelectedText() != query || cursor < query.size() || text().compare(cursor - query.size(), query.size(), query) != 0)) {
			find();
			return;
		}
		auto result = text();
		size_t offset = all ? result.find(query) : cursor - query.size();
		if (offset == std::string::npos) {
			mStatus = "No matches.";
			return;
		}
		size_t count = 0;
		do {
			result.replace(offset, query.size(), replacement);
			offset += replacement.size();
			++count;
			if (!all) {
				break;
			}
			offset = result.find(query, offset);
		} while (offset != std::string::npos);
		mDocument.record(std::move(result));
		editor.SetText(text());
		select(all ? 0 : offset, 0);
		mStatus = "Replaced " + std::to_string(count) + (count == 1 ? " match." : " matches.");
	}

	void drawFind(bool focus) {
		if (focus) {
			ImGui::SetKeyboardFocusHere();
		}
		const float available = ImGui::GetContentRegionAvail().x;
		const float inputWidth = std::max(80.f, available - 13.f * ImGui::GetFontSize());
		const bool compact = inputWidth < 100.f;
		ImGui::SetNextItemWidth(compact ? available : inputWidth);
		if (ImGui::InputTextWithHint("##find", "Find (case sensitive)", &query, ImGuiInputTextFlags_EnterReturnsTrue)) {
			find(ImGui::GetIO().KeyShift);
		}
		if (!compact) {
			ImGui::SameLine();
		}
		ImGui::BeginDisabled(query.empty());
		if (ImGui::Button("Previous")) {
			find(true);
		}
		ImGui::SameLine();
		if (ImGui::Button("Next")) {
			find();
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::Button("Close##find")) {
			searchVisible = false;
		}
		ImGui::SetNextItemWidth(compact ? available : inputWidth);
		ImGui::InputTextWithHint("##replace", "Replace with", &replacement);
		if (!compact) {
			ImGui::SameLine();
		}
		ImGui::BeginDisabled(query.empty());
		if (ImGui::Button("Replace")) {
			replace(false);
		}
		ImGui::SameLine();
		if (ImGui::Button("Replace all")) {
			replace(true);
		}
		ImGui::EndDisabled();
	}

	void draw() {
		const auto& io = ImGui::GetIO();
		const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !io.AppFocusLost;
		const bool shortcut = focused && (io.ConfigMacOSXBehaviors ? io.KeySuper : io.KeyCtrl) && !io.KeyAlt;
		const bool alternateUndo = focused && io.KeyAlt && !io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Backspace);
		const bool historyKey = alternateUndo || (shortcut && (ImGui::IsKeyPressed(ImGuiKey_Z) || ImGui::IsKeyPressed(ImGuiKey_Y)));
		const bool locked = documents.busy();
		ImGui::BeginDisabled(locked);
		if (ImGui::Button("Save") || (!locked && shortcut && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false))) {
			dispatch(ResourceAction::Save);
		}
		ImGui::SameLine();
		if (ImGui::Button("Reload")) {
			requestReplace([this] { load(mDocument.path()); });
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
		ImGui::SameLine();
		const bool focusSearch = ImGui::Button("Find / Replace")
			|| (!locked && shortcut && (ImGui::IsKeyPressed(ImGuiKey_F, false) || ImGui::IsKeyPressed(ImGuiKey_H, false)));
		ImGui::SetItemTooltip("Ctrl+F / Ctrl+H  |  F3 next  |  Shift+F3 previous");
		if (focusSearch) {
			searchVisible = true;
			const auto selected = editor.GetSelectedText();
			if (!selected.empty() && selected.find('\n') == std::string::npos) {
				query = selected;
			}
		}
		if (!locked && focused && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_F3, false)) {
			find(io.KeyShift);
		}
		if (searchVisible) {
			drawFind(focusSearch);
		}
		ImGui::EndDisabled();
		if (historyKey && !documents.mHandledHistoryKey && !ImGui::IsAnyItemActive()) {
			dispatch(ImGui::IsKeyPressed(ImGuiKey_Y) || io.KeyShift ? ResourceAction::Redo : ResourceAction::Undo);
		}
		const auto cursor = editor.GetCursorPosition();
		ImGui::TextDisabled("Ln %d, Col %d  |  %s", cursor.mLine + 1, cursor.mColumn + 1, mDocument.path().c_str());
		if (!mStatus.empty()) {
			ImGui::TextWrapped("%s", mStatus.c_str());
		}
		// ResourceDocument owns undo, including programmatic replacements. TextEditor also handles Ctrl+Z/Y internally.
		editor.SetHandleKeyboardInputs(!historyKey);
		editor.SetReadOnly(documents.busy());
		editor.Render("Source", ImVec2(0.f, std::max(1.f, ImGui::GetContentRegionAvail().y)), true);
		if (editor.IsTextChanged()) {
			auto source = editor.GetText();
			// GetText appends an artificial newline after the last row.
			if (!source.empty() && source.back() == '\n') {
				source.pop_back();
			}
			mDocument.record(std::move(source));
			mStatus.clear();
		}
	}

	ShaderDocuments& documents;
	TextEditor editor {};
	std::string query {};
	std::string replacement {};
	bool searchVisible = false;
	bool bom = false;
	bool crlf = false;
	bool remove = false;
};

ShaderDocuments::ShaderDocuments()
	: mTabs {} { }
ShaderDocuments::~ShaderDocuments() = default;

void ShaderDocuments::open(std::string path, int line) {
	path = RESOURCES::FileSystem::normalizePath(std::move(path));
	if (!IsShaderSource(UTILS::ToLower(std::filesystem::path(path).extension().string())) && !path.ends_with(".inc")) {
		throw std::runtime_error("Expected a GLSL source or include: " + path);
	}
	if (busy()) {
		throw std::runtime_error("Finish the current shader operation first.");
	}
	const auto existing = std::ranges::find_if(mTabs, [&](const auto& tab) { return tab->document().path() == path; });
	if (existing == mTabs.end()) {
		mTabs.push_back(std::make_unique<Tab>(*this, path));
		mActive = mTabs.back().get();
	}
	else {
		mActive = existing->get();
	}
	mSelectActive = true;
	if (line > 0) {
		mActive->goToLine(line);
	}
}

std::string ShaderDocuments::activePath() const {
	return mActive ? mActive->document().path() : std::string {};
}

std::unordered_map<std::string, std::string> ShaderDocuments::buffers() const {
	std::unordered_map<std::string, std::string> result;
	for (const auto& tab : mTabs) {
		result.emplace(tab->document().path(), tab->text());
	}
	return result;
}

std::vector<std::string> ShaderDocuments::changedSources() const {
	std::vector<std::string> result(mOutOfSync.begin(), mOutOfSync.end());
	for (const auto& tab : mTabs) {
		if (tab->document().dirty() && !mOutOfSync.contains(tab->document().path())) {
			result.push_back(tab->document().path());
		}
	}
	return result;
}

void ShaderDocuments::applied(const std::unordered_set<std::string>& sources) {
	for (const auto& path : sources) {
		mOutOfSync.erase(path);
	}
	for (const auto& tab : mTabs) {
		const auto& document = tab->document();
		if (document.dirty() && sources.contains(document.path())) {
			mOutOfSync.insert(document.path());
		}
	}
}

bool ShaderDocuments::dirty() const {
	return std::ranges::any_of(mTabs, [](const auto& tab) { return tab->document().dirty(); });
}

bool ShaderDocuments::busy() const {
	return mContinueClose || std::ranges::any_of(mTabs, [](const auto& tab) { return tab->busy() || tab->remove; });
}

void ShaderDocuments::dispatch(ResourceAction action) {
	if (!mActive || busy() || action == ResourceAction::SaveAs) {
		return;
	}
	mHandledHistoryKey = action == ResourceAction::Undo || action == ResourceAction::Redo;
	mActive->dispatch(action);
}

void ShaderDocuments::draw() {
	if (mTabs.empty()) {
		ImGui::TextDisabled("Open a GLSL source from the Asset Browser.");
	}
	else if (ImGui::BeginTabBar("Shader sources", ImGuiTabBarFlags_FittingPolicyScroll | ImGuiTabBarFlags_TabListPopupButton)) {
		for (const auto& tab : mTabs) {
			const auto& path = tab->document().path();
			const auto label = path.substr(path.find_last_of('/') + 1) + "###" + path;
			ImGuiTabItemFlags flags = tab->document().dirty() ? ImGuiTabItemFlags_UnsavedDocument : ImGuiTabItemFlags_NoAssumedClosure;
			if (mSelectActive && tab.get() == mActive) {
				flags |= ImGuiTabItemFlags_SetSelected;
			}
			bool open = true;
			const bool visible = ImGui::BeginTabItem(label.c_str(), &open, flags);
			if (ImGui::IsItemHovered()) {
				ImGui::SetTooltip("%s", path.c_str());
			}
			if (visible) {
				if (!mSelectActive || tab.get() == mActive) {
					mActive = tab.get();
					mSelectActive = false;
					tab->draw();
				}
				ImGui::EndTabItem();
			}
			if (!open && !busy()) {
				tab->requestReplace([target = tab.get()] { target->remove = true; });
			}
		}
		ImGui::EndTabBar();
	}
	mHandledHistoryKey = false;
}

void ShaderDocuments::requestClose(std::function<void()> action) {
	for (const auto& tab : mTabs) {
		if (tab->document().dirty() || tab->document().saving()) {
			tab->requestReplace([this, target = tab.get(), next = std::move(action)]() mutable {
				target->remove = true;
				mContinueClose = std::move(next);
			});
			return;
		}
	}
	action();
}

void ShaderDocuments::poll() {
	for (const auto& tab : mTabs) {
		tab->drawDialogs();
		if (tab->remove && tab.get() == mActive) {
			mActive = nullptr;
			mSelectActive = false;
		}
	}
	std::erase_if(mTabs, [](const auto& tab) { return tab->remove; });
	if (!mActive && !mTabs.empty()) {
		mActive = mTabs.back().get();
		mSelectActive = true;
	}
	if (auto next = std::exchange(mContinueClose, {})) {
		requestClose(std::move(next));
	}
}
}
#endif
