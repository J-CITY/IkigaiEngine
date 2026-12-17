#ifdef USE_EDITOR
#define IMGUI_DEFINE_MATH_OPERATORS
#endif
#include "timelineAnimationWindow.h"

#include "cameraCutTrack.h"
#include "componentEditorCatalog.h"
#include "coreModule/ecs/animationTimelineBind.h"
#include "coreModule/ecs/components/propertyAnimationComponent.h"
#include "coreModule/ecs/components/skeletalAnimationComponent.h"
#include "coreModule/ecs/components/skeletalComponent.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/ragdollComponent.h"
#endif
#include "coreModule/ecs/timelineAudioPlayback.h"
#include "coreModule/ecs/timelineSkeletalPlayback.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/jsonLoader.h"
#include "resourceModule/serviceManager.h"
#include "skeletalClipTrack.h"
#include "utilsModule/animation.h"
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include "utilsModule/tinyspline/tinysplinecxx.h"

#ifdef USE_EDITOR

#include <algorithm>
#include <cmath>
#include <limits>

#define IMGUI_DEFINE_MATH_OPERATORS

#include "IconsFontAwesome5.h"
#include "editorModule/imguiHelper/imgui_neo_sequencer.h"
#include "editorRender.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "renderModule/backends/gl/materialGl.h"
#include "resourceModule/materialManager.h"

#include "editorModule/imguiHelper/imguiWidgets.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/textureManager.h"
#include "sceneModule/sceneManager.h"

using namespace ImGui;
static const float NODE_SLOT_RADIUS = 4.0f;

enum class CurveEditorFlags {
	NO_TANGENTS = 1 << 0,
	SHOW_GRID = 1 << 1,
	RESET = 1 << 2,
	NO_MOVE_X = 1 << 3,
	NO_MOVE_Y = 1 << 4,
	WITH_OFFSETS = 1 << 5,
	NO_DELETE = 1 << 6,
	NO_ADD = 1 << 7,
	NO_POINT_ORDER = 1 << 8,
};
static constexpr float HANDLE_RADIUS = 4;

int CurveEditorExt(const char* label, std::vector<IKIGAI::ANIMATION::Curve>& values, const ImVec2& editor_size, ImU32 flags, float maxTangentRadius,
	int* new_count, int* selected_point, int* hovered_point, const ImVec2& x_span = ImVec2(0, 0), const ImVec2& y_span = ImVec2(0, 0)) {

	enum class StorageValues : ImGuiID {
		FROM_X = 100,
		FROM_Y,
		WIDTH,
		HEIGHT,
		IS_PANNING,
		POINT_START_X,
		POINT_START_Y,
	};

	const float HEIGHT = 100;
	const float SCALE_FACTOR = 1.1f;
	const float EXTRA_OFFSET = 0.5f;
	static ImVec2 start_pan;

	ImGuiContext& g = *GImGui;
	const ImGuiStyle& style = g.Style;
	ImVec2 size = editor_size;
	size.x = size.x < 0 ? CalcItemWidth() + (style.FramePadding.x * 2) : size.x;
	size.y = size.y < 0 ? HEIGHT : size.y;
	if (hovered_point) {
		*hovered_point = -1;
	}

	ImGuiWindow* parent_window = GetCurrentWindow();
	ImGuiID id = parent_window->GetID(label);

	const auto points_count = values.size();

	if (new_count) {
		*new_count = points_count;
	}

	if (!BeginChild(id, size, ImGuiChildFlags_FrameStyle, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
		EndChild();
		return -1;
	}

	int hovered_idx = -1;

	ImGuiWindow* window = GetCurrentWindow();
	if (window->SkipItems) {
		EndChild();
		return -1;
	}

	ImVec2 points_min(FLT_MAX, FLT_MAX);
	ImVec2 points_max(-FLT_MAX, -FLT_MAX);
	for (int point_idx = 0; point_idx < points_count; ++point_idx) {
		ImVec2 point;
		// if (flags & (int)CurveEditorFlags::NO_TANGENTS) {
		point = ImVec2(values[point_idx].mLeft.x, values[point_idx].mLeft.y);
		//} else {
		//	point = ((ImVec2*)values)[1 + point_idx * 3];
		//}
		points_max = ImMax(points_max, point);
		points_min = ImMin(points_min, point);
	}
	points_max.y = ImMax(points_max.y, points_min.y + 0.0001f);

	if (x_span.x < x_span.y) { // need wrap to span by x
		points_min.x = std::max(points_min.x, x_span.x - EXTRA_OFFSET);
		points_max.x = std::min(points_max.x, x_span.y + EXTRA_OFFSET);
	}
	if (y_span.x < y_span.y) { // need wrap to span by y
		points_min.y = std::max(points_min.y, y_span.x - EXTRA_OFFSET);
		points_max.y = std::min(points_max.y, y_span.y + EXTRA_OFFSET);
	}

	if (flags & (int)CurveEditorFlags::RESET) {
		window->StateStorage.Clear();
	}

	float from_x = window->StateStorage.GetFloat((ImGuiID)StorageValues::FROM_X, points_min.x);
	float from_y = window->StateStorage.GetFloat((ImGuiID)StorageValues::FROM_Y, points_min.y);
	float width = window->StateStorage.GetFloat((ImGuiID)StorageValues::WIDTH, points_max.x - points_min.x);
	float height = window->StateStorage.GetFloat((ImGuiID)StorageValues::HEIGHT, points_max.y - points_min.y);

	if (x_span.x < x_span.y) { // need wrap to span by x
		from_x = std::max(from_x, x_span.x - EXTRA_OFFSET);
		if (from_x + width > x_span.y + EXTRA_OFFSET) {
			width = x_span.y + EXTRA_OFFSET - from_x;
		}
	}
	if (y_span.x < y_span.y) { // need wrap to span by y
		from_y = std::max(from_y, y_span.x - EXTRA_OFFSET);
		if (from_y + height > y_span.y + EXTRA_OFFSET) {
			height = y_span.y + EXTRA_OFFSET - from_y;
		}
	}

	window->StateStorage.SetFloat((ImGuiID)StorageValues::FROM_X, from_x);
	window->StateStorage.SetFloat((ImGuiID)StorageValues::FROM_Y, from_y);
	window->StateStorage.SetFloat((ImGuiID)StorageValues::WIDTH, width);
	window->StateStorage.SetFloat((ImGuiID)StorageValues::HEIGHT, height);

	const ImRect inner_bb = window->InnerClipRect;
	if (inner_bb.GetWidth() == 0 || inner_bb.GetHeight() == 0) {
		EndChild();
		return -1;
	}
	const ImRect frame_bb(inner_bb.Min - style.FramePadding, inner_bb.Max + style.FramePadding);

	auto transform = [&](const ImVec2& pos) -> ImVec2 {
		float x = (pos.x - from_x) / width;
		float y = (pos.y - from_y) / height;

		return ImVec2(inner_bb.Min.x * (1 - x) + inner_bb.Max.x * x, inner_bb.Min.y * y + inner_bb.Max.y * (1 - y));
	};

	auto invTransform = [&](const ImVec2& pos) -> ImVec2 {
		float x = (pos.x - inner_bb.Min.x) / (inner_bb.Max.x - inner_bb.Min.x);
		float y = (inner_bb.Max.y - pos.y) / (inner_bb.Max.y - inner_bb.Min.y);

		return ImVec2(from_x + width * x, from_y + height * y);
	};

	if (flags & (int)CurveEditorFlags::SHOW_GRID) { // draw grid
		int exp;
		frexp(width / 5, &exp);
		float step_x = (float)ldexp(1.0, exp);
		int cell_cols = int(width / step_x);

		float x = step_x * int(from_x / step_x);
		for (int i = -1; i < cell_cols + 2; ++i) {
			ImVec2 a = transform({ x + i * step_x, from_y });
			ImVec2 b = transform({ x + i * step_x, from_y + height });
			window->DrawList->AddLine(a, b, 0x55000000);
			char buf[64];
			if (exp > 0) {
				ImFormatString(buf, sizeof(buf), " %d", int(x + i * step_x));
			}
			else {
				ImFormatString(buf, sizeof(buf), " %.2f", x + i * step_x);
			}
			window->DrawList->AddText(b, 0x55000000, buf);
		}

		frexp(height / 5, &exp);
		float step_y = (float)ldexp(1.0, exp);
		int cell_rows = int(height / step_y);

		float y = step_y * int(from_y / step_y);
		for (int i = -1; i < cell_rows + 2; ++i) {
			ImVec2 a = transform({ from_x, y + i * step_y });
			ImVec2 b = transform({ from_x + width, y + i * step_y });
			window->DrawList->AddLine(a, b, 0x55000000);
			char buf[64];
			if (exp > 0) {
				ImFormatString(buf, sizeof(buf), " %d", int(y + i * step_y));
			}
			else {
				ImFormatString(buf, sizeof(buf), " %.2f", y + i * step_y);
			}
			window->DrawList->AddText(a, 0x55000000, buf);
		}
	}

	const ImGuiID dragger_id = GetID("##_node_dragger");
	ImGui::ItemAdd(inner_bb, dragger_id);

	if (GetIO().MouseWheel != 0 && IsItemHovered()) {
		float scale = powf(SCALE_FACTOR, -GetIO().MouseWheel);
		width *= scale;
		height *= scale;
		if (x_span.x < x_span.y) { // need wrap to span by x
			if (from_x + width > x_span.y + EXTRA_OFFSET) {
				width = x_span.y + EXTRA_OFFSET - from_x;
			}
		}
		if (y_span.x < y_span.y) { // need wrap to span by y
			if (from_y + height > y_span.y + EXTRA_OFFSET) {
				height = y_span.y + EXTRA_OFFSET - from_y;
			}
		}
		window->StateStorage.SetFloat((ImGuiID)StorageValues::WIDTH, width);
		window->StateStorage.SetFloat((ImGuiID)StorageValues::HEIGHT, height);
	}
	if (IsMouseReleased(2)) {
		window->StateStorage.SetBool((ImGuiID)StorageValues::IS_PANNING, false);
	}
	if (window->StateStorage.GetBool((ImGuiID)StorageValues::IS_PANNING, false)) {
		ImVec2 drag_offset = GetMouseDragDelta(2);
		auto from_x_save = from_x;
		auto from_y_save = from_y;
		from_x = start_pan.x;
		from_y = start_pan.y;
		from_x -= drag_offset.x * width / (inner_bb.Max.x - inner_bb.Min.x);
		from_y += drag_offset.y * height / (inner_bb.Max.y - inner_bb.Min.y);
		if (x_span.x < x_span.y) { // need wrap to span by x
			if (from_x + width < x_span.y + EXTRA_OFFSET) {
				from_x = std::max(from_x, x_span.x - EXTRA_OFFSET);
			}
			else {
				from_x = from_x_save;
			}
		}
		if (y_span.x < y_span.y) { // need wrap to span by y
			if (from_y + height < y_span.y + EXTRA_OFFSET) {
				from_y = std::max(from_y, y_span.x - EXTRA_OFFSET);
			}
			else {
				from_y = from_y_save;
			}
		}
		window->StateStorage.SetFloat((ImGuiID)StorageValues::FROM_X, from_x);
		window->StateStorage.SetFloat((ImGuiID)StorageValues::FROM_Y, from_y);
	}
	else if (IsMouseDragging(2) && IsItemHovered()) {
		window->StateStorage.SetBool((ImGuiID)StorageValues::IS_PANNING, true);
		start_pan.x = from_x;
		start_pan.y = from_y;
	}

	int changed_idx = -1;
	for (int point_idx = points_count - 2; point_idx >= 0; --point_idx) {
		IKIGAI::ANIMATION::Curve& point = values[point_idx];
		IKIGAI::ANIMATION::Curve& pointNext = values[point_idx + 1];

		ImVec2 p_prev = ImVec2(point.mLeft.x, point.mLeft.y);
		ImVec2 tangent_last = ImVec2(point.mLeftTangent.x, point.mLeftTangent.y);
		ImVec2 tangent = ImVec2(point.mRightTangent.x, point.mRightTangent.y);
		ImVec2 p = ImVec2(pointNext.mLeft.x, pointNext.mLeft.y);

		auto handlePoint = [&](ImVec2& p, int idx, float drawOffset = 0.0f, ImU32 color = GetColorU32(ImGuiCol_PlotLines),
							   ImU32 colorHover = GetColorU32(ImGuiCol_PlotLinesHovered)) -> bool {
			static const float SIZE = 3;

			ImVec2 cursor_pos = GetCursorScreenPos();
			ImVec2 pos = transform(p);

			pos.y += drawOffset;

			SetCursorScreenPos(pos - ImVec2(SIZE, SIZE));
			PushID(idx + 1);
			InvisibleButton("", ImVec2(2 * HANDLE_RADIUS, 2 * HANDLE_RADIUS));

			bool is_selected = selected_point && *selected_point == point_idx + idx;
			float thickness = is_selected ? 2.0f : 1.0f;
			ImU32 col = IsItemActive() || IsItemHovered() ? colorHover : color;

			window->DrawList->AddLine(pos + ImVec2(-SIZE, 0), pos + ImVec2(0, SIZE), col, thickness);
			window->DrawList->AddLine(pos + ImVec2(SIZE, 0), pos + ImVec2(0, SIZE), col, thickness);
			window->DrawList->AddLine(pos + ImVec2(SIZE, 0), pos + ImVec2(0, -SIZE), col, thickness);
			window->DrawList->AddLine(pos + ImVec2(-SIZE, 0), pos + ImVec2(0, -SIZE), col, thickness);

			if (IsItemHovered()) {
				hovered_idx = point_idx + idx;
			}

			bool changed = false;
			if (IsItemActive() && IsMouseClicked(0)) {
				if (selected_point) {
					*selected_point = point_idx + idx;
				}
				window->StateStorage.SetFloat((ImGuiID)StorageValues::POINT_START_X, pos.x);
				window->StateStorage.SetFloat((ImGuiID)StorageValues::POINT_START_Y, pos.y);
			}

			if (IsItemHovered() || (IsItemActive() && IsMouseDragging(0))) {
				char tmp[64];
				ImFormatString(tmp, sizeof(tmp), "%0.2f, %0.2f", p.x, p.y);
				window->DrawList->AddText({ pos.x, pos.y - GetTextLineHeight() }, 0xff000000, tmp);
			}

			if (IsItemActive() && IsMouseDragging(0)) {
				pos.x = window->StateStorage.GetFloat((ImGuiID)StorageValues::POINT_START_X, pos.x);
				pos.y = window->StateStorage.GetFloat((ImGuiID)StorageValues::POINT_START_Y, pos.y);
				pos += GetMouseDragDelta();
				pos.y -= drawOffset;
				ImVec2 v = invTransform(pos);

				p = v;
				if (x_span.x < x_span.y) { // need wrap to span by x
					if (p.x < x_span.x) {
						p.x = x_span.x;
					}
					if (p.x > x_span.y) {
						p.x = x_span.y;
					}
				}
				if (y_span.x < y_span.y) { // need wrap to span by y
					if (p.y < y_span.x) {
						p.y = y_span.x;
					}
					if (p.y > y_span.y) {
						p.y = y_span.y;
					}
				}

				changed = true;
				for (int i = 0; i < values.size() - 1; i++) {
					values[i].mRight = values[i + 1].mLeft;
				}
			}
			PopID();

			SetCursorScreenPos(cursor_pos);
			return changed;
		};

		auto handleTangent = [&](ImVec2& t, const ImVec2& p, int idx) -> bool {
			static const float SIZE = 2;
			static const float LENGTH = 80;

			auto normalized = [](const ImVec2& v) -> ImVec2 {
				float len = 1.0f / sqrtf(v.x * v.x + v.y * v.y);
				return ImVec2(v.x * len, v.y * len);
			};

			ImVec2 cursor_pos = GetCursorScreenPos();
			ImVec2 pos = transform(p);
			ImVec2 tang = pos + ImVec2(t.x, -t.y) * LENGTH;

			SetCursorScreenPos(tang - ImVec2(SIZE, SIZE));
			PushID(-(idx + 1));
			InvisibleButton("", ImVec2(2 * HANDLE_RADIUS, 2 * HANDLE_RADIUS));

			window->DrawList->AddLine(pos, tang, GetColorU32(ImGuiCol_PlotLines));

			ImU32 col = IsItemHovered() ? GetColorU32(ImGuiCol_PlotLinesHovered) : GetColorU32(ImGuiCol_PlotLines);

			window->DrawList->AddLine(tang + ImVec2(-SIZE, SIZE), tang + ImVec2(SIZE, SIZE), col);
			window->DrawList->AddLine(tang + ImVec2(SIZE, SIZE), tang + ImVec2(SIZE, -SIZE), col);
			window->DrawList->AddLine(tang + ImVec2(SIZE, -SIZE), tang + ImVec2(-SIZE, -SIZE), col);
			window->DrawList->AddLine(tang + ImVec2(-SIZE, -SIZE), tang + ImVec2(-SIZE, SIZE), col);

			bool changed = false;
			if (IsItemActive() && IsMouseDragging(0)) {
				tang = GetIO().MousePos - pos;
				tang = tang / LENGTH;
				// tang = normalized(tang);
				tang.y *= -1;

				t = tang;
				changed = true;
			}
			PopID();

			SetCursorScreenPos(cursor_pos);
			return changed;
		};

		PushID(point_idx + 1);
		if ((flags & (int)CurveEditorFlags::NO_TANGENTS) == 0) {
			window->DrawList->AddBezierCubic(
				transform(p_prev), transform(p_prev + tangent_last), transform(p + tangent), transform(p), GetColorU32(ImGuiCol_PlotLines), 1.0f, 20);

			if ((flags & (int)CurveEditorFlags::WITH_OFFSETS) == (int)CurveEditorFlags::WITH_OFFSETS) {
				if (point.mLeftYOffset.y > 0 || pointNext.mLeftYOffset.y > 0) {
					window->DrawList->AddBezierCubic(transform(p_prev + ImVec2(0.0f, point.mLeftYOffset.y)),
						transform(p_prev + ImVec2(0.0f, point.mLeftYOffset.y) + tangent_last),
						transform(p + ImVec2(0.0f, pointNext.mLeftYOffset.y) + tangent), transform(p + ImVec2(0.0f, pointNext.mLeftYOffset.y)),
						GetColorU32(ImGuiCol_PlotHistogram), 1.0f, 20);
				}
				if (point.mLeftYOffset.x < 0 || pointNext.mLeftYOffset.x < 0) {
					window->DrawList->AddBezierCubic(transform(p_prev + ImVec2(0.0f, point.mLeftYOffset.x)),
						transform(p_prev + ImVec2(0.0f, point.mLeftYOffset.x) + tangent_last),
						transform(p + ImVec2(0.0f, pointNext.mLeftYOffset.x) + tangent), transform(p + ImVec2(0.0f, pointNext.mLeftYOffset.x)),
						GetColorU32(ImGuiCol_PlotHistogram), 1.0f, 20);
				}
				// TODO:: cntrl for move both points
				const float drawOffset = 20.0f;
				ImVec2 pOffsetPlus = p;
				pOffsetPlus.y += pointNext.mLeftYOffset.y;
				if (handlePoint(
						pOffsetPlus, 1000, -drawOffset, GetColorU32(ImGuiCol_PlotHistogramHovered), GetColorU32(ImGuiCol_PlotHistogramHovered))) {
					pointNext.mLeftYOffset.y = std::max(0.0f, pOffsetPlus.y - p.y);
				}

				ImVec2 pOffsetMinus = p;
				pOffsetMinus.y += pointNext.mLeftYOffset.x;
				if (handlePoint(
						pOffsetMinus, -1000, drawOffset, GetColorU32(ImGuiCol_PlotHistogramHovered), GetColorU32(ImGuiCol_PlotHistogramHovered))) {
					pointNext.mLeftYOffset.x = std::min(0.0f, pOffsetMinus.y - p.y);
				}
			}

			if (handleTangent(tangent_last, p_prev, 0)) {
				const auto v = ImClamp(tangent_last, ImVec2(-maxTangentRadius, -maxTangentRadius), ImVec2(maxTangentRadius, maxTangentRadius));
				point.mLeftTangent = IKIGAI::MATH::Vector2f(v.x, v.y);
				changed_idx = point_idx;
			}
			if (handleTangent(tangent, p, 1)) {
				const auto v = ImClamp(tangent, ImVec2(-maxTangentRadius, -maxTangentRadius), ImVec2(maxTangentRadius, maxTangentRadius));
				point.mRightTangent = IKIGAI::MATH::Vector2f(v.x, v.y);
				changed_idx = point_idx + 1;
			}
			if (handlePoint(p, 1)) {
				if (p.x <= p_prev.x) {
					p.x = p_prev.x + 0.001f;
				}
				if (point_idx < points_count - 2 && p.x >= pointNext.mRight.x) { // check order
					p.x = pointNext.mRight.x - 0.001f;
				}
				if ((flags & (int)CurveEditorFlags::NO_MOVE_X) == (int)CurveEditorFlags::NO_MOVE_X) {
					pointNext.mLeft.y = p.y;
				}
				else if ((flags & (int)CurveEditorFlags::NO_MOVE_Y) == (int)CurveEditorFlags::NO_MOVE_Y) {
					pointNext.mLeft.x = p.x;
				}
				else {
					pointNext.mLeft = IKIGAI::MATH::Vector2f(p.x, p.y);
				}
				changed_idx = point_idx + 1;
			}
		}
		else {
			window->DrawList->AddLine(transform(p_prev), transform(p), GetColorU32(ImGuiCol_PlotLines), 1.0f);

			if ((flags & (int)CurveEditorFlags::WITH_OFFSETS) == (int)CurveEditorFlags::WITH_OFFSETS) {
				if (point.mLeftYOffset.y > 0 || pointNext.mLeftYOffset.y > 0) {
					window->DrawList->AddLine(transform(p_prev + ImVec2(0.0f, point.mLeftYOffset.y)),
						transform(p + ImVec2(0.0f, pointNext.mLeftYOffset.y)), GetColorU32(ImGuiCol_PlotHistogram), 1.0f);
				}
				if (point.mLeftYOffset.x < 0 || pointNext.mLeftYOffset.x < 0) {
					window->DrawList->AddLine(transform(p_prev + ImVec2(0.0f, point.mLeftYOffset.x)),
						transform(p + ImVec2(0.0f, pointNext.mLeftYOffset.x)), GetColorU32(ImGuiCol_PlotHistogram), 1.0f);
				}
				// TODO:: cntrl for move both points
				const float drawOffset = 20.0f;
				ImVec2 pOffsetPlus = p;
				pOffsetPlus.y += pointNext.mLeftYOffset.y;
				if (handlePoint(
						pOffsetPlus, 1000, -drawOffset, GetColorU32(ImGuiCol_PlotHistogramHovered), GetColorU32(ImGuiCol_PlotHistogramHovered))) {
					pointNext.mLeftYOffset.y = std::max(0.0f, pOffsetPlus.y - p.y);
				}

				ImVec2 pOffsetMinus = p;
				pOffsetMinus.y += pointNext.mLeftYOffset.x;
				if (handlePoint(
						pOffsetMinus, -1000, drawOffset, GetColorU32(ImGuiCol_PlotHistogramHovered), GetColorU32(ImGuiCol_PlotHistogramHovered))) {
					pointNext.mLeftYOffset.x = std::min(0.0f, pOffsetMinus.y - p.y);
				}
			}

			if (handlePoint(p, 1)) {
				if (p.x <= p_prev.x) {
					p.x = p_prev.x + 0.001f;
				}
				if (point_idx < points_count - 2 && p.x >= point.mLeft.x) {
					p.x = point.mLeft.x - 0.001f;
				}

				if ((flags & (int)CurveEditorFlags::NO_MOVE_X) == (int)CurveEditorFlags::NO_MOVE_X) {
					pointNext.mLeft.y = p.y;
				}
				else if ((flags & (int)CurveEditorFlags::NO_MOVE_Y) == (int)CurveEditorFlags::NO_MOVE_Y) {
					pointNext.mLeft.x = p.x;
				}
				else {
					pointNext.mLeft = IKIGAI::MATH::Vector2f(p.x, p.y);
				}
				changed_idx = point_idx + 1;
			}
		}
		if (point_idx == 0) {
			if ((flags & (int)CurveEditorFlags::WITH_OFFSETS) == (int)CurveEditorFlags::WITH_OFFSETS) {
				// TODO:: cntrl for move both points
				const float drawOffset = 20.0f;
				ImVec2 pOffsetPlus = p_prev;
				pOffsetPlus.y += point.mLeftYOffset.y;
				if (handlePoint(
						pOffsetPlus, 999, -drawOffset, GetColorU32(ImGuiCol_PlotHistogramHovered), GetColorU32(ImGuiCol_PlotHistogramHovered))) {
					point.mLeftYOffset.y = std::max(0.0f, pOffsetPlus.y - p_prev.y);
				}

				ImVec2 pOffsetMinus = p_prev;
				pOffsetMinus.y += point.mLeftYOffset.x;
				if (handlePoint(
						pOffsetMinus, -999, drawOffset, GetColorU32(ImGuiCol_PlotHistogramHovered), GetColorU32(ImGuiCol_PlotHistogramHovered))) {
					point.mLeftYOffset.x = std::min(0.0f, pOffsetMinus.y - p_prev.y);
				}
			}
			if (handlePoint(p_prev, 0)) {
				if (p.x <= p_prev.x) {
					p_prev.x = p.x - 0.001f;
				}

				if ((flags & (int)CurveEditorFlags::NO_MOVE_X) == (int)CurveEditorFlags::NO_MOVE_X) {
					point.mLeft.y = p_prev.y;
				}
				else if ((flags & (int)CurveEditorFlags::NO_MOVE_Y) == (int)CurveEditorFlags::NO_MOVE_Y) {
					point.mLeft.x = p_prev.x;
				}
				else {
					point.mLeft = IKIGAI::MATH::Vector2f(p_prev.x, p_prev.y);
				}
				changed_idx = point_idx;
			}
		}
		PopID();
	}

	SetCursorScreenPos(inner_bb.Min);

	InvisibleButton("bg", inner_bb.Max - inner_bb.Min);

	if (IsItemActive() && IsMouseDoubleClicked(0) && new_count) {
		ImVec2 mp = GetMousePos();
		ImVec2 new_p = invTransform(mp);

		if ((flags & (int)CurveEditorFlags::NO_TANGENTS) == 0) {
			values.push_back({
				IKIGAI::MATH::Vector2f(new_p.x, new_p.y),
				IKIGAI::MATH::Vector2f(new_p.x, new_p.y),
				IKIGAI::MATH::Vector2f(-0.2f, 0),
				IKIGAI::MATH::Vector2f(0.2f, 0),
			});

			++*new_count;

			std::sort(values.begin(), values.end(), [](const auto& a, const auto& b) {
				float fa = a.mLeft.x;
				float fb = b.mLeft.x;
				return fa < fb;
			});
			for (int i = 0; i < values.size() - 1; i++) {
				values[i].mRight = values[i + 1].mLeft;
			}
		}
		else {
			values.push_back({
				IKIGAI::MATH::Vector2f(new_p.x, new_p.y),
				IKIGAI::MATH::Vector2f(),
				IKIGAI::MATH::Vector2f(),
				IKIGAI::MATH::Vector2f(),
			});
			++*new_count;
			std::sort(values.begin(), values.end(), [](const auto& a, const auto& b) {
				float fa = a.mLeft.x;
				float fb = b.mLeft.x;
				return fa < fb;
			});
			for (int i = 0; i < values.size() - 1; i++) {
				values[i].mRight = values[i + 1].mLeft;
			}
		}
	}

	if (hovered_idx >= 0 && IsMouseDoubleClicked(0) && new_count && points_count > 2) {
		--*new_count;
		values.erase(values.begin() + hovered_idx);
	}

	if (hovered_point) {
		*hovered_point = hovered_idx;
	}

	EndChild();
	RenderText(ImVec2(frame_bb.Max.x + style.ItemInnerSpacing.x, inner_bb.Min.y), label);
	return changed_idx;
}

int SplineEditorExt(const char* label, tinyspline::BSpline& spline, std::vector<tinyspline::real>& data, float detailStep, const ImVec2& editor_size,
	ImU32 flags, int* new_count, int* selected_point, int* hovered_point) {

	enum class StorageValues : ImGuiID {
		FROM_X = 100,
		FROM_Y,
		WIDTH,
		HEIGHT,
		IS_PANNING,
		POINT_START_X,
		POINT_START_Y,
	};

	const float HEIGHT = 100;
	const float SCALE_FACTOR = 1.1f;
	const float EXTRA_OFFSET = 0.5f;
	static ImVec2 start_pan;

	ImGuiContext& g = *GImGui;
	const ImGuiStyle& style = g.Style;
	ImVec2 size = editor_size;
	size.x = size.x < 0 ? CalcItemWidth() + (style.FramePadding.x * 2) : size.x;
	size.y = size.y < 0 ? HEIGHT : size.y;
	if (hovered_point) {
		*hovered_point = -1;
	}
	ImGuiWindow* parent_window = GetCurrentWindow();
	ImGuiID id = parent_window->GetID(label);

	const auto points_count = data.size() / 2;

	if (new_count) {
		*new_count = points_count;
	}

	if (!BeginChild(id, size, ImGuiChildFlags_FrameStyle, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
		EndChild();
		return -1;
	}

	int hovered_idx = -1;

	ImGuiWindow* window = GetCurrentWindow();
	if (window->SkipItems) {
		EndChild();
		return -1;
	}

	ImVec2 points_min(FLT_MAX, FLT_MAX);
	ImVec2 points_max(-FLT_MAX, -FLT_MAX);
	for (int point_idx = 0; point_idx < points_count; ++point_idx) {
		if (spline.numControlPoints() <= point_idx) {
			continue;
		}
		auto _p = spline.controlPointVec2At(point_idx);
		ImVec2 point = ImVec2(_p.x(), _p.y());

		points_max = ImMax(points_max, point);
		points_min = ImMin(points_min, point);
	}
	points_max.y = ImMax(points_max.y, points_min.y + 0.0001f);

	if (flags & (int)CurveEditorFlags::RESET) {
		window->StateStorage.Clear();
	}

	float from_x = window->StateStorage.GetFloat((ImGuiID)StorageValues::FROM_X, points_min.x);
	float from_y = window->StateStorage.GetFloat((ImGuiID)StorageValues::FROM_Y, points_min.y);
	float width = window->StateStorage.GetFloat((ImGuiID)StorageValues::WIDTH, points_max.x - points_min.x + 10.0f);
	float height = window->StateStorage.GetFloat((ImGuiID)StorageValues::HEIGHT, points_max.y - points_min.y + 10.0f);

	window->StateStorage.SetFloat((ImGuiID)StorageValues::FROM_X, from_x);
	window->StateStorage.SetFloat((ImGuiID)StorageValues::FROM_Y, from_y);
	window->StateStorage.SetFloat((ImGuiID)StorageValues::WIDTH, width);
	window->StateStorage.SetFloat((ImGuiID)StorageValues::HEIGHT, height);

	const ImRect inner_bb = window->InnerClipRect;
	if (inner_bb.GetWidth() == 0 || inner_bb.GetHeight() == 0) {
		EndChild();
		return -1;
	}
	const ImRect frame_bb(inner_bb.Min - style.FramePadding, inner_bb.Max + style.FramePadding);

	auto transform = [&](const ImVec2& pos) -> ImVec2 {
		float x = (pos.x - from_x) / width;
		float y = (pos.y - from_y) / height;

		return ImVec2(inner_bb.Min.x * (1 - x) + inner_bb.Max.x * x, inner_bb.Min.y * y + inner_bb.Max.y * (1 - y));
	};

	auto invTransform = [&](const ImVec2& pos) -> ImVec2 {
		float x = (pos.x - inner_bb.Min.x) / (inner_bb.Max.x - inner_bb.Min.x);
		float y = (inner_bb.Max.y - pos.y) / (inner_bb.Max.y - inner_bb.Min.y);

		return ImVec2(from_x + width * x, from_y + height * y);
	};

	if (flags & (int)CurveEditorFlags::SHOW_GRID) { // draw grid
		int exp;
		frexp(width / 5, &exp);
		float step_x = (float)ldexp(1.0, exp);
		int cell_cols = int(width / step_x);

		float x = step_x * int(from_x / step_x);
		for (int i = -1; i < cell_cols + 2; ++i) {
			ImVec2 a = transform({ x + i * step_x, from_y });
			ImVec2 b = transform({ x + i * step_x, from_y + height });
			window->DrawList->AddLine(a, b, 0x55000000);
			char buf[64];
			if (exp > 0) {
				ImFormatString(buf, sizeof(buf), " %d", int(x + i * step_x));
			}
			else {
				ImFormatString(buf, sizeof(buf), " %.2f", x + i * step_x);
			}
			window->DrawList->AddText(b, 0x55000000, buf);
		}

		frexp(height / 5, &exp);
		float step_y = (float)ldexp(1.0, exp);
		int cell_rows = int(height / step_y);

		float y = step_y * int(from_y / step_y);
		for (int i = -1; i < cell_rows + 2; ++i) {
			ImVec2 a = transform({ from_x, y + i * step_y });
			ImVec2 b = transform({ from_x + width, y + i * step_y });
			window->DrawList->AddLine(a, b, 0x55000000);
			char buf[64];
			if (exp > 0) {
				ImFormatString(buf, sizeof(buf), " %d", int(y + i * step_y));
			}
			else {
				ImFormatString(buf, sizeof(buf), " %.2f", y + i * step_y);
			}
			window->DrawList->AddText(a, 0x55000000, buf);
		}
	}

	const ImGuiID dragger_id = GetID("##_node_dragger");
	ImGui::ItemAdd(inner_bb, dragger_id);

	if (GetIO().MouseWheel != 0 && IsItemHovered()) {
		float scale = powf(SCALE_FACTOR, -GetIO().MouseWheel);
		width *= scale;
		height *= scale;
		window->StateStorage.SetFloat((ImGuiID)StorageValues::WIDTH, width);
		window->StateStorage.SetFloat((ImGuiID)StorageValues::HEIGHT, height);
	}
	if (IsMouseReleased(2)) {
		window->StateStorage.SetBool((ImGuiID)StorageValues::IS_PANNING, false);
	}
	if (window->StateStorage.GetBool((ImGuiID)StorageValues::IS_PANNING, false)) {
		ImVec2 drag_offset = GetMouseDragDelta(2);
		from_x = start_pan.x;
		from_y = start_pan.y;
		from_x -= drag_offset.x * width / (inner_bb.Max.x - inner_bb.Min.x);
		from_y += drag_offset.y * height / (inner_bb.Max.y - inner_bb.Min.y);
		window->StateStorage.SetFloat((ImGuiID)StorageValues::FROM_X, from_x);
		window->StateStorage.SetFloat((ImGuiID)StorageValues::FROM_Y, from_y);
	}
	else if (IsMouseDragging(2) && IsItemHovered()) {
		window->StateStorage.SetBool((ImGuiID)StorageValues::IS_PANNING, true);
		start_pan.x = from_x;
		start_pan.y = from_y;
	}

	int changed_idx = -1;
	for (int point_idx = points_count - 1; point_idx >= 0; --point_idx) {
		if (spline.numControlPoints() <= point_idx) {
			continue;
		}
		auto _p = spline.controlPointVec2At(point_idx);
		ImVec2 point = ImVec2(_p.x(), _p.y());

		auto handlePoint = [&](ImVec2& p, int idx, float drawOffset = 0.0f, ImU32 color = GetColorU32(ImGuiCol_PlotLines),
							   ImU32 colorHover = GetColorU32(ImGuiCol_PlotLinesHovered)) -> bool {
			static const float SIZE = 3;

			ImVec2 cursor_pos = GetCursorScreenPos();
			ImVec2 pos = transform(p);

			pos.y += drawOffset;

			SetCursorScreenPos(pos - ImVec2(SIZE, SIZE));
			PushID(idx + 1);
			InvisibleButton("", ImVec2(2 * HANDLE_RADIUS, 2 * HANDLE_RADIUS));

			bool is_selected = selected_point && *selected_point == point_idx + idx;
			float thickness = is_selected ? 2.0f : 1.0f;
			ImU32 col = IsItemActive() || IsItemHovered() ? colorHover : color;

			window->DrawList->AddLine(pos + ImVec2(-SIZE, 0), pos + ImVec2(0, SIZE), col, thickness);
			window->DrawList->AddLine(pos + ImVec2(SIZE, 0), pos + ImVec2(0, SIZE), col, thickness);
			window->DrawList->AddLine(pos + ImVec2(SIZE, 0), pos + ImVec2(0, -SIZE), col, thickness);
			window->DrawList->AddLine(pos + ImVec2(-SIZE, 0), pos + ImVec2(0, -SIZE), col, thickness);

			if (IsItemHovered()) {
				hovered_idx = point_idx + idx;
			}

			bool changed = false;
			if (IsItemActive() && IsMouseClicked(0)) {
				if (selected_point) {
					*selected_point = point_idx + idx;
				}
				window->StateStorage.SetFloat((ImGuiID)StorageValues::POINT_START_X, pos.x);
				window->StateStorage.SetFloat((ImGuiID)StorageValues::POINT_START_Y, pos.y);
			}

			if (IsItemHovered() || (IsItemActive() && IsMouseDragging(0))) {
				char tmp[64];
				ImFormatString(tmp, sizeof(tmp), "%0.2f, %0.2f", p.x, p.y);
				window->DrawList->AddText({ pos.x, pos.y - GetTextLineHeight() }, 0xff000000, tmp);
			}

			if (IsItemActive() && IsMouseDragging(0)) {
				pos.x = window->StateStorage.GetFloat((ImGuiID)StorageValues::POINT_START_X, pos.x);
				pos.y = window->StateStorage.GetFloat((ImGuiID)StorageValues::POINT_START_Y, pos.y);
				pos += GetMouseDragDelta();
				pos.y -= drawOffset;
				ImVec2 v = invTransform(pos);

				p = v;
				changed = true;
			}
			PopID();

			SetCursorScreenPos(cursor_pos);
			return changed;
		};

		PushID(point_idx + 1);

		if (handlePoint(point, point_idx)) {
			data[point_idx * 2] = point.x;
			data[point_idx * 2 + 1] = point.y;
			if (data.size() / 2 > 3) {
				spline = tinyspline::BSpline(data.size() / 2);
				spline.setControlPoints(data);
			}
		}

		PopID();
	}

	if (spline.numControlPoints() > 0) {
		for (float i = 0.0f; i < 1.0f; i += detailStep) {
			if (i + detailStep >= 1.0f) {
				break;
			}
			std::vector<tinyspline::real> p0 = spline.eval(i).result();
			std::vector<tinyspline::real> p1 = spline.eval(i + detailStep).result();

			ImVec2 pos0 = transform({ static_cast<float>(p0[0]), static_cast<float>(p0[1]) });
			ImVec2 pos1 = transform({ static_cast<float>(p1[0]), static_cast<float>(p1[1]) });

			window->DrawList->AddLine(pos0, pos1, GetColorU32(ImGuiCol_PlotLinesHovered), 1.0f);
		}
	}

	SetCursorScreenPos(inner_bb.Min);

	InvisibleButton("bg", inner_bb.Max - inner_bb.Min);

	if (IsItemActive() && IsMouseDoubleClicked(0) && new_count) {
		ImVec2 mp = GetMousePos();
		ImVec2 new_p = invTransform(mp);

		data.push_back(new_p.x);
		data.push_back(new_p.y);

		if (data.size() / 2 > 3) {
			spline = tinyspline::BSpline(data.size() / 2);
			spline.setControlPoints(data);
		}

		++*new_count;
	}

	if (hovered_idx >= 0 && IsMouseDoubleClicked(0) && new_count && points_count > 2) {
		--*new_count;
		data.erase(data.begin() + hovered_idx);
		data.erase(data.begin() + hovered_idx);

		if (data.size() / 2 > 3) {
			spline = tinyspline::BSpline(data.size() / 2);
			spline.setControlPoints(data);
		}
	}

	if (hovered_point) {
		*hovered_point = hovered_idx;
	}

	EndChild();
	RenderText(ImVec2(frame_bb.Max.x + style.ItemInnerSpacing.x, inner_bb.Min.y), label);
	return changed_idx;
}

/*
virtual void RemoveInterval(int eId, int iId) override {
	if (eId < 0 || iId < 0) {
		return;
	}

	std::map<std::string, ANIMATION::PropType> prop;
	//for (auto& e : myItems[eId].intervalsValues[iId]) {
	auto& e = myItems[eId].intervalsValues[iId];
	prop[std::to_string(static_cast<int>(myItems[eId].info.id)) + e.first] = e.second;
	//}
	animation->delKeyFrameProp(myItems[eId].intervals[iId].first, prop);

	myItems[eId].intervals.erase(myItems[eId].intervals.begin() + iId);
	myItems[eId].intervalsValues.erase(myItems[eId].intervalsValues.begin() + iId);
}

virtual void AddInterval(int eId, int frame) override {
	if (eId < 0 || frame < 0) {
		return;
	}
	myItems[eId].intervals.push_back(std::make_pair(frame, frame));
	myItems[eId].intervalsValues.push_back(std::make_pair(myItems[eId].info.propName, myItems[eId].info.value));


	std::map<std::string, ANIMATION::PropType> prop;
	auto& e = myItems[eId].intervalsValues.back();
	//for (auto& e : myItems[eId].intervalsValues.back()) {

	prop[std::to_string(static_cast<int>(myItems[eId].info.id)) + e.first] = e.second;
	//}
	animation->delKeyFrameProp(myItems[eId].intervals.back().first, prop);
}

virtual void Add(int type) {
		auto& data = SequencerItemTypeNames[type];

		static int lineId = 0;
		myItems.push_back(MySequenceItem{ data, lineId++, {}, false, {} });

		//if (data.componentName == "Transform") {
			//addWrappersForComponent(*animation, selectObj->getComponent<ECS::TransformComponent>().value().get());
		//}
		std::visit(
			[&data, this](auto& arg) {
				addWrappersForComponent(*animation, data, *selectObj->getComponent<std::remove_reference_t<decltype(*arg)>>().get());
			},
			data.component);
	};

	//TODO: del from anim
	virtual void Del(int index) { myItems.erase(myItems.begin() + index); }

*/
namespace {
using Prop = IKIGAI::EDITOR::TimelineProperty;
IKIGAI::EDITOR::TimelineProperties AllObjPropsInAnimation;
IKIGAI::EDITOR::TimelineProperties ObjProps;

IKIGAI::SCENE_SYSTEM::Scene* timelineScene() {
	using namespace IKIGAI;
	if (!UTILS::ServiceManager::Check<SCENE_SYSTEM::SceneManager>()) {
		return nullptr;
	}
	auto& manager = UTILS::ServiceManager::Get<SCENE_SYSTEM::SceneManager>();
	return manager.hasCurrentScene() ? &manager.getCurrentScene() : nullptr;
}

bool bindTrackProperty(const IKIGAI::ANIMATION::TimelineAnimationTrackDescriptor& track, const std::string& trackKey, Prop& outProp) {
	if (track.componentName == "EVENT") {
		const auto objectId = IKIGAI::ECS::Entity(IKIGAI::ECS::Entity::ID(track.objectId < 0 ? 0 : track.objectId));
		outProp = Prop(track.objectName, objectId, "EVENT", "",
			IKIGAI::ANIMATION::AnimationProperty(
				trackKey, [](IKIGAI::ANIMATION::PropType val) { std::cout << "SEND EVENT" << std::get<std::string>(val) << std::endl; },
				[]() { return IKIGAI::ANIMATION::PropType { std::string {} }; }),
			IKIGAI::ANIMATION::PropType { std::string {} });
		return true;
	}

	auto* scene = timelineScene();
	if (!scene || track.objectId <= 0) {
		return false;
	}
	const auto id = IKIGAI::ECS::Entity(IKIGAI::ECS::Entity::ID(track.objectId));
	IKIGAI::ANIMATION::AnimationProperty binding;
	if (!scene->findObjectByID(id) || !IKIGAI::ECS::makeTimelineTrackBinder(scene->getWorld())(track, trackKey, binding)) {
		return false;
	}
	auto value = binding.get();
	outProp = Prop(track.objectName, id, track.componentName, track.propertyName, std::move(binding), std::move(value));
	return true;
}
} // namespace

namespace IKIGAI::EDITOR {
struct TimelineAnimationWindow::Preview {
	struct Player {
		UTILS::WeakPtr<ECS::PropertyAnimationComponent> component;
		double time = 0.;
		bool playing = false;
	};
	std::weak_ptr<void> lifetime;
	std::vector<Player> players;
	std::vector<std::pair<ANIMATION::AnimationProperty, ANIMATION::PropType>> originals;
	UTILS::WeakPtr<ECS::CameraComponent> camera;
	bool unavailable = false;
	std::unique_ptr<ECS::TimelineAudioPlayback> audio;
	std::unique_ptr<ECS::TimelineSkeletalPlayback> skeletal;
	std::string clipError;
	bool poseUnavailable = false;

	void bindClips(SCENE_SYSTEM::Scene& scene, const ANIMATION::Animation& animation) {
		skeletal.reset();
		poseUnavailable = false;
		clipError.clear();
		if (!animation.skeletalClips.empty()) {
			try {
				skeletal = std::make_unique<ECS::TimelineSkeletalPlayback>(scene, animation);
			} catch (const std::exception& error) {
				clipError = error.what();
			}
		}
	}

	Preview(SCENE_SYSTEM::Scene& scene, ANIMATION::Animation& animation, const std::string& path)
		: lifetime(scene.lifetime) {
		bindClips(scene, animation);
		for (auto& [name, binding] : animation.props) {
			if (!binding.isTimelineEventTrack()) {
				originals.emplace_back(binding, binding.get());
			}
		}
		// A paused player still owns its cut. Release the matching scene player while editing.
		for (auto& player : scene.getWorld().getComponentManager()->getComponentsArray<ECS::PropertyAnimationComponent>()) {
			auto* runtime = player.getRuntimeAnimation();
			if (player.obj->getScene() != &scene || !runtime || runtime->getStatus() == ANIMATION::AnimationBase::Status::STOP || path.empty()
				|| RESOURCES::FileSystem::normalizePath(player.getDescriptor().TimelinePath) != path) {
				continue;
			}
			players.push_back({ player.getWeak<ECS::PropertyAnimationComponent>(), runtime->curTime, player.isPlaying() });
			player.stop();
		}
	}

	void syncAudio(const ANIMATION::Animation& animation, bool seek = false) {
		const bool playing = animation.getStatus() == ANIMATION::AnimationBase::Status::PLAY;
		if (!audio && playing && !animation.audioClips.empty()) {
			audio = std::make_unique<ECS::TimelineAudioPlayback>(animation);
		}
		if (audio) {
			audio->sample(animation.curTime, playing, seek);
		}
	}

	void show(SCENE_SYSTEM::Scene& scene, const ANIMATION::Animation& animation) {
		poseUnavailable = skeletal && !skeletal->sample(animation.curTime);
		const auto index = animation.cameraCutIndex();
		if (camera && index && camera->obj->getIDInt() == animation.cameraCuts[*index].objectId && camera->obj->getIsActive()) {
			return;
		}
		if (camera) {
			scene.clearCameraOverride(camera->obj->getID());
			camera = nullptr;
		}
		unavailable = false;
		if (index) {
			const auto id = ECS::Entity(ECS::Entity::ID(animation.cameraCuts[*index].objectId));
			auto target = scene.getWorld().getComponentManager()->getComponent<ECS::CameraComponent>(id);
			if (target && scene.setCameraOverride(target->obj.get(), target)) {
				camera = std::move(target);
			}
			else {
				unavailable = true;
			}
		}
	}

	~Preview() {
		// Release preview resources before restoring the scene player's ownership.
		audio.reset();
		skeletal.reset();
		if (lifetime.expired()) {
			return;
		}
		if (camera && camera->obj->getScene()) {
			camera->obj->getScene()->clearCameraOverride(camera->obj->getID());
		}
		for (auto& [binding, value] : originals) {
			binding.set(value);
		}
		for (auto& player : players) {
			if (player.component && player.component->obj->getIsActive() && player.component->getRuntimeAnimation()) {
				player.component->seek(player.time);
				if (player.playing) {
					player.component->play();
				}
			}
		}
	}
};

TimelineAnimationWindow::TimelineAnimationWindow()
	: mAnimation(std::make_unique<ANIMATION::Animation>(100, 60, false)) { }

TimelineAnimationWindow::~TimelineAnimationWindow() = default;

void TimelineAnimationWindow::stopPreview() {
	if (!mPreview) {
		return;
	}
	mAnimation->stop();
	mCurrentFrame = 0;
	mPreview.reset();
}

void TimelineAnimationWindow::previewFrame(int frame) {
	auto* scene = timelineScene();
	if (!scene) {
		return;
	}
	if (!mPreview) {
		mPreview = std::make_unique<Preview>(*scene, *mAnimation, mResourcePath);
	}
	mCurrentFrame = std::clamp(frame, 0, mAnimation->framesCount - 1);
	mAnimation->pause();
	mAnimation->seek(mAnimation->frameToTime(mCurrentFrame));
	mPreview->syncAudio(*mAnimation, true);
	mPreview->show(*scene, *mAnimation);
}

void TimelineAnimationWindow::drawAssetPicker() {
	if (ImGui::Button("Open")) {
		ImGui::OpenPopup("Scene timelines");
	}
	if (ImGui::BeginPopup("Scene timelines")) {
		ImGui::TextDisabled("Timelines in this scene");
		bool found = false;
		if (auto* scene = timelineScene()) {
			for (auto& player : scene->getWorld().getComponentManager()->getComponentsArray<ECS::PropertyAnimationComponent>()) {
				if (player.obj->getScene() != scene) {
					continue;
				}
				const auto path = player.getDescriptor().TimelinePath;
				if (!path.empty()) {
					found = true;
					ImGui::PushID(player.obj->getIDInt());
					if (ImGui::Selectable(path.c_str(), mResourcePath == path)) {
						openResource(path);
					}
					ImGui::PopID();
				}
			}
		}
		if (!found) {
			ImGui::TextDisabled("No timeline assigned");
		}
		ImGui::EndPopup();
	}
}

void TimelineAnimationWindow::drawCameraCuts() {
	auto* scene = timelineScene();
	std::vector<CameraChoice> choices;
	if (scene) {
		for (auto& camera : scene->getWorld().getComponentManager()->getComponentsArray<ECS::CameraComponent>()) {
			if (camera.obj->getScene() == scene && !camera.obj->getName().starts_with("__")) {
				choices.push_back({ camera.obj->getIDInt(), camera.obj->getName() });
			}
		}
	}
	const auto edit = DrawCameraCutTrack(mAnimation->cameraCuts, mAnimation->framesCount, mCurrentFrame, choices);
	if (edit.changed) {
		markDirty();
	}
	if (edit.seek) {
		previewFrame(mCurrentFrame);
	}
	if (mPreview && mPreview->unavailable) {
		ImGui::TextDisabled("Preview camera unavailable. Check the camera and other active timelines.");
	}
}

void TimelineAnimationWindow::drawSkeletalClips() {
	auto* scene = timelineScene();
	std::vector<SkeletalChoice> actors;
	if (scene) {
		for (auto& skeleton : scene->getWorld().getComponentManager()->getComponentsArray<ECS::SkeletalComponent>()) {
			if (skeleton.obj->getScene() != scene || !skeleton.getSkeleton()) {
				continue;
			}
			auto animator = skeleton.obj->getComponent<ECS::SkeletalAnimationComponent>();
			auto path = animator ? animator->getStateGraph() : std::string {};
			actors.push_back({ skeleton.obj->getIDInt(), skeleton.obj->getName(), path.ends_with(".animation") ? path : std::string {} });
#if USE_PHYSICS_3D
			const auto body = skeleton.obj->getComponent<ECS::RagdollComponent>();
			actors.back().canRagdoll = body && !body->settings.StartSimulated && !body->settings.Definition.empty();
#endif
		}
	}
	auto& clips = mAnimation->skeletalClips;
	if (actors.empty() && clips.empty()) {
		return;
	}
	const auto edit = DrawSkeletalClipTrack(clips, mAnimation->framesCount, mCurrentFrame, actors);
	if (edit.changed) {
		markDirty();
		if (mPreview && scene) {
			mPreview->bindClips(*scene, *mAnimation);
		}
	}
	if (edit.seek || edit.changed) {
		previewFrame(mCurrentFrame);
	}
	if (mPreview && !mPreview->clipError.empty()) {
		ImGui::TextWrapped("Clip preview: %s", mPreview->clipError.c_str());
	}
	if (mPreview && mPreview->poseUnavailable) {
		ImGui::TextDisabled("Actor unavailable or pose already controlled.");
	}
}

void TimelineAnimationWindow::drawAudioClips() {
	auto& clips = mAnimation->audioClips;
	const auto edit = mAudioTrack.draw(clips, mAnimation->framesCount, mCurrentFrame);
	if (edit.changed || edit.volumeChanged) {
		markDirty();
	}
	if (mPreview && mPreview->audio) {
		if (edit.changed) {
			mPreview->audio.reset();
		}
		else if (edit.volumeChanged) {
			const auto index = *edit.volumeChanged;
			mPreview->audio->setVolume(index, clips[index].volume);
		}
	}
	if (edit.seek || edit.changed) {
		previewFrame(mCurrentFrame);
	}
}
} // namespace IKIGAI::EDITOR

void IKIGAI::EDITOR::TimelineAnimationWindow::markDirty() {
	mDirty = true;
}

void IKIGAI::EDITOR::TimelineAnimationWindow::openResource(const std::string& path) {
	if (path.empty()) {
		return;
	}
	std::string normalized;
	ANIMATION::TimelineAnimationDescriptor desc;
	try {
		normalized = RESOURCES::FileSystem::normalizePath(path);
		auto loaded = UTILS::JsonDetail::ReadResolvedJson(normalized, nullptr);
		if (loaded.isErr()) {
			LOG_ERROR << "TimelineAnimationWindow: failed to load " << normalized << ": " << loaded.unwrapErr().text;
			return;
		}
		desc = DATA::readDescriptor<ANIMATION::TimelineAnimationDescriptor>(loaded.unwrap());
		if (desc.FPS < 1 || desc.framesCount < 1 || desc.FPS > std::numeric_limits<int>::max() / 2
			|| desc.framesCount > std::numeric_limits<int>::max() / 2) {
			throw std::invalid_argument("Expected a positive frame count and FPS in the editor range");
		}
		desc.validateCameraCuts();
		desc.validateSkeletalClips();
		desc.validateAudioClips();
	} catch (const std::exception& error) {
		LOG_ERROR << "TimelineAnimationWindow: failed to load " << path << ": " << error.what();
		return;
	}
	fromDescriptor(desc);
	mResourcePath = normalized;
	mDirty = false;
}

bool IKIGAI::EDITOR::TimelineAnimationWindow::saveToFile(const std::string& path) {
	if (path.empty()) {
		return false;
	}
	try {
		const auto normalized = RESOURCES::FileSystem::normalizePath(path);
		auto desc = toDescriptor();
		desc.validateCameraCuts();
		desc.validateSkeletalClips();
		desc.validateAudioClips();
		auto jsonRes = UTILS::ToJsonStr(desc, 2);
		if (jsonRes.isErr()) {
			LOG_ERROR << "TimelineAnimationWindow: failed to serialize " << normalized << ": " << jsonRes.unwrapErr().text;
			return false;
		}
		RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().writeTextAtomic(normalized, jsonRes.unwrap()).get();
		mResourcePath = normalized;
		mDirty = false;
		return true;
	} catch (const std::exception& error) {
		LOG_ERROR << "TimelineAnimationWindow: cannot save " << path << ": " << error.what();
		return false;
	}
}

std::shared_ptr<IKIGAI::ECS::Object> selectObject;
void getObjectProps() {
	if (!IKIGAI::EDITOR::EditorRender::GlobalState.mSelectObject) {
		selectObject = nullptr;
		return;
	}
	if (selectObject == IKIGAI::EDITOR::EditorRender::GlobalState.mSelectObject) {
		return;
	}
	selectObject = IKIGAI::EDITOR::EditorRender::GlobalState.mSelectObject;
	ObjProps.clear();

	const auto objId = selectObject->getID();
	const auto objName = selectObject->getName();

	auto* manager = selectObject->getWorld().getComponentManager();
	auto components = manager->getComponents<IKIGAI::ECS::ComponentBase>(objId);
	for (auto& component : components) {
		IKIGAI::EDITOR::collectTimelineProperties(objName, objId, component, ObjProps);
	}

	Prop eventProp("", IKIGAI::ECS::Object::Id(IKIGAI::ECS::Object::Id::ID(0)), "EVENT", "",
		IKIGAI::ANIMATION::AnimationProperty(
			objName + "EVENT", [](IKIGAI::ANIMATION::PropType val) { std::cout << "SEND EVENT" << std::get<std::string>(val) << std::endl; },
			[]() { return ""; }),
		std::string());

	ObjProps[objName + "EVENT"] = eventProp;
}

IKIGAI::ANIMATION::TimelineAnimationDescriptor IKIGAI::EDITOR::TimelineAnimationWindow::toDescriptor() const {
	IKIGAI::ANIMATION::TimelineAnimationDescriptor desc;

	desc.isLooped = mAnimation->getLooped();
	desc.framesCount = mAnimation->getFrameCount();
	desc.FPS = mAnimation->getFPS();
	desc.cameraCuts = mAnimation->cameraCuts;
	desc.skeletalClips = mAnimation->skeletalClips;
	desc.audioClips = mAnimation->audioClips;
	desc.tracks = mAnimation->trackDescriptors;

	for (auto& track : AllObjPropsInAnimation) {
		if (desc.tracks.contains(track.first)) {
			continue;
		}
		desc.tracks[track.first] = IKIGAI::ANIMATION::TimelineAnimationTrackDescriptor {
			track.second.objName,
			static_cast<int>(track.second.objId.getUniqueId()),
			track.second.componentName,
			track.second.propertyName,
		};
	}

	for (const auto& frames : mAnimation->fastAccess) {
		if (!desc.tracks.contains(frames.first)) {
			continue;
		}
		const auto& segments = mAnimation->segmentInterpolation.at(frames.first);
		for (auto frame : frames.second) {
			const auto interpolation = segments.contains(frame) ? segments.at(frame) : ANIMATION::InterpolationType::CUSTOM;
			desc.trackFrames[frames.first].push_back(ANIMATION::TimelineAnimationFrameDescriptor {
				frame, mAnimation->frames[frame][frames.first], interpolation, mAnimation->curves[frames.first][frame] });
		}
	}

	return desc;
}

void IKIGAI::EDITOR::TimelineAnimationWindow::fromDescriptor(const IKIGAI::ANIMATION::TimelineAnimationDescriptor& desc) {
	stopPreview();
	auto* scene = timelineScene();
	mBoundScene = scene ? scene->lifetime : nullptr;
	mCurrentFrame = 0;
	AllObjPropsInAnimation.clear();
	ObjProps.clear();
	selectObject.reset();
	mAnimation
		= std::make_unique<ANIMATION::Animation>(static_cast<unsigned int>(desc.framesCount), static_cast<unsigned int>(desc.FPS), desc.isLooped);
	mAnimation->cameraCuts = desc.cameraCuts;
	mAnimation->skeletalClips = desc.skeletalClips;
	mAnimation->audioClips = desc.audioClips;
	mAudioTrack = {};
	mAnimation->trackDescriptors = desc.tracks;

	for (const auto& track : desc.tracks) {
		Prop prop;
		if (!bindTrackProperty(track.second, track.first, prop)) {
			LOG_ERROR << "TimelineAnimationWindow: could not bind track '" << track.first << "' (object '" << track.second.objectName
					  << "', component '" << track.second.componentName << "', property '" << track.second.propertyName << "')";
			continue;
		}
		ObjProps[track.first] = prop;
		AllObjPropsInAnimation[track.first] = prop;
		mAnimation->addProperty(prop.animProp);
	}

	for (const auto& frames : desc.trackFrames) {
		for (const auto& frame : frames.second) {
			if (!mAnimation->hasFrameForProperty(frame.frame, frames.first)) {
				std::map<std::string, ANIMATION::PropType> prop;
				prop[frames.first] = frame.value;
				mAnimation->addKeyFrameMerge(frame.frame, prop);
				mAnimation->curves[frames.first][frame.frame] = frame.curve;
				mAnimation->setSegmentInterpolation(frames.first, frame.frame, frame.curveType);
			}
		}
	}
}

void IKIGAI::EDITOR::TimelineAnimationWindow::draw() {
	if (!mAnimation) {
		return;
	}

	// if (CurveEditorExt("##curve2", values2_, {ImGui::GetContentRegionAvail().x, 150}, flags, 10.0f, &new_count, nullptr, &hovered_point,
	//	{0, 1}, {-2, 2}
	//	)) {
	//	coutn = new_count;
	// }
	auto* scene = timelineScene();
	if (mPreview && (!scene || mPreview->lifetime.lock() != scene->lifetime)) {
		stopPreview();
	}
	if (scene && mBoundScene.lock() != scene->lifetime) {
		// Component handles belong to one scene. Rebind the in-memory edits on reload.
		fromDescriptor(toDescriptor());
	}
	ImGui::SetNextWindowSize({ 820.f, 380.f }, ImGuiCond_FirstUseEver);
	if (!ImGui::Begin("Timeline Animation")) {
		stopPreview();
		ImGui::End();
		return;
	}
	if (mPreview && mAnimation->getStatus() == ANIMATION::AnimationBase::Status::PLAY) {
		const auto dt = ImGui::GetIO().DeltaTime;
		const bool wrapped = mAnimation->getLooped() && mAnimation->curTime + dt >= mAnimation->getDurationSeconds();
		mAnimation->update(dt);
		if (mAnimation->getStatus() == ANIMATION::AnimationBase::Status::STOP) {
			stopPreview();
		}
		else {
			mCurrentFrame = std::clamp(static_cast<int>(mAnimation->curTime * mAnimation->FPS), 0, mAnimation->framesCount - 1);
			mPreview->syncAudio(*mAnimation, wrapped);
			mPreview->show(*scene, *mAnimation);
		}
	}
	drawAssetPicker();
	ImGui::SameLine();
	if (!mResourcePath.empty()) {
		ImGui::Text("%s%s", mResourcePath.c_str(), mDirty ? " *" : "");
	}
	else {
		ImGui::TextUnformatted(mDirty ? "Untitled *" : "Untitled");
	}
	// Neo sequencer uses integer frame indices in [0, frameCount). Duration in seconds is frameCount / FPS; key time = frame / FPS.
	ImGui::PushItemWidth(68);
	int maxFrame = static_cast<int>(mAnimation->getFrameCount());
	int minimumCount = mAnimation->cameraCuts.empty() ? 1 : mAnimation->cameraCuts.back().frame + 1;
	for (const auto& clip : mAnimation->skeletalClips) {
		minimumCount = std::max(minimumCount, clip.endFrame);
	}
	for (const auto& clip : mAnimation->audioClips) {
		minimumCount = std::max(minimumCount, clip.endFrame);
	}
	if (ImGui::DragInt("Frames", &maxFrame, 1.f, minimumCount, std::numeric_limits<int>::max() / 2, "%d", ImGuiSliderFlags_AlwaysClamp)) {
		mAnimation->setFrameCount(static_cast<unsigned>(maxFrame));
		mCurrentFrame = std::min(mCurrentFrame, maxFrame - 1);
		if (mPreview) {
			previewFrame(mCurrentFrame);
		}
		markDirty();
	}
	ImGui::SameLine();

	int fps = static_cast<int>(mAnimation->getFPS());
	if (ImGui::DragInt("FPS", &fps, 1.f, 1, 1000, "%d", ImGuiSliderFlags_AlwaysClamp)) {
		mAnimation->setFPS(static_cast<unsigned>(fps));
		if (mPreview) {
			mPreview->audio.reset();
			mPreview->bindClips(*scene, *mAnimation);
			previewFrame(mCurrentFrame);
		}
		markDirty();
	}
	ImGui::SameLine();
	if (mAnimation->getFPS() > 0) {
		ImGui::Text("Duration: %.2f s", static_cast<float>(mAnimation->getFrameCount()) / static_cast<float>(mAnimation->getFPS()));
	}
	ImGui::SameLine();

	bool isLooped = mAnimation->getLooped();
	if (ImGui::Checkbox("Loop", &isLooped)) {
		mAnimation->setLooped(isLooped);
		markDirty();
	}
	ImGui::SameLine();

	static bool isCurve = false;
	if (ImGui::Checkbox("Curve", &isCurve)) { }
	ImGui::BeginDisabled(!scene);
	const bool playing = mAnimation->getStatus() == ANIMATION::AnimationBase::Status::PLAY;
	if (ImGui::Button(playing ? "Pause" : "Play")) {
		if (playing) {
			mAnimation->pause();
		}
		else {
			if (!mPreview) {
				previewFrame(mCurrentFrame);
			}
			mAnimation->play();
		}
		mPreview->syncAudio(*mAnimation);
	}
	ImGui::SameLine();
	if (ImGui::Button("Stop")) {
		stopPreview();
	}
	ImGui::SameLine();
	if (ImGui::DragInt("Frame", &mCurrentFrame, 1.f, 0, maxFrame - 1, "%d", ImGuiSliderFlags_AlwaysClamp)) {
		previewFrame(mCurrentFrame);
	}
	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Save")) {
		if (mResourcePath.empty()) {
			ImGui::OpenPopup("Save timeline animation");
		}
		else {
			saveToFile(mResourcePath);
		}
	}
	ImGui::SameLine();

	if (ImGui::Button("Save As")) {
		ImGui::OpenPopup("Save timeline animation");
	}
	ImGui::SameLine();

	if (ImGui::Button("New")) {
		stopPreview();
		mCurrentFrame = 0;
		mAnimation = std::make_unique<ANIMATION::Animation>(100, 60, false);
		mAudioTrack = {};
		AllObjPropsInAnimation.clear();
		mResourcePath.clear();
		mDirty = false;
	}

	// Always center this window when appearing
	ImVec2 center = ImGui::GetMainViewport()->GetCenter();
	ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

	if (ImGui::BeginPopupModal("Save timeline animation", NULL, ImGuiWindowFlags_AlwaysAutoResize)) {
		static std::string name = "newAnimation";

		ImGui::Text("VFS path (e.g. /animations/myAnim.trackanim)");
		ImGui::InputText("#animName", &name);

		ImGui::Separator();

		if (ImGui::Button("OK", ImVec2(120, 0))) {
			if (!name.empty()) {
				auto path = name;
				if (path.find('/') == std::string::npos) {
					path = "/animations/" + path;
				}
				if (!path.ends_with(".trackanim") && !path.ends_with(".json")) {
					path += ".trackanim";
				}
				if (saveToFile(path)) {
					ImGui::CloseCurrentPopup();
				}
			}
		}
		ImGui::SetItemDefaultFocus();
		ImGui::SameLine();
		if (ImGui::Button("Cancel", ImVec2(120, 0))) {
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}

	ImGui::PopItemWidth();
	drawCameraCuts();
	drawSkeletalClips();
	drawAudioClips();
	getObjectProps();

	// Add line
	std::string comboLabel;
	int itemCurrentIndex = -1;
	std::string selectedPropName;
	if (ImGui::BeginCombo("Add", comboLabel.c_str(), ImGuiComboFlags_NoPreview)) {
		int n = 0;
		for (auto& obj : ObjProps) {
			const bool isSelected = (itemCurrentIndex == n);
			if (ImGui::Selectable(obj.first.c_str(), isSelected)) {
				itemCurrentIndex = n;
				selectedPropName = obj.first;
			}
			if (isSelected) {
				ImGui::SetItemDefaultFocus();
			}
			n++;
		}
		ImGui::EndCombo();
	}
	if (itemCurrentIndex >= 0) {
		const auto propIt = ObjProps.find(selectedPropName);
		if (propIt != ObjProps.end()) {
			mAnimation->addProperty(propIt->second.animProp);
			AllObjPropsInAnimation[selectedPropName] = propIt->second;
			markDirty();
		}

		itemCurrentIndex = -1;
		selectedPropName.clear();
	}

	static std::optional<std::string> lineSelected;

	static std::optional<int> frameToEdit;
	static std::optional<std::string> lineToEdit;
	if (!isCurve) {
		const auto previousFrame = mCurrentFrame;
		int32_t startFrame = 0;
		if (ImGui::BeginNeoSequencer("#Sequencer", &mCurrentFrame, &startFrame, &maxFrame, { 0, 0 },
				ImGuiNeoSequencerFlags_EnableSelection | ImGuiNeoSequencerFlags_Selection_EnableDragging
					| ImGuiNeoSequencerFlags_Selection_EnableDeletion)) {

			// Yet group not support
			// if (ImGui::BeginNeoGroup("Transform", &transformOpen)) {
			// ImGui::EndNeoGroup();
			//}

			std::optional<std::string> lineToDelete;
			std::optional<int> frameToDelete;

			lineSelected = std::nullopt;
			auto& lines = mAnimation->props;
			for (auto& line : lines) {
				bool needDeleteLine = false;
				bool isSelected = false;
				if (ImGui::BeginNeoTimelineEx(line.first.c_str(), nullptr, ImGuiNeoTimelineFlags_None, &needDeleteLine, &isSelected)) {
					for (auto&& v : mAnimation->frames) {
						static std::map<std::string, int> frames;
						frames[line.first + std::to_string(v.first)] = v.first;
						// TODO: problem with moving frames
						if (v.second.contains(line.first)) { // Delete frame event
							int frameAction = ImGui::NeoKeyframe(&frames[line.first + std::to_string(v.first)]);

							if (frames[line.first + std::to_string(v.first)] != v.first) {
								mAnimation->moveFrameInTrack(line.first, v.first, frames[line.first + std::to_string(v.first)]);
								markDirty();
							}

							if (frameAction == 1) {
								std::cout << "Delete frame: " << frames[line.first + std::to_string(v.first)] << " in line: " << line.first
										  << std::endl;
								frameToDelete = frames[line.first + std::to_string(v.first)];
							}
							if (frameAction == 2) {
								// edit
								frameToEdit = frames[line.first + std::to_string(v.first)];
								lineToEdit = line.first;
							}
						}
					}

					if (frameToDelete) { // Delete frame from line
						mAnimation->delKeyFrameProp(frameToDelete.value(), line.first);
						frameToDelete = std::nullopt;
						markDirty();
					}

					const auto addFrameData = GetAddFrame(); // Add frame to line
					if (addFrameData.y >= 0 && addFrameData.x >= 0) {
						std::cout << "Add frame" << addFrameData.x << " " << addFrameData.y << std::endl;

						if (!mAnimation->hasFrameForProperty(addFrameData.y, line.first)) {
							std::map<std::string, ANIMATION::PropType> prop;
							prop[line.first] = AllObjPropsInAnimation.at(line.first).defaultValue;
							mAnimation->addKeyFrameMerge(static_cast<int>(addFrameData.y), prop);
							markDirty();
						}
					}

					if (needDeleteLine) { // Delete line event
						std::cout << "Delete line: " << line.first << std::endl;
						lineToDelete = line.first;
					}

					if (isSelected) {
						lineSelected = line.first;
					}

					ImGui::EndNeoTimeLine();
				}
			}

			if (lineToDelete) { // Delete line
				mAnimation->delProperty(lineToDelete.value());
				mAnimation->trackDescriptors.erase(lineToDelete.value());
				AllObjPropsInAnimation.erase(lineToDelete.value());
				lineToDelete = std::nullopt;
				markDirty();
			}

			ImGui::EndNeoSequencer();
		}
		if (mCurrentFrame != previousFrame) {
			previewFrame(mCurrentFrame);
		}
	}
	else {
		static tinyspline::BSpline spline;
		static std::vector<tinyspline::real> data = { 0.0, 0.0, 10.0, 10.0 };
		static int hovered_point = -1;
		static int new_count = 0;
		int flags = (int)CurveEditorFlags::SHOW_GRID;
		if (SplineEditorExt("SPLINE", spline, data, 0.05f, { ImGui::GetContentRegionAvail().x, 250 }, flags, &new_count, nullptr, &hovered_point)) { }

		// if (!lineSelected) {
		//	ImGui::Text("Track not selected");
		// }
		// else {
		//	if (!mAnimation->curves[lineSelected.value()].empty()) {
		//		int hovered_point = -1;
		//		int new_count = 0;
		//		int flags = (int)CurveEditorFlags::SHOW_GRID | (int)CurveEditorFlags::NO_MOVE_X | (int)CurveEditorFlags::NO_DELETE |
		//(int)CurveEditorFlags::NO_ADD; 		float maxX = mAnimation->getFrameCount();
		//
		//		static std::vector<ANIMATION::Curve> values2_ = {
		//			ANIMATION::Curve({0, 0}, {1, 1}, {-1, 0}, {1, 0}),
		//			ANIMATION::Curve({1, 1}, {1, 1}, {-1, 0}, {1, 0})
		//		};
		//
		//		if (CurveEditorExt("curve", mAnimation->curves[lineSelected.value()],
		//			{ImGui::GetContentRegionAvail().x, 150},
		//			flags,
		//			10.0f,
		//			&new_count, nullptr, &hovered_point,
		//			{0, maxX}, {0, 1})) {
		//
		//
		//		}
		//	}
		// }
	}

	// Edit frame
	if (frameToEdit && lineToEdit) {
		if (mAnimation->frames.contains(frameToEdit.value())) {
			auto frame = frameToEdit.value();
			if (mAnimation->frames[frame].contains(lineToEdit.value())) {
				auto line = lineToEdit.value();

				auto& prop = mAnimation->frames[frame][line];

				std::visit(
					[&line](auto&& arg) {
						using T = std::decay_t<decltype(arg)>;
						if constexpr (std::is_same_v<T, bool>) {
							if (ImGui::Checkbox(line.c_str(), &arg)) { }
						}
						else if constexpr (std::is_same_v<T, int>) {
							if (ImGui::DragInt(line.c_str(), &arg)) { }
						}
						else if constexpr (std::is_same_v<T, float>) {
							if (ImGui::DragFloat(line.c_str(), &arg)) { }
						}
						else if constexpr (std::is_same_v<T, MATH::Vector2f>) {
							std::array<float, 2> data = { arg.x, arg.y };
							if (ImGui::DragFloat2(line.c_str(), data.data())) {
								arg.x = data[0];
								arg.y = data[1];
							}
						}
						else if constexpr (std::is_same_v<T, MATH::Vector3f>) {
							std::array<float, 3> data = { arg.x, arg.y, arg.z };
							if (ImGui::DragFloat3(line.c_str(), data.data())) {
								arg.x = data[0];
								arg.y = data[1];
								arg.z = data[2];
							}
						}
						else if constexpr (std::is_same_v<T, MATH::Vector4f>) {
							std::array<float, 4> data = { arg.x, arg.y, arg.z, arg.w };
							if (ImGui::DragFloat4(line.c_str(), data.data())) {
								arg.x = data[0];
								arg.y = data[1];
								arg.z = data[2];
								arg.w = data[3];
							}
						}
						else if constexpr (std::is_same_v<T, std::string>) {
							if (ImGui::InputText(line.c_str(), &arg)) { }
						}
					},
					prop);

				auto& curve = mAnimation->curves[line][frame];

				float v[5] = { curve.mLeftTangent.x, curve.mLeftTangent.y, curve.mRightTangent.x, curve.mRightTangent.y };
				if (Bezier("Curve", v)) {
					mAnimation->setSegmentInterpolation(line, frame, ANIMATION::InterpolationType::CUSTOM);
					markDirty();
					curve.mLeftTangent = { v[0], v[1] };
					curve.mRightTangent = { v[2], v[3] };
				}
			}
		}
	}

	ImGui::End();
}
#endif
