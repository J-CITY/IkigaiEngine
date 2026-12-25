#include "skeletalClipTrack.h"

#ifdef USE_EDITOR
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/fileSystem/fileSystem.h"

#include <algorithm>
#include <string_view>

namespace IKIGAI::EDITOR {
namespace {
	using Clip = ANIMATION::SkeletalClipDescriptor;

	std::string_view filename(std::string_view path) {
		return path.substr(path.find_last_of("/\\") + 1);
	}

	bool validPath(std::string_view path) {
		const auto name = filename(path);
		return name.ends_with(".animation") && name != ".animation";
	}

	bool drawRow(std::span<Clip* const> clips, const SkeletalChoice& actor, int frameCount, int& frame, bool selected, bool missing, bool single) {
		const std::string label = actor.name + "  #" + std::to_string(actor.objectId);
		if (single) {
			ImGui::SeparatorText(("Skeletal Clips    /    " + label).c_str());
		}
		else {
			ImGui::TextUnformatted(label.c_str());
		}
		const bool clicked = ImGui::IsItemClicked();
		const float height = ImGui::GetFrameHeight();
		const float width = std::max(1.f, ImGui::GetContentRegionAvail().x);
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		// Use the same time axis as Camera Cuts, including its first and last pixels.
		const float left = origin.x;
		const float right = origin.x + width;
		const float bottom = origin.y + height;
		const auto xAt = [&](int key) { return left + (right - left) * (float(key) / frameCount); };
		ImGui::InvisibleButton("##row", { width, height });
		const auto mouse = ImGui::GetMousePos();
		const bool active = ImGui::IsItemActive();
		const int underMouse = static_cast<int>(std::clamp((mouse.x - left) * double(frameCount) / (right - left), 0., double(frameCount - 1)));
		if (active) {
			frame = underMouse;
		}

		auto* draw = ImGui::GetWindowDrawList();
		draw->AddRectFilled(origin, { right, bottom }, ImGui::GetColorU32(ImGuiCol_ChildBg));
		const float y = origin.y + ImGui::GetStyle().FramePadding.y;
		const Clip* hovered = nullptr;
		int hoveredBlend = 0;
		const Clip* previous = nullptr;
		for (const auto* item : clips) {
			const auto& clip = *item;
			const float start = xAt(clip.startFrame);
			const float end = xAt(clip.endFrame);
			const bool playing = (selected || active) && frame >= clip.startFrame && frame < clip.endFrame;
			const ImU32 accent = missing ? IM_COL32(246, 106, 101, 255) : playing ? IM_COL32(93, 207, 175, 255) : IM_COL32(133, 220, 225, 255);
			draw->AddRectFilled({ start, origin.y }, { end, bottom }, ImGui::GetColorU32(accent, playing ? .32f : .18f));
			draw->AddLine({ start, origin.y }, { start, bottom }, ImGui::GetColorU32(accent), 2.f);
			const int blendFrames = previous ? std::max(0, previous->endFrame - clip.startFrame) : 0;
			const float labelStart = xAt(clip.startFrame + blendFrames);
			if (blendFrames > 0) {
				const ImVec2 topLeft { start, origin.y };
				const ImVec2 bottomRight { labelStart, bottom };
				draw->AddRectFilled(topLeft, bottomRight, ImGui::GetColorU32(ImGuiCol_FrameBg));
				draw->AddLine(topLeft, bottomRight, ImGui::GetColorU32(IM_COL32(221, 160, 90, 255)), 1.5f);
				draw->AddLine({ start, bottom }, { labelStart, origin.y }, ImGui::GetColorU32(IM_COL32(255, 222, 155, 255)), 1.5f);
			}
			if (end - labelStart > 10.f) {
				const auto title = filename(clip.animationPath);
				draw->PushClipRect({ start, origin.y }, { end, bottom }, true);
				draw->AddText({ labelStart + 5.f, y }, ImGui::GetColorU32(ImGuiCol_Text), title.data(), title.data() + title.size());
				draw->PopClipRect();
			}
			if (mouse.x >= left && underMouse >= clip.startFrame && underMouse < clip.endFrame) {
				hovered = &clip;
				hoveredBlend = underMouse < clip.startFrame + blendFrames ? blendFrames : 0;
			}
			previous = &clip;
		}
		draw->AddLine({ xAt(frame), origin.y }, { xAt(frame), bottom }, ImGui::GetColorU32(ImGuiCol_Text), 2.f);
		if (ImGui::IsItemHovered()) {
			if (hoveredBlend > 0) {
				ImGui::SetTooltip("Crossfade into %s\n%d frames", hovered->animationPath.c_str(), hoveredBlend);
			}
			else if (hovered) {
				ImGui::SetTooltip(
					"%s  |  Frames %d to %d\n%s", label.c_str(), hovered->startFrame, hovered->endFrame - 1, hovered->animationPath.c_str());
			}
			else {
				ImGui::SetTooltip("%s\nClick to select, drag to scrub", label.c_str());
			}
		}
		return active || clicked;
	}
}

SkeletalClipEdit DrawSkeletalClipTrack(std::vector<Clip>& clips, int frameCount, int& currentFrame, std::span<const SkeletalChoice> actors) {
	SkeletalClipEdit edit;
	if (frameCount <= 0 || (actors.empty() && clips.empty())) {
		return edit;
	}
	// Keep orphaned rows available for inspection and removal.
	std::vector<SkeletalChoice> rows(actors.begin(), actors.end());
	for (const auto& clip : clips) {
		if (std::ranges::find(rows, clip.objectId, &SkeletalChoice::objectId) == rows.end()) {
			rows.push_back({ clip.objectId, "Missing actor", {} });
		}
	}
	ImGui::PushID(&clips);
	if (rows.size() > 1) {
		ImGui::SeparatorText("Skeletal Clips");
	}
	auto* storage = ImGui::GetStateStorage();
	const auto actorKey = ImGui::GetID("actor");
	int id = storage->GetInt(actorKey, rows.front().objectId);
	if (std::ranges::find(rows, id, &SkeletalChoice::objectId) == rows.end()) {
		id = rows.front().objectId;
	}
	std::vector<Clip*> track;
	std::vector<Clip*> selection;
	for (std::size_t i = 0; i < rows.size(); ++i) {
		track.clear();
		for (auto& clip : clips) {
			if (clip.objectId == rows[i].objectId) {
				track.push_back(&clip);
			}
		}
		std::ranges::sort(track, {}, &Clip::startFrame);
		ImGui::PushID(rows[i].objectId);
		if (drawRow(track, rows[i], frameCount, currentFrame, id == rows[i].objectId, i >= actors.size(), rows.size() == 1)) {
			id = rows[i].objectId;
			storage->SetInt(actorKey, id);
			edit.seek = true;
		}
		if (rows[i].objectId == id) {
			selection.swap(track);
		}
		ImGui::PopID();
	}

	// The incoming clip owns the overlap. Its Blend control trims the outgoing end.
	const auto after = std::ranges::upper_bound(selection, currentFrame, {}, &Clip::startFrame);
	const auto index = after - selection.begin() - 1;
	const auto at = [&](std::ptrdiff_t i) -> Clip* { return i >= 0 && i < static_cast<std::ptrdiff_t>(selection.size()) ? selection[i] : nullptr; };
	auto* selected = at(index);
	const bool hasClip = selected && currentFrame < selected->endFrame;
	auto* next = at(index + 1);
	const int upper = next ? next->startFrame : frameCount;
	const auto actor = std::ranges::find(rows, id, &SkeletalChoice::objectId);
	const bool missing = actor - rows.begin() >= static_cast<std::ptrdiff_t>(actors.size());
	ImGui::PushID(id);
	ImGui::PushID(static_cast<int>(index));
	const float unit = ImGui::GetFrameHeight();
	const bool wide = ImGui::GetContentRegionAvail().x > 30.f * unit;
	if (hasClip) {
		auto* previous = at(index - 1);
		const auto* earlier = at(index - 2);
		const auto* later = at(index + 2);
		const int minStart
			= std::max(previous ? (previous->ragdollOnEnd ? previous->endFrame + 1 : previous->startFrame + 1) : 0, earlier ? earlier->endFrame : 0);
		const int maxEnd = std::min(
			next ? (selected->ragdollOnEnd ? next->startFrame - 1 : next->endFrame - 1) : frameCount, later ? later->startFrame : frameCount);
		auto boundary = [&](const char* label, const char* format, int& value, int min, int max) {
			ImGui::SetNextItemWidth(5.f * unit);
			ImGui::BeginDisabled(min >= max);
			if (ImGui::DragInt(label, &value, 1.f, min, max, format, ImGuiSliderFlags_AlwaysClamp)) {
				currentFrame = std::clamp(currentFrame, selected->startFrame, selected->endFrame - 1);
				edit.changed = true;
			}
			edit.seek |= ImGui::IsItemActivated();
			ImGui::EndDisabled();
		};
		boundary("##start", "Start %d", selected->startFrame, minStart, std::min(upper, selected->endFrame) - 1);
		ImGui::SameLine();
		boundary("##end", "End %d", selected->endFrame, std::max(selected->startFrame, previous ? previous->endFrame : 0) + 1, maxEnd);
		ImGui::SetItemTooltip("First frame after the clip. Ctrl+click to enter a frame.");
		ImGui::SameLine();
		const bool connected = previous && previous->endFrame >= selected->startFrame;
		int blend = connected ? previous->endFrame - selected->startFrame : 0;
		const int maxBlend = std::min(upper, selected->endFrame - 1) - selected->startFrame;
		ImGui::BeginDisabled(!connected || maxBlend == 0);
		ImGui::SetNextItemWidth(5.f * unit);
		if (ImGui::DragInt("##blend", &blend, 1.f, 0, maxBlend, "Blend %d", ImGuiSliderFlags_AlwaysClamp)) {
			previous->endFrame = selected->startFrame + blend;
			edit.changed = true;
		}
		edit.seek |= ImGui::IsItemActivated();
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Overlap in frames. Extends the preceding clip without moving this clip. Zero cuts directly.");
		if (actor->canRagdoll || selected->ragdollOnEnd) {
			ImGui::SameLine();
			ImGui::BeginDisabled(!selected->ragdollOnEnd && next && selected->endFrame >= next->startFrame);
			edit.changed |= ImGui::Checkbox("Ragdoll on end", &selected->ragdollOnEnd);
			ImGui::SetItemTooltip("Hand the current pose and velocity to physics during playback. Leave a gap before the next clip.");
		}
		else if (wide) {
			ImGui::SameLine();
		}
	}
	std::string path = hasClip ? selected->animationPath : actor->animationPath;
	ImGui::SetNextItemWidth(std::max(unit, ImGui::GetContentRegionAvail().x - 4.f * unit));
	ImGui::BeginDisabled(!hasClip && missing);
	const bool submit = ImGui::InputTextWithHint("##path", "/animations/clip.animation", &path, ImGuiInputTextFlags_EnterReturnsTrue);
	edit.seek |= ImGui::IsItemActivated();
	ImGui::SetItemTooltip("Enter a .animation path and press Enter to apply");
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!hasClip && (missing || !validPath(path) || (selected && selected->ragdollOnEnd && currentFrame == selected->endFrame)));
	const bool action = ImGui::Button(hasClip ? "Remove" : "Add clip");
	ImGui::EndDisabled();
	const auto invalidKey = ImGui::GetID("invalidPath");
	if (hasClip && action) {
		clips.erase(clips.begin() + (selected - clips.data()));
		edit.changed = true;
	}
	else if (submit || action) {
		try {
			path = RESOURCES::FileSystem::normalizePath(path);
		} catch (const std::exception&) {
			path.clear();
		}
		storage->SetBool(invalidKey, !validPath(path));
		if (validPath(path)) {
			if (hasClip) {
				edit.changed = selected->animationPath != path;
				selected->animationPath = path;
			}
			else {
				clips.push_back({ id, currentFrame, upper, path });
				edit.changed = true;
			}
		}
	}
	if (storage->GetBool(invalidKey)) {
		ImGui::TextColored({ 1.f, 0.55f, 0.45f, 1.f }, "Expected a VFS path ending in .animation");
	}
	edit.seek |= edit.changed;
	ImGui::PopID();
	ImGui::PopID();
	ImGui::PopID();
	return edit;
}
}
#endif
