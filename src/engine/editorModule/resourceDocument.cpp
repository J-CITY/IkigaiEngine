#include "resourceDocument.h"

#ifdef USE_EDITOR
#include "imgui.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include <chrono>
#include <stdexcept>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	auto& files() {
		return RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
	}
}
std::string ResourceDocument::read(const std::string& path) {
	auto file = files().getLiveFile(path);
	if (!file || !file->isValid()) {
		throw std::runtime_error("Cannot read " + path);
	}
	return file->readStr();
}
void ResourceDocument::reset(std::string path, Json initial, std::optional<std::string> source) {
	if (saving()) {
		throw std::logic_error("Wait for the current save");
	}
	mHistory = { initial };
	mIndex = 0;
	mSaved = std::move(initial);
	mSource = std::move(source);
	mPath = std::move(path);
	endGesture();
}
bool ResourceDocument::empty() const {
	return mHistory.empty();
}
const ResourceDocument::Json& ResourceDocument::current() const {
	return mHistory.at(mIndex);
}
const std::string& ResourceDocument::path() const {
	return mPath;
}
bool ResourceDocument::dirty() const {
	return !empty() && (!mSource || current() != mSaved);
}
bool ResourceDocument::saving() const {
	return mWrite.has_value();
}
bool ResourceDocument::canUndo() const {
	return !saving() && mIndex > 0;
}
bool ResourceDocument::canRedo() const {
	return !saving() && mIndex + 1 < mHistory.size();
}
void ResourceDocument::endGesture() {
	mGesture = 0;
}
void ResourceDocument::record(Json next, unsigned gesture) {
	if (saving() || empty() || current() == next) {
		return;
	}
	if (gesture && gesture == mGesture) {
		mHistory[mIndex] = std::move(next);
		return;
	}
	mHistory.resize(mIndex + 1);
	mHistory.push_back(std::move(next));
	if (mHistory.size() > 128) {
		mHistory.erase(mHistory.begin());
	}
	mIndex = mHistory.size() - 1;
	mGesture = gesture;
}
bool ResourceDocument::undo() {
	if (!canUndo()) {
		return false;
	}
	endGesture();
	--mIndex;
	return true;
}
bool ResourceDocument::redo() {
	if (!canRedo()) {
		return false;
	}
	endGesture();
	++mIndex;
	return true;
}
void ResourceDocument::verifySource() const {
	if (mSource && read(mPath) != *mSource) {
		throw std::runtime_error("File changed on disk. Reload or save to a new path.");
	}
}
void ResourceDocument::write(std::string target, std::string bytes, Json snapshot) {
	bytes.push_back('\n');
	writeExact(std::move(target), std::move(bytes), std::move(snapshot));
}
void ResourceDocument::writeExact(std::string target, std::string bytes, Json snapshot) {
	if (saving() || empty()) {
		throw std::logic_error("No editable document");
	}
	target = RESOURCES::FileSystem::normalizePath(target);
	if (target == mPath && mSource) {
		verifySource();
	}
	else if (files().isFileExist(target)) {
		throw std::runtime_error("File exists. Choose a new path.");
	}
	endGesture();
	// Keep the exact bytes written, including the final newline, for the next conflict check.
	auto completion = files().writeAtomic(target, { reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size() });
	mWrite.emplace(Write { std::move(target), std::move(bytes), std::move(snapshot), std::move(completion) });
}
bool ResourceDocument::finishWrite() {
	if (!mWrite || mWrite->completion.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
		return false;
	}
	auto pending = std::move(*mWrite);
	mWrite.reset();
	pending.completion.get();
	// Changing the backing asset also changes the baseline for inheritance.
	if (pending.path != mPath) {
		reset(std::move(pending.path), std::move(pending.snapshot), std::move(pending.bytes));
	}
	else {
		mSource = std::move(pending.bytes);
		mSaved = std::move(pending.snapshot);
	}
	return true;
}

std::optional<ResourceAction> resourceShortcut() {
	const auto& io = ImGui::GetIO();
	if (!io.KeyCtrl || io.KeyAlt || io.KeySuper || io.WantTextInput || io.AppFocusLost || ImGui::IsAnyItemActive()
		|| ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
		return {};
	}
	if (ImGui::IsKeyPressed(ImGuiKey_S, false)) {
		return io.KeyShift ? ResourceAction::SaveAs : ResourceAction::Save;
	}
	if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
		return io.KeyShift ? ResourceAction::Redo : ResourceAction::Undo;
	}
	if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
		return ResourceAction::Redo;
	}
	return {};
}
bool resourceWindowFocused(const char* title) {
	const auto* window = ImGui::GetCurrentContext()->NavWindow;
	return window && window->RootWindow->ID == ImHashStr(title);
}

const ResourceDocument& ResourceEditor::document() const {
	return mDocument;
}
const std::string& ResourceEditor::status() const {
	return mStatus;
}
bool ResourceEditor::busy() const {
	return mDocument.saving() || mPending || mSaveDialog.has_value();
}
void ResourceEditor::run(const std::function<void()>& action) {
	try {
		action();
	} catch (const std::exception& error) {
		mStatus = error.what();
	}
}
void ResourceEditor::saveAs(SaveMode mode, std::string initialPath) {
	if (mDocument.saving() || mDocument.empty()) {
		return;
	}
	mTarget = std::move(initialPath);
	mSaveDialog = mode;
}
void ResourceEditor::saveCurrent() {
	if (mDocument.path().empty()) {
		saveAs(SaveMode::Copy, suggestedPath());
	}
	else {
		save(mDocument.path(), SaveMode::Save);
	}
}
void ResourceEditor::dispatch(ResourceAction action) {
	if (busy() || mDocument.empty()) {
		return;
	}
	run([&] {
		switch (action) {
		case ResourceAction::Undo:
			if (mDocument.undo()) {
				restored();
			}
			break;
		case ResourceAction::Redo:
			if (mDocument.redo()) {
				restored();
			}
			break;
		case ResourceAction::Save:
			saveCurrent();
			break;
		case ResourceAction::SaveAs:
			saveAs(SaveMode::Copy, suggestedPath());
			break;
		}
	});
}
void ResourceEditor::requestReplace(std::function<void()> action) {
	if (mPending || mSaveDialog) {
		return;
	}
	if (mDocument.dirty() || mDocument.saving()) {
		mPending = std::move(action);
		mContinueAfterSave = mDocument.saving();
	}
	else {
		run(action);
	}
}
void ResourceEditor::proceed() {
	auto action = std::exchange(mPending, {});
	if (action) {
		run(action);
	}
}
void ResourceEditor::poll() {
	bool written = false;
	try {
		if (!mDocument.finishWrite()) {
			return;
		}
		written = true;
		mStatus = "Saved " + mDocument.path();
		saved();
		if (std::exchange(mContinueAfterSave, false)) {
			proceed();
		}
	} catch (const std::exception& error) {
		mStatus = written ? "Saved " + mDocument.path() + ", but failed to update the editor or scene. " + error.what() : error.what();
		mContinueAfterSave = false;
		if (!mDocument.dirty()) {
			mPending = {};
		}
	}
}
void ResourceEditor::drawDialogs() {
	poll();
	if ((!mPending && !mSaveDialog) || mDocument.saving()) {
		return;
	}
	ImGui::PushID(this);
	constexpr auto popup = "Resource document";
	if (!ImGui::IsPopupOpen(popup)) {
		ImGui::OpenPopup(popup);
	}
	if (ImGui::BeginPopupModal(popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		const bool pathDialog = mSaveDialog.has_value();
		if (pathDialog) {
			ImGui::TextUnformatted(*mSaveDialog == SaveMode::Child ? "Create child asset" : "Save as new asset");
			ImGui::SetNextItemWidth(420.f);
			ImGui::InputText("VFS path", &mTarget);
		}
		else {
			ImGui::TextWrapped("Save changes to %s?", mDocument.path().empty() ? "untitled asset" : mDocument.path().c_str());
		}
		ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 460.f);
		ImGui::TextUnformatted(mStatus.c_str());
		ImGui::PopTextWrapPos();
		if (ImGui::Button("Save")) {
			run([&] {
				if (pathDialog) {
					save(mTarget, *mSaveDialog);
					mSaveDialog.reset();
				}
				else {
					saveCurrent();
				}
				mContinueAfterSave = bool(mPending);
				if (mDocument.saving()) {
					ImGui::CloseCurrentPopup();
				}
			});
		}
		if (!pathDialog) {
			ImGui::SameLine();
			if (ImGui::Button("Discard")) {
				ImGui::CloseCurrentPopup();
				proceed();
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
			mPending = {};
			mContinueAfterSave = false;
			mSaveDialog.reset();
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
	ImGui::PopID();
}
}
#endif
