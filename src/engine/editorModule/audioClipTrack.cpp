#include "audioClipTrack.h"

#ifdef USE_EDITOR
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/fileSystem/fileSystem.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace IKIGAI::EDITOR {
namespace {
	using Clip = ANIMATION::AudioClipDescriptor;

	std::string_view filename(std::string_view path) {
		return path.substr(path.find_last_of("/\\") + 1);
	}

	bool normalizeSound(std::string& path) {
		try {
			path = RESOURCES::FileSystem::normalizePath(path);
		} catch (const std::exception&) {
			return false;
		}
		const auto name = filename(path);
		return name.ends_with(".sound") && name != ".sound";
	}
}

AudioClipEdit AudioClipTrack::draw(std::vector<Clip>& clips, int frameCount, int& currentFrame) {
	AudioClipEdit edit;
	if (frameCount <= 0) {
		return edit;
	}
	ImGui::PushID(this);
	ImGui::SeparatorText("Audio Clips");
	const float unit = ImGui::GetFrameHeight();
	const float width = std::max(1.f, ImGui::GetContentRegionAvail().x);
	const auto origin = ImGui::GetCursorScreenPos();
	const auto xAt = [&](int frame) { return origin.x + width * (float(frame) / frameCount); };
	const float bottom = origin.y + unit;
	auto* draw = ImGui::GetWindowDrawList();
	if (!clips.empty()) {
		ImGui::InvisibleButton("##row", { width, unit });
		if (ImGui::IsItemActive()) {
			const double frame = (ImGui::GetMousePos().x - origin.x) * double(frameCount) / width;
			currentFrame = static_cast<int>(std::clamp(frame, 0., double(frameCount - 1)));
			edit.seek = true;
		}
		draw->AddRectFilled(origin, { origin.x + width, bottom }, ImGui::GetColorU32(ImGuiCol_ChildBg));
	}

	// The descriptor preserves source order, so find both neighbours while drawing.
	int lower = 0;
	int upper = frameCount;
	auto selected = clips.end();
	for (auto it = clips.begin(); it != clips.end(); ++it) {
		if (it->endFrame <= currentFrame) {
			lower = std::max(lower, it->endFrame);
		}
		else if (it->startFrame > currentFrame) {
			upper = std::min(upper, it->startFrame);
		}
		else {
			selected = it;
		}
		const ImVec2 start { xAt(it->startFrame), origin.y };
		const ImVec2 end { xAt(it->endFrame), bottom };
		constexpr ImU32 accent = IM_COL32(255, 201, 126, 255);
		draw->AddRectFilled(start, end, ImGui::GetColorU32(accent, selected == it ? .32f : .18f));
		draw->AddLine(start, { start.x, bottom }, ImGui::GetColorU32(accent), 2.f);
		if (end.x - start.x > 10.f) {
			const auto label = filename(it->soundPath);
			draw->PushClipRect(start, end, true);
			draw->AddText({ start.x + 5.f, origin.y + ImGui::GetStyle().FramePadding.y }, ImGui::GetColorU32(ImGuiCol_Text), label.data(),
				label.data() + label.size());
			draw->PopClipRect();
		}
		if (ImGui::IsItemHovered() && ImGui::GetMousePos().x >= start.x && ImGui::GetMousePos().x < end.x) {
			ImGui::SetTooltip("%s\nFrames %d to %d  |  Volume %.2f", it->soundPath.c_str(), it->startFrame, it->endFrame - 1, it->volume);
		}
	}
	if (!clips.empty()) {
		draw->AddLine({ xAt(currentFrame), origin.y }, { xAt(currentFrame), bottom }, ImGui::GetColorU32(ImGuiCol_Text), 2.f);
	}

	const bool hasClip = selected != clips.end();
	const int startFrame = hasClip ? selected->startFrame : -1;
	if (mSelectedStart != startFrame) {
		mSelectedStart = startFrame;
		mPath = hasClip ? selected->soundPath : "";
		mInvalidPath = false;
	}
	ImGui::PushID(hasClip ? static_cast<int>(selected - clips.begin()) : -1);
	if (hasClip) {
		auto boundary = [&](const char* label, const char* format, int& value, int min, int max) {
			ImGui::BeginDisabled(min >= max);
			ImGui::SetNextItemWidth(5.f * unit);
			if (ImGui::DragInt(label, &value, 1.f, min, max, format, ImGuiSliderFlags_AlwaysClamp)) {
				currentFrame = std::clamp(currentFrame, selected->startFrame, selected->endFrame - 1);
				edit.changed = true;
			}
			edit.seek |= ImGui::IsItemActivated();
			ImGui::EndDisabled();
		};
		boundary("##start", "Start %d", selected->startFrame, lower, selected->endFrame - 1);
		if (width >= 11.f * unit) {
			ImGui::SameLine();
		}
		boundary("##end", "End %d", selected->endFrame, selected->startFrame + 1, upper);
		ImGui::SetItemTooltip("First frame after the clip. Ctrl+click to enter a frame.");
		if (width >= 16.f * unit) {
			ImGui::SameLine();
		}
		ImGui::SetNextItemWidth(5.f * unit);
		float volume = selected->volume;
		if (ImGui::DragFloat("##volume", &volume, 0.01f, 0.f, 0.f, "Vol %.2f") && std::isfinite(volume)) {
			selected->volume = std::max(volume, 0.f);
			edit.volumeChanged = selected - clips.begin();
		}
		ImGui::SetItemTooltip("Volume multiplier. 1.0 keeps the original level.");
		if (width > 30.f * unit) {
			ImGui::SameLine();
		}
	}

	ImGui::SetNextItemWidth(std::max(unit, ImGui::GetContentRegionAvail().x - 4.f * unit));
	const bool submit = ImGui::InputTextWithHint("##path", "/sounds/clip.sound", &mPath, ImGuiInputTextFlags_EnterReturnsTrue);
	edit.seek |= ImGui::IsItemActivated();
	if (hasClip && !submit && ImGui::IsItemDeactivated()) {
		mPath = selected->soundPath;
		mInvalidPath = false;
	}
	ImGui::SetItemTooltip("Press Enter to apply a preloaded .sound (Type = SOUND). New clips start at the playhead.");
	ImGui::SameLine();
	ImGui::BeginDisabled(!hasClip && mPath.empty());
	const bool action = ImGui::Button(hasClip ? "Remove" : "Add clip");
	ImGui::EndDisabled();
	if (action && hasClip) {
		clips.erase(selected);
		mInvalidPath = false;
		edit.changed = true;
	}
	else if (submit || action) {
		mInvalidPath = !normalizeSound(mPath);
		if (!mInvalidPath && hasClip) {
			edit.changed |= selected->soundPath != mPath;
			selected->soundPath = mPath;
		}
		else if (!mInvalidPath) {
			clips.push_back({ currentFrame, upper, mPath });
			edit.changed = true;
		}
	}
	if (mInvalidPath) {
		ImGui::TextColored({ 1.f, 0.55f, 0.45f, 1.f }, "Expected a VFS path ending in .sound");
	}
	ImGui::PopID();
	ImGui::PopID();
	return edit;
}
}
#endif
