#include "cheatRender.h"

#if USE_CHEATS
#include "imguiViewsModule/viewHost.h"
#include "misc/cpp/imgui_stdlib.h"
#include "windowModule/inputManager/inputManager.h"
#include "windowModule/window/window.h"
#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string_view>

namespace IKIGAI::CHEATS {
namespace {
	bool matches(std::string_view text, std::string_view search) {
		return search.empty() || std::search(text.begin(), text.end(), search.begin(), search.end(), [](unsigned char a, unsigned char b) {
			return std::tolower(a) == std::tolower(b);
		}) != text.end();
	}
}

CheatRender::CheatRender(SCENE_SYSTEM::SceneManager& scenes, INPUT_SYSTEM::InputManager& input, UI::ViewHost* views)
	: mRegistry(scenes)
	, mInput(input)
	, mViews(views) {
#if USE_JSON_VIEWS
	if (mViews) {
		mRegistry.registerHost(mViews->store);
	}
#endif
}

bool CheatRender::spineOpen() const {
	return mRegistry.spine.open;
}

void CheatRender::setOpen(bool open) {
	mOpen = open;
	mInput.setOverlayCapture(open);
	if (open) {
		mInput.window().setCursorVisible(true, false);
	}
}

void CheatRender::change(const Command& command, Value value) {
	try {
		mRegistry.set(command, value);
		mError.clear();
	} catch (const std::exception& error) {
		mError = error.what();
	}
}

void CheatRender::drawControl(const Command& command, State state, bool menu) {
	ImGui::PushID(command.id.c_str());
	ImGui::BeginDisabled(!state.enabled);
	const auto* title = command.title.c_str();
	switch (command.kind) {
	case Kind::Toggle: {
		auto checked = std::get<bool>(state.value);
		const auto* shortcut = command.shortcut == ImGuiKey_None ? nullptr : ImGui::GetKeyName(command.shortcut);
		if (menu ? ImGui::MenuItem(title, shortcut, &checked) : ImGui::Checkbox(title, &checked)) {
			change(command, checked);
		}
		if (!menu && shortcut) {
			ImGui::SameLine();
			ImGui::TextDisabled("%s", shortcut);
		}
		break;
	}
	case Kind::Strength: {
		float strength = std::get<float>(state.value);
		if (ImGui::SliderFloat(title, &strength, 0.f, 1.f, "%.2f", ImGuiSliderFlags_AlwaysClamp)) {
			change(command, strength);
		}
		break;
	}
	case Kind::Choice: {
		const int selected = std::get<int>(state.value);
		if (ImGui::BeginCombo(title, state.choices.at(selected).c_str())) {
			for (int index = 0; index < static_cast<int>(state.choices.size()); ++index) {
				ImGui::PushID(index);
				if (ImGui::Selectable(state.choices[index].c_str(), index == selected)) {
					change(command, index);
				}
				if (index == selected) {
					ImGui::SetItemDefaultFocus();
				}
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		break;
	}
	}
	ImGui::EndDisabled();
	ImGui::PopID();
}

void CheatRender::drawCategory(std::string_view category) {
	for (const auto& command : mRegistry.commands()) {
		if (command.category == category) {
			if (auto state = mRegistry.read(command)) {
				drawControl(command, std::move(*state), false);
			}
		}
	}
}

void CheatRender::drawMenu() {
	if (!ImGui::BeginMenu("Cheats")) {
		return;
	}
	if (ImGui::MenuItem("Cheat panel", "F2", mOpen)) {
		setOpen(!mOpen);
	}
	drawCommands(true);
	if (!mError.empty()) {
		ImGui::TextWrapped("%s", mError.c_str());
	}
	ImGui::EndMenu();
}

bool CheatRender::drawCommands(bool menu) {
	bool found = false;
	std::string_view previous;
	bool expanded = false;
	for (const auto& command : mRegistry.commands()) {
		if (!menu && !matches(command.category, mSearch) && !matches(command.title, mSearch) && !matches(command.id, mSearch)) {
			continue;
		}
		auto state = mRegistry.read(command);
		if (!state) {
			continue;
		}
		if (previous != command.category) {
			if (menu && expanded) {
				ImGui::EndMenu();
			}
			previous = command.category;
			expanded = menu ? ImGui::BeginMenu(command.category.c_str())
							: ImGui::CollapsingHeader(command.category.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
			found = true;
		}
		if (expanded) {
			drawControl(command, std::move(*state), menu);
		}
	}
	if (menu && expanded) {
		ImGui::EndMenu();
	}
	return found;
}

void CheatRender::drawPanel() {
	const auto& viewport = *ImGui::GetMainViewport();
	const auto size = viewport.WorkSize;
	ImGui::SetNextWindowSize({ std::min(420.f, size.x), std::min(490.f, size.y) }, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowPos(
		{ viewport.WorkPos.x + std::max(0.f, size.x - 440.f), viewport.WorkPos.y + std::clamp(size.y - 490.f, 0.f, 74.f) }, ImGuiCond_FirstUseEver);
	bool open = true;
	if (ImGui::Begin("Cheats   [F2]###ikigai-cheats", &open, ImGuiWindowFlags_NoCollapse)) {
		ImGui::SetNextItemWidth(-1.f);
		ImGui::InputTextWithHint("##search", "Search commands, categories and widgets", &mSearch);
		if (!mError.empty()) {
			ImGui::TextWrapped("%s", mError.c_str());
		}
		if (ImGui::BeginChild("Commands")) {
			ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * .5f);
			bool found = drawCommands(false);
			ImGui::PopItemWidth();
#if USE_JSON_VIEWS
			if (mViews && mRegistry.scene()) {
				bool scripts = false;
				for (auto& [path, entry] : mViews->store.windows) {
					if (!entry.instance || entry.unavailable || !entry.instance->definition.cheatPanel) {
						continue;
					}
					const auto& definition = entry.instance->definition;
					if (!matches(definition.title, mSearch) && !matches(definition.id, mSearch) && !matches("Scripts", mSearch)) {
						continue;
					}
					if (!scripts) {
						ImGui::SeparatorText("Scripts");
						scripts = true;
						found = true;
					}
					ImGui::PushID(definition.id.c_str());
					ImGui::SetNextItemOpen(entry.instance->open, ImGuiCond_Always);
					entry.instance->open = ImGui::CollapsingHeader(definition.title.c_str());
					if (entry.instance->open) {
						// A failed draw can restore the previous instance. Do not keep node references.
						mViews->drawContents(path);
					}
					if (!entry.error.empty()) {
						ImGui::TextWrapped("%s", entry.error.c_str());
					}
					ImGui::PopID();
				}
			}
#endif
			if (!found) {
				ImGui::TextWrapped("%s", mSearch.empty() ? "No cheats available for this scene." : "No matching commands or widgets.");
			}
		}
		ImGui::EndChild();
	}
	ImGui::End();
	if (!open) {
		setOpen(false);
	}
}

void CheatRender::draw() {
	const auto& io = ImGui::GetIO();
	const bool focus = mInput.hasWindowFocus() && !io.AppFocusLost;
	const bool plain = focus && !io.KeyCtrl && !io.KeyShift && !io.KeyAlt && !io.KeySuper;
	if (plain && ImGui::IsKeyPressed(ImGuiKey_F2, false) && (mOpen || !io.WantTextInput)) {
		setOpen(!mOpen);
	}
	else if (mOpen && focus && !io.WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)
		&& ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
		setOpen(false);
	}
	else if (plain && !io.WantTextInput && !ImGui::IsAnyItemActive() && (mOpen || !mInput.getUiCapture().keyboard)) {
		for (const auto& command : mRegistry.commands()) {
			if (command.shortcut == ImGuiKey_None || !ImGui::IsKeyPressed(command.shortcut, false)) {
				continue;
			}
			if (auto state = mRegistry.read(command); state && state->enabled) {
				change(command, !std::get<bool>(state->value));
			}
		}
	}
	if (mOpen) {
		drawPanel();
	}
	if (auto* scene = mRegistry.scene(); scene && mRegistry.spine.open) {
		mRegistry.spine.draw(*scene);
	}
}
}
#endif
