#include "lightingBakeViewport.h"

#ifdef USE_EDITOR
#include "componentGizmos.h"
#include "coreModule/ecs/components/cameraComponent.h"
#include "editorRender.h"
#include "imgui_internal.h"
#include "lightingBakeScene.h"
#include "lightingBakeTypes.h"
#include "sceneModule/scene.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <unordered_set>

namespace IKIGAI::EDITOR {
namespace {
	using Vec = MATH::Vector3f;
	using Matrix = MATH::Matrix4f;
	using Clip = MATH::Vector4f;
	constexpr ImU32 gridColor = IM_COL32(76, 218, 237, 220);
	constexpr ImU32 reflectionColor = IM_COL32(247, 172, 77, 220);
	constexpr ImU32 axisColors[] { IM_COL32(255, 112, 89, 255), IM_COL32(135, 229, 104, 255), IM_COL32(105, 162, 255, 255) };

	bool finite(const Vec& value) {
		return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
	}

	Clip project(const GizmoCanvas& canvas, Vec point) {
		return canvas.viewProjection * Clip { point.x, point.y, point.z, 1.f };
	}

	bool onScreen(const GizmoCanvas& canvas, const Clip& clip, ImVec2& screen) {
		if (!(clip.w > 1e-5f && std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w && std::abs(clip.z) <= clip.w)) {
			return false;
		}
		screen = { canvas.origin.x + (1.f + clip.x / clip.w) * canvas.size.x * .5f, canvas.origin.y + (1.f - clip.y / clip.w) * canvas.size.y * .5f };
		return true;
	}

	struct Grid {
		Vec origin {};
		Vec spacing {};
		std::array<int, 3> count {};
		Vec low {};
		Vec high {};
		Vec center {};

		bool read(Vec gridOrigin, Vec gridSpacing, std::array<int, 3> gridCount) {
			origin = gridOrigin;
			spacing = gridSpacing;
			count = gridCount;
			if (!finite(origin) || !finite(spacing)) {
				return false;
			}
			for (int axis = 0; axis < 3; ++axis) {
				if (spacing[axis] <= 0.f || count[axis] < 1) {
					return false;
				}
				const int points = count[axis];
				low[axis] = origin[axis] - (points == 1 ? spacing[axis] * .5f : 0.f);
				high[axis] = low[axis] + spacing[axis] * float(std::max(1, points - 1));
			}
			center = low + (high - low) * .5f;
			return finite(low) && finite(high) && finite(center);
		}
	};

	// Dense grids keep both endpoints on each axis and have a bounded vertex budget.
	std::vector<float> samples(float origin, float spacing, int count) {
		const int shown = std::min(count, 12);
		std::vector<float> result;
		result.reserve(shown);
		for (int i = 0; i < shown; ++i) {
			const auto index = shown == 1 ? 0 : int64_t(i) * (count - 1) / (shown - 1);
			result.push_back(origin + float(index) * spacing);
		}
		return result;
	}

	void drawGrid(const GizmoCanvas& canvas, const Grid& grid) {
		canvas.box(grid.low, grid.high, gridColor);
		const auto xs = samples(grid.origin.x, grid.spacing.x, grid.count[0]);
		const auto ys = samples(grid.origin.y, grid.spacing.y, grid.count[1]);
		const auto zs = samples(grid.origin.z, grid.spacing.z, grid.count[2]);
		for (float x : xs) {
			for (float y : ys) {
				for (float z : zs) {
					ImVec2 p;
					if (onScreen(canvas, project(canvas, { x, y, z }), p)) {
						canvas.draw.AddRectFilled({ p.x - 1.5f, p.y - 1.5f }, { p.x + 1.5f, p.y + 1.5f }, gridColor);
					}
				}
			}
		}
	}

	void drawReflections(const GizmoCanvas& canvas, const LightingBakeJob& settings, const LightingBakeScene& snapshot) {
		const std::unordered_set<int> selected(settings.Reflections.begin(), settings.Reflections.end());
		for (const auto& probe : snapshot.Reflections) {
			if (!selected.contains(probe.Id) || !finite(probe.Position) || !finite(probe.HalfExtent)) {
				continue;
			}
			if (probe.Sphere) {
				const float radius = probe.HalfExtent.x;
				const Vec x { radius, 0, 0 };
				const Vec y { 0, radius, 0 };
				const Vec z { 0, 0, radius };
				canvas.circle(probe.Position, x, y, reflectionColor);
				canvas.circle(probe.Position, x, z, reflectionColor);
				canvas.circle(probe.Position, y, z, reflectionColor);
			}
			else {
				canvas.box(probe.Position - probe.HalfExtent, probe.Position + probe.HalfExtent, reflectionColor);
			}
			ImVec2 p;
			if (onScreen(canvas, project(canvas, probe.Position), p)) {
				canvas.draw.AddCircleFilled(p, 4.f, reflectionColor, 12);
			}
		}
	}

	struct Handle {
		int axis = -1;
		bool upper = false;
		ImVec2 position {};
		ImVec2 slope {};
		float relativeW = 0.f;
		float depth = 0.f;
	};

	struct Drag {
		std::weak_ptr<void> scene {};
		Grid initial {};
		Grid current {};
		Handle handle {};
		ImVec2 cursor {};
		Matrix inverse {};
		ImVec2 size {};
	};

	std::optional<Drag> drag;
	int captureFrame = -1;
	int lastFrame = -1;

	bool moveGrid(LightingBakeJob& settings, const ImVec2 cursor) {
		const auto& handle = drag->handle;
		const float dx = cursor.x - drag->cursor.x;
		const float dy = cursor.y - drag->cursor.y;
		auto origin = drag->initial.origin;
		auto spacing = drag->initial.spacing;
		if (handle.axis < 0) {
			// A screen-plane translation preserves depth for both orthographic and perspective views.
			const auto delta = drag->inverse * Clip { dx * 2.f * handle.depth / drag->size.x, -dy * 2.f * handle.depth / drag->size.y, 0, 0 };
			origin += Vec { delta.x, delta.y, delta.z };
		}
		else {
			const auto slope = handle.slope;
			const float projected = (dx * slope.x + dy * slope.y) / (slope.x * slope.x + slope.y * slope.y);
			const float denominator = 1.f - projected * handle.relativeW;
			if (!(denominator > .01f)) {
				return false;
			}
			const int axis = handle.axis;
			const int intervals = std::max(1, drag->initial.count[axis] - 1);
			const float delta = (handle.upper ? 1.f : -1.f) * projected / denominator;
			spacing[axis] = std::max(.0001f, spacing[axis] + delta / float(intervals));
			// Keep the opposite face fixed. A single point sits at the center of its cell.
			const float difference = spacing[axis] - drag->initial.spacing[axis];
			if (drag->initial.count[axis] == 1) {
				origin[axis] += (handle.upper ? .5f : -.5f) * difference;
			}
			else if (!handle.upper) {
				origin[axis] -= float(intervals) * difference;
			}
		}
		if (settings.Origin == origin && settings.Spacing == spacing) {
			return false;
		}
		Grid next;
		if (!next.read(origin, spacing, drag->initial.count)) {
			return false;
		}
		settings.Origin = origin;
		settings.Spacing = spacing;
		drag->current = next;
		return true;
	}

	bool drawHandles(const GizmoCanvas& canvas, SCENE_SYSTEM::Scene& scene, LightingBakeJob& settings, const Grid& grid, bool hovered) {
		auto& io = ImGui::GetIO();
		const auto mouse = ImGui::GetMousePos();
		const bool canStart = hovered && !EditorRender::GlobalState.mSceneEditing && !ImGui::IsAnyItemActive() && !io.KeyAlt && !io.KeyCtrl
			&& !io.KeyShift && !ImGui::IsMouseDown(ImGuiMouseButton_Right);
		std::array<Handle, 7> handles {};
		size_t count = 0;
		const auto add = [&](int axis, bool upper) {
			auto point = grid.center;
			if (axis >= 0) {
				point[axis] = upper ? grid.high[axis] : grid.low[axis];
			}
			const auto clip = project(canvas, point);
			Handle handle { axis, upper };
			if (!onScreen(canvas, clip, handle.position)) {
				return;
			}
			handle.depth = clip.w;
			if (axis >= 0) {
				Clip unit {};
				unit[axis] = 1.f;
				const auto direction = canvas.viewProjection * unit;
				handle.relativeW = direction.w / clip.w;
				handle.slope = { (direction.x - clip.x * handle.relativeW) / clip.w * canvas.size.x * .5f,
					-(direction.y - clip.y * handle.relativeW) / clip.w * canvas.size.y * .5f };
				if (handle.slope.x * handle.slope.x + handle.slope.y * handle.slope.y < 1.f) {
					handle.slope = { 0.f, -32.f };
					handle.relativeW = 0.f;
				}
				// Keep a face handle reachable when looking straight down its axis.
				ImVec2 center;
				if (onScreen(canvas, project(canvas, grid.center), center)) {
					const float x = handle.position.x - center.x;
					const float y = handle.position.y - center.y;
					if (x * x + y * y < 14.f * 14.f) {
						const auto anchor = handle.position;
						const float directionSign = upper ? 1.f : -1.f;
						const float angle = .78539816f + float(axis) * MATH::PI / 3.f;
						handle.position = { center.x + directionSign * 20.f * std::cos(angle), center.y + directionSign * 20.f * std::sin(angle) };
						canvas.draw.AddLine(anchor, handle.position, axisColors[axis]);
					}
				}
			}
			handles[count++] = handle;
		};
		add(-1, false);
		for (int axis = 0; axis < 3; ++axis) {
			add(axis, false);
			add(axis, true);
		}
		const Handle* hit = nullptr;
		float nearest = 9.f * 9.f;
		for (size_t i = 0; i < count; ++i) {
			const auto& handle = handles[i];
			const float dx = handle.position.x - mouse.x;
			const float dy = handle.position.y - mouse.y;
			const float distance = dx * dx + dy * dy;
			if (drag ? drag->handle.axis == handle.axis && drag->handle.upper == handle.upper : canStart && distance < nearest) {
				hit = &handle;
				nearest = distance;
			}
		}
		for (size_t i = 0; i < count; ++i) {
			const auto& handle = handles[i];
			const auto p = handle.position;
			const auto color = &handle == hit ? IM_COL32_WHITE : handle.axis < 0 ? gridColor : axisColors[handle.axis];
			canvas.draw.AddCircleFilled(p, 6.5f, IM_COL32(19, 28, 36, 245), 12);
			if (handle.axis < 0) {
				canvas.draw.AddRectFilled({ p.x - 4.f, p.y - 4.f }, { p.x + 4.f, p.y + 4.f }, color);
			}
			else {
				canvas.draw.AddCircleFilled(p, 4.f, color, 12);
			}
		}
		if (hit) {
			const char* label = hit->axis < 0 ? "Move grid" : hit->axis == 0 ? "Resize X" : hit->axis == 1 ? "Resize Y" : "Resize Z";
			canvas.draw.AddText({ hit->position.x + 10.f, hit->position.y - 18.f }, IM_COL32_WHITE, label);
		}
		if (!drag && hit && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
			drag = Drag { scene.lifetime, grid, grid, *hit, mouse, Matrix::Inverse(canvas.viewProjection), canvas.size };
		}
		if (!drag) {
			return false;
		}
		captureFrame = ImGui::GetFrameCount();
		ImGui::SetNextFrameWantCaptureMouse(true);
		ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
		if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
			const bool changed = settings.Origin != drag->initial.origin || settings.Spacing != drag->initial.spacing;
			settings.Origin = drag->initial.origin;
			settings.Spacing = drag->initial.spacing;
			drag.reset();
			return changed;
		}
		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
			drag.reset();
			return false;
		}
		return moveGrid(settings, mouse);
	}
}

bool LightingBakeViewportCapturesMouse() noexcept {
	return ImGui::GetCurrentContext() && captureFrame == ImGui::GetFrameCount();
}

bool DrawLightingBakeViewport(SCENE_SYSTEM::Scene& scene, LightingBakeJob& settings, const LightingBakeScene& snapshot, bool editable) {
	auto& state = EditorRender::GlobalState;
	const auto frame = ImGui::GetFrameCount();
	if (drag
		&& (lastFrame != frame - 1 || drag->scene.lock() != scene.lifetime || !editable || !settings.Grid || settings.Origin != drag->current.origin
			|| settings.Spacing != drag->current.spacing || std::array { settings.Count.x, settings.Count.y, settings.Count.z } != drag->initial.count
			|| ImGui::GetIO().AppFocusLost || !ImGui::IsMousePosValid() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup))) {
		drag.reset();
	}
	lastFrame = frame;
	auto camera = scene.findRenderCamera();
	auto* viewport = state.mViewportMode ? state.mViewportPlatform : ImGui::GetMainViewport();
	auto* game = state.mViewportMode ? ImGui::FindWindowByName("Game") : nullptr;
	if (!camera || !viewport || (state.mViewportMode && (!game || !game->Active || game->Hidden))) {
		drag.reset();
		return false;
	}
	const auto origin = state.mViewportMode ? ImVec2 { state.mViewportOrigin.x, state.mViewportOrigin.y } : viewport->Pos;
	const auto size = state.mViewportMode ? ImVec2 { state.mViewportExtent.x, state.mViewportExtent.y } : viewport->Size;
	const auto& view = camera->getCamera();
	const auto matrix = view.getProjectionMatrix() * view.getViewMatrix();
	if (!(size.x > 0.f && size.y > 0.f && std::abs(Matrix::Determinant(matrix)) > 1e-12f)) {
		drag.reset();
		return false;
	}
	auto* overlay = game ? game->DrawList : ImGui::GetBackgroundDrawList(viewport);
	const GizmoCanvas canvas { *overlay, origin, size, matrix, {}, false, false, Matrix::Identity };
	const ImVec2 end { origin.x + size.x, origin.y + size.y };
	overlay->PushClipRect(origin, end, true);
	drawReflections(canvas, settings, snapshot);
	Grid grid;
	bool changed = false;
	if (settings.Grid && grid.read(settings.Origin, settings.Spacing, { settings.Count.x, settings.Count.y, settings.Count.z })) {
		drawGrid(canvas, grid);
		if (editable) {
			const bool hovered = (game ? state.mViewportHovered : !ImGui::GetIO().WantCaptureMouse) && ImGui::IsMouseHoveringRect(origin, end, false);
			changed = drawHandles(canvas, scene, settings, grid, hovered);
		}
	}
	overlay->PopClipRect();
	return changed;
}
}
#endif
