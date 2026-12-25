#include "componentGizmos.h"

#ifdef USE_EDITOR
#include "coreModule/ecs/components/modelRenderer.h"
#include "coreModule/ecs/components/virtualMeshRenderer.h"
#include "guiModule/guiGeometry.h"
#include "prefabEditor.h"
#include "renderModule/backends/interface/meshInterface.h"
#include "renderModule/backends/interface/modelInterface.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace IKIGAI::EDITOR {
namespace {
	using Vec = MATH::Vector3f;
	using Clip = MATH::Vector4f;
	constexpr auto selectionColor = IM_COL32(255, 186, 55, 255);
	Clip point(Vec p) {
		return { p.x, p.y, p.z, 1 };
	}
	ImVec2 project(const GizmoCanvas& canvas, const Clip& p) {
		return { canvas.origin.x + (1 + p.x / p.w) * .5f * canvas.size.x, canvas.origin.y + (1 - p.y / p.w) * .5f * canvas.size.y };
	}
	void edges(const GizmoCanvas& canvas, const std::array<Vec, 8>& corners, ImU32 color) {
		for (int i = 0; i < 8; ++i) {
			for (int axis : { 1, 2, 4 }) {
				if (!(i & axis)) {
					canvas.line(corners[i], corners[i | axis], color);
				}
			}
		}
	}
	// Rasterize projected coverage only. A union of spans hides internal triangle
	// edges, including seams whose vertices have distinct UVs or normals.
	class Outline {
		using Span = std::pair<float, float>;
		const GizmoCanvas& mCanvas;
		float mStep = 1;
		// Limit work for pathological overdraw, independent of triangle count.
		size_t mScanlinesLeft = 250000;
		std::vector<std::vector<Span>> mRows {};

	public:
		explicit Outline(const GizmoCanvas& canvas)
			: mCanvas(canvas)
			, mStep(std::max(1.f, canvas.size.y / 768.f))
			, mRows(size_t(std::ceil(canvas.size.y / mStep))) { }
		bool full() const {
			return !mScanlinesLeft;
		}
		void triangle(const Clip& a, const Clip& b, const Clip& c) {
			if (!(a.w > 1e-5f && b.w > 1e-5f && c.w > 1e-5f) || (a.z > a.w && b.z > b.w && c.z > c.w) || (a.z < -a.w && b.z < -b.w && c.z < -c.w)) {
				return;
			}
			auto p = project(mCanvas, a);
			auto q = project(mCanvas, b);
			auto r = project(mCanvas, c);
			if (p.y > q.y) {
				std::swap(p, q);
			}
			if (q.y > r.y) {
				std::swap(q, r);
			}
			if (p.y > q.y) {
				std::swap(p, q);
			}
			const float top = mCanvas.origin.y;
			const float left = mCanvas.origin.x;
			const float right = left + mCanvas.size.x;
			if (r.y <= top || p.y >= top + mCanvas.size.y || r.y <= p.y) {
				return;
			}
			auto at = [](ImVec2 u, ImVec2 v, float y) { return u.x + (v.x - u.x) * ((y - u.y) / (v.y - u.y)); };
			const auto first = std::max(0.f, std::ceil((p.y - top) / mStep - .5f));
			if (!(first < float(mRows.size()))) {
				return;
			}
			for (size_t i = size_t(first); i < mRows.size(); ++i) {
				const float y = top + (float(i) + .5f) * mStep;
				if (y >= r.y) {
					break;
				}
				if (full()) {
					return;
				}
				--mScanlinesLeft;
				float x = at(p, r, y);
				float end = y < q.y ? at(p, q, y) : at(q, r, y);
				if (x > end) {
					std::swap(x, end);
				}
				if (end > left && x < right) {
					mRows[i].emplace_back(std::max(left, x), std::min(end, right));
				}
			}
		}
		void draw() {
			std::vector<float> previous;
			std::vector<float> current;
			std::vector<float> boundary;
			float y = mCanvas.origin.y;
			for (auto& row : mRows) {
				std::sort(row.begin(), row.end());
				current.clear();
				for (const auto& [a, b] : row) {
					if (current.empty() || a > current.back() + .01f) {
						current.push_back(a);
						current.push_back(b);
					}
					else {
						current.back() = std::max(current.back(), b);
					}
				}
				for (float x : current) {
					mCanvas.draw.AddLine({ x, y }, { x, y + mStep }, selectionColor, 2.f);
				}
				// The symmetric difference of adjacent scanlines gives horizontal edges.
				boundary.clear();
				std::merge(current.begin(), current.end(), previous.begin(), previous.end(), std::back_inserter(boundary));
				for (size_t i = 0; i + 1 < boundary.size(); i += 2) {
					if (boundary[i + 1] > boundary[i]) {
						mCanvas.draw.AddLine({ boundary[i], y }, { boundary[i + 1], y }, selectionColor, 2.f);
					}
				}
				previous.swap(current);
				y += mStep;
			}
		}
	};
	void modelSelection(const ECS::Object& object, const GizmoCanvas& canvas, bool bounds, bool outline) {
		std::shared_ptr<RENDER::ModelInterface> model;
		if (auto renderer = object.getComponent<ECS::ModelRenderer>()) {
			model = renderer->getModel();
		}
		if (!model) {
			if (auto lod = object.getComponent<ECS::ModelLODRenderer>()) {
				model = lod->getModelByDistance((object.tryGetTransform()->getWorldPosition() - canvas.camera).magnitude());
			}
			else if (auto proxy = object.getComponent<ECS::VirtualMeshRenderer>()) {
				model = proxy->getFallbackModel();
			}
		}
		if (!model) {
			return;
		}
		const auto vp = canvas.viewProjection * canvas.world;
		Vec low { std::numeric_limits<float>::max() };
		Vec high { std::numeric_limits<float>::lowest() };
		const auto extend = [&](const Vec& p) {
			for (int i = 0; i < 3; ++i) {
				low[i] = std::min(low[i], p[i]);
				high[i] = std::max(high[i], p[i]);
			}
		};
		std::optional<Outline> mask;
		if (outline) {
			mask.emplace(canvas);
		}
		size_t trianglesLeft = 100000;
		bool fallback = false;
		for (const auto& mesh : model->getMeshes()) {
			if (!mesh) {
				continue;
			}
			const auto& vertices = mesh->rayTracingVertices();
			const auto& indices = mesh->rayTracingIndices();
			if (vertices.empty() || indices.empty() || indices.size() / 3 > trianglesLeft || vertices.size() > 300000) {
				const auto& sphere = mesh->getBoundingSphere();
				extend(sphere.position - Vec { sphere.radius });
				extend(sphere.position + Vec { sphere.radius });
				fallback = true;
				continue;
			}
			trianglesLeft -= indices.size() / 3;
			std::vector<Clip> projected;
			if (mask) {
				projected.reserve(vertices.size());
			}
			for (const auto& vertex : vertices) {
				extend(vertex.position);
				if (mask) {
					projected.push_back(vp * point(vertex.position));
				}
			}
			if (mask) {
				for (size_t i = 0; i + 2 < indices.size(); i += 3) {
					if (mask->full()) {
						break;
					}
					const auto a = indices[i];
					const auto b = indices[i + 1];
					const auto c = indices[i + 2];
					if (std::max({ a, b, c }) < projected.size()) {
						mask->triangle(projected[a], projected[b], projected[c]);
					}
				}
			}
		}
		if (mask && mask->full()) {
			fallback = true;
		}
		else if (mask) {
			mask->draw();
		}
		if ((bounds || fallback) && low.x <= high.x) {
			canvas.box(low, high, IM_COL32(255, 202, 97, 180));
		}
	}
}

void GizmoCanvas::line(Vec from, Vec to, ImU32 color, float width) const {
	auto a = viewProjection * point(from);
	auto b = viewProjection * point(to);
	// Clip in homogeneous space, before the perspective divide. A segment
	// can cross the viewport even when both endpoints are outside it.
	for (int i = 0; i < 3; ++i) {
		for (float sign : { -1.f, 1.f }) {
			const float da = a.w + sign * a[i];
			const float db = b.w + sign * b[i];
			if (!std::isfinite(da) || !std::isfinite(db) || (da < 0 && db < 0)) {
				return;
			}
			if ((da < 0) != (db < 0)) {
				const auto hit = a + (b - a) * (da / (da - db));
				if (da < 0) {
					a = hit;
				}
				else {
					b = hit;
				}
			}
		}
	}
	if (a.w > 1e-6f && b.w > 1e-6f) {
		draw.AddLine(project(*this, a), project(*this, b), color, width);
	}
}
void GizmoCanvas::circle(Vec center, Vec right, Vec up, ImU32 color) const {
	Vec previous = center + right;
	for (int i = 1; i <= 48; ++i) {
		const float angle = 2.f * MATH::PI * float(i) / 48.f;
		const auto next = center + right * std::cos(angle) + up * std::sin(angle);
		line(previous, next, color);
		previous = next;
	}
}
void GizmoCanvas::box(Vec low, Vec high, ImU32 color) const {
	std::array<Vec, 8> corners {};
	for (int i = 0; i < 8; ++i) {
		corners[i] = world * Vec { i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z };
	}
	edges(*this, corners, color);
}
void GizmoCanvas::handle(GizmoHandle handle) const {
	if (selected && collectHandle) {
		collectHandle(std::move(handle));
	}
}
ComponentGizmos::ComponentGizmos() {
	registerCameraGizmos(*this);
	registerLightGizmos(*this);
	registerColliderGizmos(*this);
	registerParticleGizmos(*this);
}
void ComponentGizmos::beginFrame() {
	mCandidates.clear();
}
void ComponentGizmos::draw(const ECS::Object& object, const GizmoCanvas& canvas, bool editable) {
	if (canvas.selected && (bounds || outlines)) {
		if (canvas.screen) {
			if (const auto size = GUI::layoutSize(object)) {
				canvas.box({}, Vec { size->x, size->y, 0 }, selectionColor);
			}
		}
		else {
			modelSelection(object, canvas, bounds, outlines);
		}
	}
	if (visibility == Visibility::Off || (!canvas.selected && visibility == Visibility::Selected)) {
		return;
	}
	auto providerCanvas = canvas;
	if (editable && editHandles && canvas.selected) {
		providerCanvas.collectHandle = [this, &object, &canvas](GizmoHandle edit) {
			if (!edit.apply || !std::isfinite(edit.value)) {
				return;
			}
			// Keep the property observable while dragging it off screen.
			mCandidates.push_back({ object.getIDInt(), std::move(edit) });
			auto& candidate = mCandidates.back();
			const auto& handle = candidate.handle;
			const auto position = canvas.viewProjection * point(handle.position);
			if (!std::isfinite(handle.unitsPerWorld) || std::abs(handle.unitsPerWorld) < 1e-8f || !std::isfinite(position.w) || position.w <= 1e-5f
				|| std::abs(position.z) > position.w) {
				return;
			}
			const auto center = project(canvas, position);
			if (!(center.x >= canvas.origin.x && center.x <= canvas.origin.x + canvas.size.x && center.y >= canvas.origin.y
					&& center.y <= canvas.origin.y + canvas.size.y)) {
				return;
			}
			const auto length = Vec::Length(handle.direction);
			if (!std::isfinite(length) || length < 1e-8f) {
				return;
			}
			const auto axis = handle.direction / length;
			const auto direction = canvas.viewProjection * Clip { axis.x, axis.y, axis.z, 0 };
			// Analytic derivative of the perspective divide, in logical screen
			// pixels per world unit. Retain w for the inverse along this axis.
			const auto relativeW = direction.w / position.w;
			ImVec2 slope { (direction.x / position.w - position.x / position.w * relativeW) * canvas.size.x * .5f,
				-(direction.y / position.w - position.y / position.w * relativeW) * canvas.size.y * .5f };
			if (!std::isfinite(slope.x) || !std::isfinite(slope.y)) {
				return;
			}
			float depth = relativeW;
			if (slope.x * slope.x + slope.y * slope.y < 1.f) {
				// Looking along the axis leaves no projected tangent.
				// Keep the handle usable through an explicit vertical drag.
				slope = { 0, -32 };
				depth = 0;
			}
			candidate.position = center;
			candidate.projectionSlope = slope;
			candidate.relativeW = depth;
			candidate.visible = true;
		};
	}
	for (const auto& provider : mProviders) {
		if (provider.visibility == Visibility::All || (canvas.selected && provider.visibility == Visibility::Selected)) {
			provider.draw(object, providerCanvas);
		}
	}
}
namespace {
	void restoreHandle(const ECS::Object& object, const GizmoHandle& handle) {
		if (handle.restore) {
			handle.restore(object);
		}
		else {
			handle.apply(object, handle.value);
		}
	}
}
void ComponentGizmos::cancel() {
	if (!mDrag) {
		return;
	}
	auto drag = std::move(*mDrag);
	mDrag.reset();
	if (auto object = drag.object.lock(); object && object->isAlive() && !drag.scene.expired() && drag.previewed) {
		PREFABS::Try([&] { restoreHandle(*object, drag.initial.handle); });
	}
}
bool ComponentGizmos::interact(
	SCENE_SYSTEM::Scene& scene, ImDrawList& draw, ImVec2 cursor, bool clicked, bool down, bool allowed, bool abort, bool hovered) {
	const bool wasActive = active();
	const Candidate* hit = nullptr;
	const Candidate* current = nullptr;
	float distance = 9.f * 9.f;
	for (const auto& candidate : mCandidates) {
		if (mDrag && candidate.objectId == mDrag->initial.objectId && candidate.handle.id == mDrag->initial.handle.id) {
			current = &candidate;
		}
		const float x = cursor.x - candidate.position.x;
		const float y = cursor.y - candidate.position.y;
		const float squared = x * x + y * y;
		if (candidate.visible && hovered && allowed && !abort && squared < distance) {
			hit = &candidate;
			distance = squared;
		}
	}
	for (const auto& candidate : mCandidates) {
		if (!candidate.visible) {
			continue;
		}
		const auto color = (&candidate == current || &candidate == hit) ? IM_COL32_WHITE : candidate.handle.color;
		const auto p = candidate.position;
		draw.AddCircleFilled(p, 6.f, IM_COL32(20, 26, 34, 245));
		draw.AddCircle(p, 5.f, color, 12, 2.f);
	}
	if (const auto* visible = current && current->visible ? current : hit) {
		draw.AddText({ visible->position.x + 10.f, visible->position.y - 18.f }, IM_COL32_WHITE, visible->handle.label.c_str());
	}
	if (mDrag) {
		auto object = mDrag->object.lock();
		const auto& original = mDrag->initial.handle;
		if (abort || !allowed || !current || mDrag->scene.lock() != scene.lifetime || !object || !object->isAlive()
			|| mDrag->selection != EditorRender::GlobalState.mSelection || (original.valid && !original.valid(*object))) {
			cancel();
		}
		else if (!down) {
			auto finished = std::move(*mDrag);
			mDrag.reset();
			if (finished.previewed && current->handle.value != finished.initial.handle.value) {
				auto handle = std::move(finished.initial.handle);
				const int id = finished.initial.objectId;
				const float value = finished.lastRequested;
				EditorRender::GlobalState.mCommandHistory.recordApplied(std::make_unique<PREFABS::Command>(
					handle.label,
					[id, handle, value](SCENE_SYSTEM::Scene& target) {
						if (auto object = target.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
							object && object->isAlive() && !PREFABS::Locked(*object)) {
							handle.apply(*object, value);
						}
					},
					[id, handle](SCENE_SYSTEM::Scene& target) {
						if (auto object = target.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
							object && object->isAlive() && !PREFABS::Locked(*object)) {
							restoreHandle(*object, handle);
						}
					}));
			}
			else if (finished.previewed) {
				// Clamped/discrete edits can return to their initial value.
				// Restore the exact initial description, even for coupled data.
				PREFABS::Try([&] { restoreHandle(*object, finished.initial.handle); });
			}
		}
		else {
			const auto& initial = mDrag->initial;
			const auto slope = initial.projectionSlope;
			const float dx = cursor.x - mDrag->cursor.x;
			const float dy = cursor.y - mDrag->cursor.y;
			const float projected = (dx * slope.x + dy * slope.y) / (slope.x * slope.x + slope.y * slope.y);
			const float denominator = 1.f - projected * initial.relativeW;
			if (std::isfinite(projected) && denominator > .01f) {
				const float value = original.value + (projected / denominator) * original.unitsPerWorld;
				if (std::isfinite(value) && value != mDrag->lastRequested) {
					mDrag->previewed = true;
					try {
						if (original.apply(*object, value)) {
							mDrag->lastRequested = value;
						}
						else {
							cancel();
						}
					} catch (const std::exception& error) {
						cancel();
						PREFABS::error = error.what();
					}
				}
			}
		}
	}
	else if (hit && clicked) {
		if (auto object = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(hit->objectId))); object && object->isAlive()) {
			mDrag = Drag { *hit, object, scene.lifetime, EditorRender::GlobalState.mSelection, cursor, hit->handle.value };
		}
	}
	if (mDrag) {
		ImGui::SetNextFrameWantCaptureMouse(true);
	}
	return wasActive || hit || active();
}
void ComponentGizmos::drawSettings() {
	auto combo = [](const char* label, Visibility& mode) {
		int value = int(mode);
		ImGui::SetNextItemWidth(110);
		if (ImGui::Combo(label, &value, "Off\0Selected\0All\0")) {
			mode = static_cast<Visibility>(value);
		}
	};
	combo("Show", visibility);
	if (visibility != Visibility::Off && ImGui::TreeNode("Per component")) {
		for (auto& provider : mProviders) {
			combo(provider.label.c_str(), provider.visibility);
		}
		ImGui::TreePop();
	}
}
}
#endif
