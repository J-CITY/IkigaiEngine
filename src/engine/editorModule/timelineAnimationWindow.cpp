#ifdef USE_EDITOR
#define IMGUI_DEFINE_MATH_OPERATORS
#endif
#include "timelineAnimationWindow.h"
#if USE_JSON_VIEWS && !defined(OCULUS)
#include "imguiViewsModule/viewHost.h"
#endif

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
#include "misc/cpp/imgui_stdlib.h"
#include "renderModule/backends/gl/materialGl.h"
#include "resourceModule/materialManager.h"

#include "editorModule/imguiHelper/imguiWidgets.h"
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
			window->DrawList->AddLine(a, b, GetColorU32(ImGuiCol_Border));
			char buf[64];
			if (exp > 0) {
				ImFormatString(buf, sizeof(buf), " %d", int(x + i * step_x));
			}
			else {
				ImFormatString(buf, sizeof(buf), " %.2f", x + i * step_x);
			}
			window->DrawList->AddText(b, GetColorU32(ImGuiCol_Text, .75f), buf);
		}

		frexp(height / 5, &exp);
		float step_y = (float)ldexp(1.0, exp);
		int cell_rows = int(height / step_y);

		float y = step_y * int(from_y / step_y);
		for (int i = -1; i < cell_rows + 2; ++i) {
			ImVec2 a = transform({ from_x, y + i * step_y });
			ImVec2 b = transform({ from_x + width, y + i * step_y });
			window->DrawList->AddLine(a, b, GetColorU32(ImGuiCol_Border));
			char buf[64];
			if (exp > 0) {
				ImFormatString(buf, sizeof(buf), " %d", int(y + i * step_y));
			}
			else {
				ImFormatString(buf, sizeof(buf), " %.2f", y + i * step_y);
			}
			window->DrawList->AddText(a, GetColorU32(ImGuiCol_Text, .75f), buf);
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
				window->DrawList->AddText({ pos.x, pos.y - GetTextLineHeight() }, GetColorU32(ImGuiCol_Text), tmp);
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
			window->DrawList->AddLine(a, b, GetColorU32(ImGuiCol_Border));
			char buf[64];
			if (exp > 0) {
				ImFormatString(buf, sizeof(buf), " %d", int(x + i * step_x));
			}
			else {
				ImFormatString(buf, sizeof(buf), " %.2f", x + i * step_x);
			}
			window->DrawList->AddText(b, GetColorU32(ImGuiCol_Text, .75f), buf);
		}

		frexp(height / 5, &exp);
		float step_y = (float)ldexp(1.0, exp);
		int cell_rows = int(height / step_y);

		float y = step_y * int(from_y / step_y);
		for (int i = -1; i < cell_rows + 2; ++i) {
			ImVec2 a = transform({ from_x, y + i * step_y });
			ImVec2 b = transform({ from_x + width, y + i * step_y });
			window->DrawList->AddLine(a, b, GetColorU32(ImGuiCol_Border));
			char buf[64];
			if (exp > 0) {
				ImFormatString(buf, sizeof(buf), " %d", int(y + i * step_y));
			}
			else {
				ImFormatString(buf, sizeof(buf), " %.2f", y + i * step_y);
			}
			window->DrawList->AddText(a, GetColorU32(ImGuiCol_Text, .75f), buf);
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
				window->DrawList->AddText({ pos.x, pos.y - GetTextLineHeight() }, GetColorU32(ImGuiCol_Text), tmp);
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
using Json = nlohmann::json;
constexpr auto viewPath = "/ui/windows/animation-editor.json";
constexpr auto windowTitle = "Animation Editor###json-view/animation_editor";
IKIGAI::SCENE_SYSTEM::Scene* timelineScene() {
	using namespace IKIGAI;
	if (!UTILS::ServiceManager::Check<SCENE_SYSTEM::SceneManager>()) {
		return nullptr;
	}
	auto& manager = UTILS::ServiceManager::Get<SCENE_SYSTEM::SceneManager>();
	return manager.isAuthoring() && !manager.isEditingLocked() && manager.hasCurrentScene() ? &manager.getCurrentScene() : nullptr;
}

}
namespace IKIGAI::EDITOR {
struct TimelineAnimationWindow::Preview {
	struct Player {
		UTILS::WeakPtr<ECS::PropertyAnimationComponent> component;
		double time = 0.;
		bool playing = false;
	};
	std::weak_ptr<void> lifetime;
	SCENE_SYSTEM::Scene& owner;
	std::weak_ptr<ECS::Object> suspended;
	void releaseCamera() {
		if (camera) {
			owner.clearCameraOverride(camera->obj->getID());
			camera = nullptr;
		}
		if (!suspended.expired() && owner.editorCamera.expired()) {
			owner.editorCamera = suspended;
		}
		suspended.reset();
	}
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
		: lifetime(scene.lifetime)
		, owner(scene) {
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

	void restoreProperties() {
		for (auto& [binding, value] : originals) {
			binding.set(value);
		}
	}

	void show(SCENE_SYSTEM::Scene& scene, const ANIMATION::Animation& animation) {
		poseUnavailable = skeletal && !skeletal->sample(animation.curTime);
		const auto index = animation.cameraCutIndex();
		if (camera && index && camera->obj->getIDInt() == animation.cameraCuts[*index].objectId && camera->obj->getIsActive()) {
			return;
		}
		releaseCamera();
		unavailable = false;
		if (index) {
			const auto id = ECS::Entity(ECS::Entity::ID(animation.cameraCuts[*index].objectId));
			auto target = scene.getWorld().getComponentManager()->getComponent<ECS::CameraComponent>(id);
			if (target && scene.setCameraOverride(target->obj.get(), target)) {
				suspended = scene.editorCamera;
				scene.editorCamera.reset();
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
		releaseCamera();
		restoreProperties();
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

void TimelineAnimationWindow::drawAssetPicker() {
	if (ImGui::Button("Scene timelines")) {
		ImGui::OpenPopup("##scene_timelines");
	}
	if (ImGui::BeginPopup("##scene_timelines")) {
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
					if (ImGui::Selectable(path.c_str(), mDocument.path() == path)) {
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
	const auto edit = DrawCameraCutTrack(mDraft.cameraCuts, static_cast<int>(mDraft.framesCount), mCurrentFrame, choices);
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
	auto& clips = mDraft.skeletalClips;
	if (actors.empty() && clips.empty()) {
		return;
	}
	const auto edit = DrawSkeletalClipTrack(clips, static_cast<int>(mDraft.framesCount), mCurrentFrame, actors);
	if (edit.changed) {
		markDirty();
	}
	if (edit.seek) {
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
	auto& clips = mDraft.audioClips;
	const auto edit = mAudioTrack.draw(clips, static_cast<int>(mDraft.framesCount), mCurrentFrame);
	if (edit.changed || edit.volumeChanged) {
		markDirty();
	}
	if (edit.seek) {
		previewFrame(mCurrentFrame);
	}
}

TimelineAnimationWindow::TimelineAnimationWindow() {
	mDocument.reset({}, serde::serialize<Json>(mDraft), std::string {});
}
TimelineAnimationWindow::~TimelineAnimationWindow() = default;

bool TimelineAnimationWindow::isPreviewing() const {
	return mPreview != nullptr;
}

void TimelineAnimationWindow::stopPreview() {
	mPreview.reset();
	mAnimation.reset();
	const auto* range = selectedRange();
	mCurrentFrame = range ? range->startFrame : 0;
}
void TimelineAnimationWindow::previewFrame(int frame) {
	auto* scene = timelineScene();
	if (mPreview && (mPreview->lifetime.expired() || &mPreview->owner != scene)) {
		stopPreview();
	}
	mCurrentFrame = std::clamp(frame, 0, static_cast<int>(mDraft.framesCount) - 1);
	if (!scene) {
		return;
	}
	if (!mPreview) {
		auto filtered = mDraft;
		auto binder = ECS::makeTimelineTrackBinder(scene->getWorld());
		// Do not fire gameplay events or discard unresolved bindings from the editable document.
		std::erase_if(filtered.tracks, [&](const auto& entry) {
			const auto& [name, track] = entry;
			ANIMATION::AnimationProperty binding;
			const auto& keys = mDraft.trackFrames.at(name);
			return track.componentName == "EVENT" || keys.empty() || track.objectId <= 0
				|| !scene->findObjectByID(ECS::Entity(ECS::Entity::ID(track.objectId))) || !binder(track, name, binding)
				|| binding.get().index() != keys.front().value.index();
		});
		mAnimation = ANIMATION::Animation::createFromDescriptor(filtered, binder);
		mPreview = std::make_unique<Preview>(*scene, *mAnimation, mDocument.path());
		if (!mSelectedRange.empty()) {
			mAnimation->selectPlaybackRange(mSelectedRange);
		}
	}
	mAnimation->pause();
	mPreview->restoreProperties();
	mAnimation->seek(mAnimation->frameToTime(mCurrentFrame));
	mPreview->syncAudio(*mAnimation, true);
	mPreview->show(*scene, *mAnimation);
}
void TimelineAnimationWindow::togglePlay() {
	if (!mPreview) {
		previewFrame(mCurrentFrame);
	}
	if (!mPreview) {
		mStatus = "Open a scene for playback";
		return;
	}
	if (mAnimation->getStatus() == ANIMATION::AnimationBase::Status::PLAY) {
		mAnimation->pause();
	}
	else {
		if (mAnimation->curTime < mAnimation->playbackStartSeconds() || mAnimation->curTime >= mAnimation->playbackEndSeconds()) {
			jumpToRangeStart();
			if (!mPreview) {
				return;
			}
		}
		mAnimation->play();
	}
	mPreview->syncAudio(*mAnimation, true);
}
void TimelineAnimationWindow::tickPreview() {
	if (!mPreview) {
		return;
	}
	auto* scene = timelineScene();
	if (mPreview->lifetime.expired() || &mPreview->owner != scene) {
		stopPreview();
		return;
	}
	if (mAnimation->getStatus() != ANIMATION::AnimationBase::Status::PLAY) {
		return;
	}
	const auto dt = ImGui::GetIO().DeltaTime;
	const bool wrapped = mAnimation->willWrap(dt);
	if (wrapped) {
		mPreview->restoreProperties();
	}
	mAnimation->update(dt);
	if (mAnimation->getStatus() == ANIMATION::AnimationBase::Status::STOP) {
		stopPreview();
		return;
	}
	mCurrentFrame = std::clamp(static_cast<int>(mAnimation->curTime * mAnimation->FPS), 0, mAnimation->framesCount - 1);
	if (const auto* range = selectedRange()) {
		mCurrentFrame = std::clamp(mCurrentFrame, range->startFrame, range->endFrame - 1);
	}
	mPreview->syncAudio(*mAnimation, wrapped);
	mPreview->show(*scene, *mAnimation);
}

const ANIMATION::TimelineRangeDescriptor* TimelineAnimationWindow::selectedRange() const {
	const auto range = std::ranges::find_if(mDraft.ranges, [this](const auto& entry) { return entry.name == mSelectedRange; });
	return range != mDraft.ranges.end() ? &*range : nullptr;
}

void TimelineAnimationWindow::jumpToRangeStart() {
	const auto* range = selectedRange();
	previewFrame(range ? range->startFrame : 0);
}

void TimelineAnimationWindow::addRange() {
	std::string name;
	for (std::size_t index = 1;; ++index) {
		name = "Range " + std::to_string(index);
		if (std::ranges::none_of(mDraft.ranges, [&](const auto& range) { return range.name == name; })) {
			break;
		}
	}
	const int frameCount = static_cast<int>(mDraft.framesCount);
	const int start = std::clamp(mCurrentFrame, 0, frameCount - 1);
	mDraft.ranges.push_back({ name, start, frameCount });
	mSelectedRange = std::move(name);
	markDirty();
	jumpToRangeStart();
}

void TimelineAnimationWindow::removeRange() {
	if (!selectedRange()) {
		return;
	}
	std::erase_if(mDraft.ranges, [this](const auto& range) { return range.name == mSelectedRange; });
	mSelectedRange.clear();
	markDirty();
}

void TimelineAnimationWindow::markDirty() {
	unsigned gesture = ImGui::GetCurrentContext() ? ImGui::GetActiveID() : 0;
	// The legacy Bezier canvas uses mouse dragging without an active ImGui item.
	if (!gesture && ImGui::GetCurrentContext() && ImGui::IsMouseDown(0)) {
		gesture = ImGui::GetID("##curveGesture");
	}
	mDocument.record(serde::serialize<Json>(mDraft), gesture);
	if (mPreview) {
		int frame = mCurrentFrame;
		stopPreview();
		previewFrame(frame);
	}
}
void TimelineAnimationWindow::show() {
	mIsOpen = true;
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (mHost) {
		auto it = mHost->store.windows.find(viewPath);
		if (it != mHost->store.windows.end() && it->second.instance) {
			it->second.instance->open = true;
		}
		else {
			mHost->open(viewPath);
		}
	}
#endif
}
void TimelineAnimationWindow::close() {
	stopPreview();
	requestReplace([this] {
		mIsOpen = false;
		mDraft = {};
		mKeys = {};
		mInput.clear();
		mSelectedRange.clear();
		mCurrentFrame = 0;
		mAudioTrack = {};
		mStatus.clear();
		mDocument.reset({}, serde::serialize<Json>(mDraft), std::string {});
#if USE_JSON_VIEWS && !defined(OCULUS)
		if (mHost) {
			auto it = mHost->store.windows.find(viewPath);
			if (it != mHost->store.windows.end() && it->second.instance)
				it->second.instance->open = false;
		}
#endif
	});
}
void TimelineAnimationWindow::newAnimation() {
	show();
	requestReplace([this] {
		stopPreview();
		mDraft = {};
		mKeys = {};
		mAudioTrack = {};
		mInput.clear();
		mSelectedRange.clear();
		mCurrentFrame = 0;
		mStatus.clear();
		mDocument.reset({}, serde::serialize<Json>(mDraft), std::nullopt);
	});
}
void TimelineAnimationWindow::openResource(const std::string& path) {
	show();
	if (path.empty() || path == mDocument.path()) {
		return;
	}
	requestReplace([this, path] { load(path); });
}
void TimelineAnimationWindow::load(const std::string& path) {
	auto normalized = RESOURCES::FileSystem::normalizePath(path);
	auto bytes = ResourceDocument::read(normalized);
	auto draft = DATA::readDescriptor<ANIMATION::TimelineAnimationDescriptor>(Json::parse(bytes));
	TimelineKeys::validate(draft);
	auto snapshot = serde::serialize<Json>(draft);
	stopPreview();
	mDocument.reset(normalized, std::move(snapshot), std::move(bytes));
	mDraft = std::move(draft);
	mSelectedRange.clear();
	mCurrentFrame = 0;
	mInput = normalized;
	mKeys = {};
	mAudioTrack = {};
	mStatus.clear();
}
void TimelineAnimationWindow::save(const std::string& path, SaveMode mode) {
	if (path.empty()) {
		throw std::invalid_argument("Enter a .trackanim path");
	}
	std::string target = RESOURCES::FileSystem::normalizePath(path);
	if (target.find('.', target.rfind('/') + 1) == std::string::npos) {
		target += ".trackanim";
	}
	if (!target.ends_with(".trackanim") && !(mode == SaveMode::Save && target.ends_with(".json"))) {
		throw std::invalid_argument("Expected a .trackanim path");
	}
	if (mode == SaveMode::Copy && target == mDocument.path()) {
		throw std::invalid_argument("Choose a new path");
	}
	TimelineKeys::validate(mDraft);
	const auto& snapshot = mDocument.current();
	mDocument.write(target, snapshot.dump(2), snapshot);
}
std::string TimelineAnimationWindow::suggestedPath() const {
	auto path = mDocument.path();
	return path.empty() ? "/animations/new.trackanim" : path.substr(0, path.rfind('.')) + "-copy.trackanim";
}
void TimelineAnimationWindow::restored() {
	auto draft = DATA::readDescriptor<ANIMATION::TimelineAnimationDescriptor>(mDocument.current());
	TimelineKeys::validate(draft);
	bool preview = bool(mPreview);
	int frame = mCurrentFrame;
	stopPreview();
	mDraft = std::move(draft);
	if (!selectedRange()) {
		mSelectedRange.clear();
	}
	mKeys.clearSelection();
	mAudioTrack = {};
	mStatus.clear();
	mCurrentFrame = std::min(frame, static_cast<int>(mDraft.framesCount) - 1);
	if (preview) {
		previewFrame(mCurrentFrame);
	}
}
void TimelineAnimationWindow::saved() {
	mInput = mDocument.path();
}
std::string TimelineAnimationWindow::title() const {
	return (mDocument.path().empty() ? std::string("Untitled.trackanim") : mDocument.path())
		+ (mDocument.saving()		? " (saving)"
				: mDocument.dirty() ? " *"
									: "");
}
bool TimelineAnimationWindow::focused() const {
	return mIsOpen && resourceWindowFocused(windowTitle);
}
void TimelineAnimationWindow::command(const std::string& action) {
	if (busy()) {
		return;
	}
	run([&] {
		if (action == "new") {
			newAnimation();
		}
		else if (action == "open") {
			openResource(mInput);
		}
		else if (action == "reload" && !mDocument.path().empty()) {
			requestReplace([this] { load(mDocument.path()); });
		}
		else if (action == "save") {
			dispatch(ResourceAction::Save);
		}
		else if (action == "saveAs") {
			dispatch(ResourceAction::SaveAs);
		}
		else if (action == "undo") {
			dispatch(ResourceAction::Undo);
		}
		else if (action == "redo") {
			dispatch(ResourceAction::Redo);
		}
		else if (action == "play") {
			togglePlay();
		}
		else if (action == "stop") {
			stopPreview();
		}
		else if (action == "rangeStart") {
			jumpToRangeStart();
		}
		else if (action == "addRange") {
			addRange();
		}
		else if (action == "removeRange") {
			removeRange();
		}
		else if (action == "copy") {
			mKeys.copy(mDraft, mStatus);
		}
		else if (action == "paste" && mKeys.paste(mDraft, mCurrentFrame, mStatus)) {
			markDirty();
		}
		else if (action == "delete" && mKeys.erase(mDraft)) {
			markDirty();
		}
	});
}

namespace {
	constexpr std::pair<const char*, const char*> buttons[]
		= { { "open", "Open" }, { "new", "New" }, { "reload", "Reload" }, { "save", "Save" }, { "saveAs", "Save As" }, { "undo", "Undo" },
			  { "redo", "Redo" }, { "play", "Play / Pause" }, { "stop", "Stop" }, { "copy", "Copy" }, { "paste", "Paste" },
			  { "delete", "Delete keys" }, { "rangeStart", "Go to start" }, { "addRange", "Add range" }, { "removeRange", "Remove range" } };
}
void TimelineAnimationWindow::registerView([[maybe_unused]] UI::ViewHost& host) {
#if USE_JSON_VIEWS && !defined(OCULUS)
	mHost = &host;
	host.manageWindow(viewPath);
	auto controller = std::make_shared<UI::Controller>();
	host.store.factories["animation_editor"] = [controller] { return controller; };
	controller->properties["timeline.path"]
		= { UI::ValueType::String, [this] { return mInput; }, [this](const Json& value) { mInput = value.get<std::string>(); }, {} };
	controller->properties["timeline.title"] = { UI::ValueType::String, [this] { return title(); }, {}, {} };
	controller->properties["timeline.status"] = { UI::ValueType::String, [this] { return mStatus; }, {}, {} };
	controller->properties["timeline.rangeActionsEnabled"] = { UI::ValueType::Boolean, [this] { return !busy(); }, {}, {} };
	controller->properties["timeline.hasSelectedRange"] = { UI::ValueType::Boolean, [this] { return selectedRange() != nullptr; }, {}, {} };
	for (auto [action, label] : buttons) {
		controller->commands[std::string("timeline.") + action] = { {}, [this, action](const Json&) { command(action); } };
	}
	host.registerWidget("timeline.transport", [this](const UI::Node&, UI::Controller&) { drawTransport(); });
	host.registerWidget("timeline.ranges", [this](const UI::Node&, UI::Controller&) { drawRanges(); });
	host.registerWidget("timeline.tracks", [this](const UI::Node&, UI::Controller&) { drawTracks(); });
#endif
}
void TimelineAnimationWindow::drawToolbar() {
	ImGui::TextUnformatted(title().c_str());
	ImGui::InputText("Asset", &mInput);
	for (auto [action, label] : buttons) {
		if (std::string_view(action) != "save" && std::string_view(action) != "play" && std::string_view(action) != "rangeStart") {
			ImGui::SameLine();
		}
		if (ImGui::Button(label)) {
			command(action);
		}
	}
	ImGui::TextWrapped("%s", mStatus.c_str());
}
void TimelineAnimationWindow::drawTransport() {
	mDrawn = true;
	ImGui::BeginDisabled(busy());
	drawAssetPicker();
	ImGui::SameLine();
	int count = static_cast<int>(mDraft.framesCount);
	int fps = static_cast<int>(mDraft.FPS);
	bool changed = false;
	ImGui::SetNextItemWidth(120);
	if (ImGui::InputInt("Frames", &count, 1, 10, ImGuiInputTextFlags_EnterReturnsTrue)) {
		int minimum = 1;
		for (const auto& [name, keys] : mDraft.trackFrames) {
			if (!keys.empty()) {
				minimum = std::max(minimum, keys.back().frame + 1);
			}
		}
		for (const auto& cut : mDraft.cameraCuts) {
			minimum = std::max(minimum, cut.frame + 1);
		}
		for (const auto& clip : mDraft.skeletalClips) {
			minimum = std::max(minimum, clip.endFrame);
		}
		for (const auto& clip : mDraft.audioClips) {
			minimum = std::max(minimum, clip.endFrame);
		}
		for (const auto& range : mDraft.ranges) {
			minimum = std::max(minimum, range.endFrame);
		}
		if (count >= minimum && count < INT_MAX / 2) {
			mDraft.framesCount = static_cast<float>(count);
			mCurrentFrame = std::min(mCurrentFrame, count - 1);
			changed = true;
		}
		else {
			mStatus = "Keep at least " + std::to_string(minimum) + " frames to fit all keys, clips and ranges";
		}
	}
	ImGui::SameLine();
	ImGui::SetNextItemWidth(100);
	if (ImGui::InputInt("FPS", &fps, 1, 10, ImGuiInputTextFlags_EnterReturnsTrue) && fps > 0 && fps < INT_MAX / 2) {
		mDraft.FPS = static_cast<float>(fps);
		changed = true;
	}
	ImGui::SameLine();
	changed |= ImGui::Checkbox("Loop", &mDraft.isLooped);
	if (changed) {
		markDirty();
	}
	if (ImGui::SliderInt("Frame", &mCurrentFrame, 0, static_cast<int>(mDraft.framesCount) - 1, "%d", ImGuiSliderFlags_AlwaysClamp)) {
		previewFrame(mCurrentFrame);
	}
	ImGui::SameLine();
	ImGui::Text("%s  %.2f / %.2f s",
		!mPreview																? "Stopped"
			: mAnimation->getStatus() == ANIMATION::AnimationBase::Status::PLAY ? "Playing"
																				: "Paused",
		mCurrentFrame / mDraft.FPS, mDraft.framesCount / mDraft.FPS);
	ImGui::EndDisabled();
}

void TimelineAnimationWindow::drawRanges() {
	ImGui::BeginDisabled(busy());
	ImGui::SetNextItemWidth(200.0f);
	if (ImGui::BeginCombo("Playback range", mSelectedRange.empty() ? "Entire timeline" : mSelectedRange.c_str())) {
		if (ImGui::Selectable("Entire timeline", mSelectedRange.empty())) {
			run([this] {
				stopPreview();
				mSelectedRange.clear();
				mStatus.clear();
				jumpToRangeStart();
			});
		}
		for (std::size_t i = 0; i < mDraft.ranges.size(); ++i) {
			const auto& range = mDraft.ranges[i];
			ImGui::PushID(static_cast<int>(i));
			if (ImGui::Selectable(range.name.c_str(), mSelectedRange == range.name)) {
				run([&] {
					stopPreview();
					mSelectedRange = range.name;
					mStatus.clear();
					jumpToRangeStart();
				});
			}
			ImGui::PopID();
		}
		ImGui::EndCombo();
	}
	if (const auto* selected = selectedRange()) {
		const auto index = static_cast<std::size_t>(selected - mDraft.ranges.data());
		auto edited = *selected;
		ImGui::SetNextItemWidth(200.0f);
		bool changed = ImGui::InputText("Range name", &edited.name, ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		int bounds[] = { edited.startFrame, edited.endFrame };
		ImGui::SetNextItemWidth(150.0f);
		if (ImGui::InputInt2("Start / End (exclusive)", bounds, ImGuiInputTextFlags_EnterReturnsTrue)) {
			edited.startFrame = bounds[0];
			edited.endFrame = bounds[1];
			changed = true;
		}
		if (changed) {
			run([&] {
				auto candidate = mDraft;
				candidate.ranges[index] = edited;
				candidate.validateRanges();
				mDraft.ranges[index] = std::move(edited);
				mSelectedRange = mDraft.ranges[index].name;
				mStatus.clear();
				markDirty();
			});
		}
	}
	ImGui::EndDisabled();
}

void TimelineAnimationWindow::drawTracks() {
	ImGui::BeginDisabled(busy());
	auto edit = mKeys.draw(mDraft, mCurrentFrame, mStatus, selectedRange());
	if (edit.changed) {
		markDirty();
	}
	if (edit.seek) {
		previewFrame(mCurrentFrame);
	}
	drawCameraCuts();
	drawSkeletalClips();
	drawAudioClips();
	ImGui::EndDisabled();
}
void TimelineAnimationWindow::draw() {
	mDrawn = false;
	if (!ImGui::GetActiveID() && !ImGui::IsMouseDown(0)) {
		mDocument.endGesture();
	}
	if (focused() && !ImGui::IsAnyItemActive() && !ImGui::GetIO().WantTextInput
		&& !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
		const auto& io = ImGui::GetIO();
		if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
			command("copy");
		}
		if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
			command("paste");
		}
		if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
			command("delete");
		}
		if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
			command("play");
		}
		if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
			command("stop");
		}
	}
	bool handled = false;
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (mHost) {
		auto it = mHost->store.windows.find(viewPath);
		if (it != mHost->store.windows.end() && it->second.instance) {
			auto& visible = it->second.instance->open;
			if (visible) {
				mIsOpen = true;
				mHost->drawWindow(viewPath);
			}
			if (mIsOpen && !visible) {
				close();
			}
			visible = mIsOpen;
			handled = true;
		}
	}
#endif
	if (!handled && mIsOpen) {
		bool visible = true;
		ImGui::SetNextWindowSize({ 920, 600 }, ImGuiCond_FirstUseEver);
		if (ImGui::Begin(windowTitle, &visible)) {
			drawToolbar();
			drawTransport();
			drawRanges();
			drawTracks();
		}
		ImGui::End();
		if (!visible) {
			close();
		}
	}
	if (!mDrawn || busy()) {
		if (mPreview) {
			stopPreview();
		}
	}
	else {
		run([this] { tickPreview(); });
	}
	drawDialogs();
}
}
#endif
