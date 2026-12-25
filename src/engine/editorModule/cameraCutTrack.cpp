#include "cameraCutTrack.h"

#ifdef USE_EDITOR
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace IKIGAI::EDITOR {
namespace {
	using Cut = ANIMATION::CameraCutDescriptor;
	using Choices = std::span<const CameraChoice>;

	int shotAt(const std::vector<Cut>& cuts, int frame) {
		const auto after = std::ranges::upper_bound(cuts, frame, {}, &Cut::frame);
		return static_cast<int>(after - cuts.begin()) - 1;
	}

	std::string cameraLabel(const CameraChoice& camera) {
		return (camera.name.empty() ? "Camera" : camera.name) + "  #" + std::to_string(camera.objectId);
	}

	std::string shotLabel(Choices cameras, int id) {
		const auto found = std::ranges::find(cameras, id, &CameraChoice::objectId);
		return found == cameras.end() ? "Missing camera  #" + std::to_string(id) : cameraLabel(*found);
	}

	int firstAllowed(const std::vector<Cut>& cuts, int index) {
		return index > 0 ? cuts[index - 1].frame + 1 : 0;
	}

	int endFrame(const std::vector<Cut>& cuts, int index, int frameCount) {
		return index + 1 < static_cast<int>(cuts.size()) ? cuts[index + 1].frame : frameCount;
	}

	void drawStrip(std::vector<Cut>& cuts, int frameCount, int& frame, Choices cameras, CameraCutEdit& edit) {
		const float width = std::max(1.f, ImGui::GetContentRegionAvail().x);
		const float grip = ImGui::GetFontSize() * 0.35f;
		const float height = ImGui::GetFrameHeight() + grip * 2.f;
		const ImVec2 pos = ImGui::GetCursorScreenPos();
		const float top = pos.y + grip;
		const float bottom = pos.y + height;
		const auto xAt = [&](int key) { return pos.x + width * (float(key) / float(frameCount)); };
		ImGui::InvisibleButton("##shots", { width, height });
		const bool hovered = ImGui::IsItemHovered();
		const bool active = ImGui::IsItemActive();
		const ImVec2 mouse = ImGui::GetMousePos();
		const int hoveredFrame = static_cast<int>(std::clamp((mouse.x - pos.x) * double(frameCount) / width, 0., double(frameCount - 1)));

		// The top rail always scrubs. Below it, capture the nearest edit point until mouse-up.
		int handle = -1;
		if (hovered && mouse.y >= top) {
			float nearest = grip;
			for (int i = 0; i < static_cast<int>(cuts.size()); ++i) {
				const float distance = std::abs(mouse.x - xAt(cuts[i].frame));
				if (distance <= nearest) {
					nearest = distance;
					handle = i;
				}
			}
		}
		auto* storage = ImGui::GetStateStorage();
		const auto handleId = ImGui::GetID("heldBoundary");
		const auto originId = ImGui::GetID("originalFrame");
		if (ImGui::IsItemActivated()) {
			storage->SetInt(handleId, handle);
			storage->SetInt(originId, handle < 0 ? hoveredFrame : cuts[handle].frame);
		}
		if (active) {
			edit.seek = true;
			handle = storage->GetInt(handleId, -1);
			if (handle >= 0 && handle < static_cast<int>(cuts.size())) {
				const double movement = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0.f).x * double(frameCount) / width;
				const int minFrame = firstAllowed(cuts, handle);
				const int maxFrame = endFrame(cuts, handle, frameCount) - 1;
				frame = static_cast<int>(std::clamp(storage->GetInt(originId) + std::round(movement), double(minFrame), double(maxFrame)));
				edit.changed = frame != cuts[handle].frame;
				cuts[handle].frame = frame;
			}
			else {
				frame = hoveredFrame;
			}
		}
		if (handle >= 0) {
			ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
		}

		auto* draw = ImGui::GetWindowDrawList();
		const int selected = shotAt(cuts, frame);
		const auto textColor = ImGui::GetColorU32(ImGuiCol_Text);
		constexpr ImU32 colors[] = { IM_COL32(85, 182, 248, 255), IM_COL32(93, 207, 175, 255), IM_COL32(182, 148, 248, 255),
			IM_COL32(244, 171, 100, 255), IM_COL32(245, 132, 174, 255) };
		draw->PushClipRect(pos, { pos.x + width, bottom }, true);
		for (int i = -1; i < static_cast<int>(cuts.size()); ++i) {
			const float left = i < 0 ? pos.x : xAt(cuts[i].frame);
			const float right = xAt(endFrame(cuts, i, frameCount));
			if (right <= left) {
				continue;
			}
			const auto camera = i < 0 ? cameras.end() : std::ranges::find(cameras, cuts[i].objectId, &CameraChoice::objectId);
			const ImU32 accent = i < 0	  ? ImGui::ColorConvertFloat4ToU32(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled))
				: camera == cameras.end() ? IM_COL32(246, 106, 101, 255)
										  : colors[(camera - cameras.begin()) % std::size(colors)];
			draw->AddRectFilled({ left, top }, { right, bottom }, ImGui::GetColorU32(ImGuiCol_ChildBg));
			draw->AddRectFilled({ left, top }, { right, bottom }, ImGui::GetColorU32(accent, i == selected ? .32f : .18f));
			draw->AddRectFilled({ left, bottom - 2.f }, { right, bottom }, ImGui::GetColorU32(accent));
			if (i >= 0) {
				draw->AddLine({ left, top }, { left, bottom }, i == handle ? textColor : ImGui::GetColorU32(accent), i == handle ? 3.f : 1.5f);
			}
			if (right - left > 5.f * grip) {
				const auto label = i < 0 ? std::string("Scene camera") : shotLabel(cameras, cuts[i].objectId);
				draw->PushClipRect({ left, top }, { right - grip, bottom }, true);
				draw->AddText({ left + 1.5f * grip, (top + bottom - ImGui::GetFontSize()) * 0.5f }, textColor, label.c_str());
				draw->PopClipRect();
			}
		}
		const float x = xAt(frame);
		draw->AddLine({ x, pos.y }, { x, bottom }, textColor, 2.f);
		draw->AddTriangleFilled({ x - grip, pos.y }, { x + grip, pos.y }, { x, top + grip }, textColor);
		draw->PopClipRect();
		if (hovered || active) {
			const int key = active ? frame : handle >= 0 ? cuts[handle].frame : hoveredFrame;
			const int shot = shotAt(cuts, key);
			const auto label = shot < 0 ? std::string("Scene camera") : shotLabel(cameras, cuts[shot].objectId);
			ImGui::SetTooltip("%s  |  Frame %d\n%s", label.c_str(), key, handle < 0 ? "Drag to scrub" : "Drag to move the cut");
		}
	}
}

CameraCutEdit DrawCameraCutTrack(std::vector<Cut>& cuts, int frameCount, int& currentFrame, Choices cameras) {
	CameraCutEdit edit;
	if (frameCount < 1) {
		return edit;
	}
	ImGui::PushID(&cuts);
	currentFrame = std::clamp(currentFrame, 0, frameCount - 1);
	drawStrip(cuts, frameCount, currentFrame, cameras, edit);
	const int selected = shotAt(cuts, currentFrame);
	const bool hasShot = selected >= 0;
	const float unit = ImGui::GetFrameHeight();
	const auto nextItem = [](float width) {
		if (ImGui::GetContentRegionAvail().x > 0.f
			&& ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width
				<= ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x) {
			ImGui::SameLine();
		}
	};
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted("Camera Cuts");
	nextItem(7.f * unit);
	ImGui::SetNextItemWidth(std::min(10.f * unit, std::max(unit, ImGui::GetContentRegionAvail().x)));
	const auto label = hasShot ? shotLabel(cameras, cuts[selected].objectId) : cameras.empty() ? "No cameras" : "Add camera...";
	ImGui::BeginDisabled(cameras.empty());
	if (ImGui::BeginCombo("##Camera", label.c_str())) {
		edit.seek |= ImGui::IsWindowAppearing();
		for (const auto& camera : cameras) {
			const bool chosen = hasShot && cuts[selected].objectId == camera.objectId;
			ImGui::PushID(camera.objectId);
			if (ImGui::Selectable(cameraLabel(camera).c_str(), chosen) && !chosen) {
				if (hasShot) {
					cuts[selected].objectId = camera.objectId;
				}
				else {
					cuts.insert(cuts.begin(), { currentFrame, camera.objectId });
				}
				edit.changed = true;
			}
			ImGui::PopID();
		}
		ImGui::EndCombo();
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Choose the camera for this shot");
	nextItem(5.f * unit);
	const int minFrame = firstAllowed(cuts, selected);
	const int maxFrame = endFrame(cuts, selected, frameCount) - 1;
	int start = hasShot ? cuts[selected].frame : 0;
	ImGui::BeginDisabled(!hasShot || minFrame >= maxFrame);
	ImGui::SetNextItemWidth(5.f * unit);
	if (ImGui::DragInt("##Start", &start, 1.f, minFrame, maxFrame, "Start %d", ImGuiSliderFlags_AlwaysClamp)) {
		cuts[selected].frame = currentFrame = start;
		edit.changed = true;
	}
	edit.seek |= ImGui::IsItemActivated();
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("First frame of the shot. Ctrl+click to type a frame number.");
	nextItem(2.8f * unit);
	ImGui::BeginDisabled(!hasShot || currentFrame == start);
	if (ImGui::Button("Split")) {
		cuts.insert(cuts.begin() + selected + 1, { currentFrame, cuts[selected].objectId });
		edit.changed = true;
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Start a new shot at this frame, then choose its camera");
	nextItem(3.1f * unit);
	ImGui::BeginDisabled(!hasShot);
	if (ImGui::Button("Remove")) {
		cuts.erase(cuts.begin() + selected);
		edit.changed = true;
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Delete this cut and extend the previous shot");
	edit.seek |= edit.changed;
	ImGui::PopID();
	return edit;
}
}
#endif
