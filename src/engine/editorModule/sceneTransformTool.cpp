#include "sceneTransformTool.h"

#ifdef USE_EDITOR
#include "coreModule/ecs/components/ambientLight.h"
#include "coreModule/ecs/components/ambientSphereLight.h"
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/directionalLight.h"
#include "coreModule/ecs/components/gpuParticleSystem3DComponent.h"
#include "coreModule/ecs/components/particleSystemComponent.h"
#include "coreModule/ecs/components/pointLight.h"
#include "coreModule/ecs/components/spotLight.h"
#include "coreModule/gui/components/spriteComponent.h"
#include "coreModule/gui/components/vectorComponents.h"
#include "editorRender.h"
#include "guiModule/guiGeometry.h"
#include "prefabEditor.h"
#include "sceneEdits.h"
#include "sceneModule/scene.h"
#include "scenePicking.h"
#include "windowModule/window/window.h"
#if USE_PHYSICS_2D
#include "coreModule/ecs/components/cloth2dComponent.h"
#include "coreModule/ecs/components/physics2dComponent.h"
#endif
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/destructibleMeshComponent.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/physicsGrabComponent.h"
#include "coreModule/ecs/components/ragdollComponent.h"
#include "physicsModule/characterMotor.h"
#endif
#include "imgui.h"
#include "imgui_internal.h"
#if USE_JSON_VIEWS && !defined(OCULUS)
#include "imguiViewsModule/viewHost.h"
#endif
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <unordered_set>
#if defined(USE_SDL) && defined(_WIN32)
#include <SDL3/SDL.h>
#endif

namespace IKIGAI::EDITOR {
namespace {
	using Vec3 = MATH::Vector3f;
	using Matrix = MATH::Matrix4f;
	using Quaternion = MATH::QuaternionF;

	SceneLocalTransform read(const ECS::Object& object) {
		const auto transform = object.tryGetTransform();
		return { transform->getLocalPosition(), transform->getLocalRotation(), transform->getLocalScale() };
	}

	bool planarPhysics(const ECS::Object& object) {
#if USE_PHYSICS_2D
		return object.getComponent<ECS::Physics2DComponent>() || object.getComponent<ECS::SoftBody2DComponent>()
			|| object.getComponent<ECS::Cloth2DComponent>() || object.getComponent<ECS::Fluid2DComponent>();
#else
		(void)object;
		return false;
#endif
	}

#if USE_PHYSICS_3D
	bool hasRagdoll(ECS::Object& object) {
		return object.getComponent<ECS::RagdollComponent>()
			|| std::ranges::any_of(object.getChildren(), [](const auto& child) { return child && hasRagdoll(*child); });
	}
#endif

	bool canScale(ECS::Object& object) {
#if USE_PHYSICS_3D
		if (object.getComponent<ECS::Physics3DComponent>() || object.getComponent<ECS::SoftBody3DComponent>()
			|| object.getComponent<ECS::Cloth3DComponent>() || object.getComponent<ECS::Fluid3DComponent>()
			|| object.getComponent<ECS::DestructibleMeshComponent>() || hasRagdoll(object)) {
			return false;
		}
#endif
		return !planarPhysics(object);
	}

	void applyTransform(ECS::Object& object, const SceneLocalTransform& value) {
		auto transform = object.tryGetTransform();
		const bool moved = value.position != transform->getLocalPosition() || value.rotation != transform->getLocalRotation();
		transform->setLocalPosition(value.position);
		transform->setLocalRotation(value.rotation);
		if (value.scale != transform->getLocalScale() && canScale(object)) {
			transform->setLocalScale(value.scale);
		}
#if USE_PHYSICS_3D
		if (moved) {
			if (auto rigid = object.getComponent<ECS::Physics3DComponent>(); rigid && rigid->runtime) {
				if (auto world = rigid->runtime->world.lock()) {
					world->teleport(rigid->runtime->id, value.position, value.rotation);
				}
			}
			if (auto ragdoll = object.getComponent<ECS::RagdollComponent>()) {
				ragdoll->relocate(transform->getWorldPosition(), transform->getWorldRotation());
			}
		}
#else
		(void)moved;
#endif
	}

	using Transforms = std::vector<std::pair<int, SceneLocalTransform>>;

	auto restoreTransforms(Transforms values) {
		return [values = std::move(values)](SCENE_SYSTEM::Scene& scene) {
			for (const auto& [id, value] : values) {
				auto object = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
				if (object && object->isAlive() && !PREFABS::Locked(*object)) {
					applyTransform(*object, value);
				}
			}
		};
	}

	std::shared_ptr<ECS::Object> selectionPivot() {
		auto pivot = EditorRender::GlobalState.mSelectObject;
		for (auto parent = pivot ? pivot->getParent() : nullptr; parent; parent = parent->getParent()) {
			if (IsSelected(parent->getIDInt())) {
				pivot = parent;
			}
		}
		return pivot;
	}

	struct View {
		ImVec2 origin {};
		ImVec2 size {};
		Matrix viewProjection {};
		Matrix inverse {};

		SceneRay ray(ImVec2 point) const {
			const float x = (point.x - origin.x) * 2 / size.x - 1;
			const float y = 1 - (point.y - origin.y) * 2 / size.y;
			return unprojectSceneRay(inverse, { x, y });
		}

		bool project(Vec3 point, ImVec2& screen) const {
			const auto clip = viewProjection * MATH::Vector4f { point.x, point.y, point.z, 1 };
			if (clip.w <= 0 || std::abs(clip.x) > clip.w || std::abs(clip.y) > clip.w || std::abs(clip.z) > clip.w) {
				return false;
			}
			screen = { origin.x + (clip.x / clip.w + 1) * size.x * .5f, origin.y + (1 - clip.y / clip.w) * size.y * .5f };
			return true;
		}
	};

	enum class Marker { Pivot, Light, Emitter, Camera };

	bool screenEmitter(const ECS::Object& object) {
		return object.getComponent<ECS::ParticleSystem2DComponent>() || object.getComponent<ECS::SpriteParticleComponent>();
	}

	Marker markerFor(const ECS::Object& object) {
		if (object.getComponent<ECS::DirectionalLight>() || object.getComponent<ECS::PointLight>() || object.getComponent<ECS::SpotLight>()
			|| object.getComponent<ECS::AmbientLight>() || object.getComponent<ECS::AmbientSphereLight>()) {
			return Marker::Light;
		}
		if (screenEmitter(object) || object.getComponent<ECS::ParticleSystem3DComponent>()
			|| object.getComponent<ECS::GpuParticleSystem3DComponent>()) {
			return Marker::Emitter;
		}
		return object.getComponent<ECS::CameraComponent>() ? Marker::Camera : Marker::Pivot;
	}

	void drawMarker(ImDrawList& draw, ImVec2 position, Marker marker, bool selected) {
		const auto color = selected ? IM_COL32(255, 195, 65, 255) : IM_COL32(158, 214, 255, 240);
		const auto at = [position](float x, float y) { return ImVec2 { position.x + x, position.y + y }; };
		if (marker == Marker::Pivot) {
			draw.AddCircleFilled(position, 3.f, color);
			return;
		}
		draw.AddCircleFilled(position, 9.f, IM_COL32(16, 25, 37, 235), 16);
		switch (marker) {
		case Marker::Light:
			draw.AddCircle(position, 3.f, color, 12, 1.4f);
			for (unsigned index = 0; index < 8; ++index) {
				const float angle = index * MATH::PI / 4.f;
				const float x = std::cos(angle);
				const float y = std::sin(angle);
				draw.AddLine(at(x * 4.8f, y * 4.8f), at(x * 7.f, y * 7.f), color, 1.25f);
			}
			break;
		case Marker::Emitter:
			draw.AddCircleFilled(at(-3.5f, 3.f), 2.3f, color);
			draw.AddCircleFilled(at(0.5f, -.5f), 1.9f, color);
			draw.AddCircleFilled(at(4.f, -4.f), 1.45f, color);
			break;
		case Marker::Camera:
			draw.AddRect(at(-6, -3.5f), at(1, 3.5f), color, 1.f);
			draw.AddTriangle(at(1, 0), at(6, -3.5f), at(6, 3.5f), color);
			break;
		case Marker::Pivot:
			break;
		}
	}

	bool screenSpace(const ECS::Object& object) {
		if (auto spine = object.getComponent<ECS::SpineComponent>()) {
			return !spine->mIs3D;
		}
		const bool gui = screenEmitter(object) || object.getComponent<ECS::InteractionComponent>() || object.getComponent<ECS::SdfTextComponent>()
			|| object.getComponent<ECS::VectorShapeComponent>() || object.getComponent<ECS::VectorPathComponent>()
			|| object.getComponent<ECS::VectorCanvasComponent>() || object.getComponent<ECS::SpriteComponent>()
			|| object.getComponent<ECS::RootGuiComponent>();
		return gui && !GUI::canvasGeometry(object).worldSpace;
	}

	void selectRectangle(SCENE_SYSTEM::Scene& scene, const ECS::Object& camera, const View& view, const View& guiView, MATH::Vector2f extent,
		const ImRect& rectangle, bool extend, bool toggle) {
		std::vector<int> ids;
		std::unordered_set<int> remove;
		const auto& previous = EditorRender::GlobalState.mSelection;
		const std::unordered_set<int> selected(previous.begin(), previous.end());
		if (extend || toggle) {
			ids = previous;
		}
		for (const auto& object : scene.getObjects()) {
			if (!object->isAlive() || !object->getIsActive() || !object->getIsVisible() || object.get() == &camera) {
				continue;
			}
			auto pivot = object->tryGetTransform()->getWorldPosition();
			const bool gui = screenSpace(*object);
			if (gui) {
				pivot = GUI::canvasGeometry(*object).correction * pivot;
				if (!GUI::clipBounds(*object, extent).contains({ pivot.x, pivot.y })) {
					continue;
				}
			}
			ImVec2 point {};
			if (!(gui ? guiView : view).project(pivot, point) || !rectangle.Contains(point)) {
				continue;
			}
			const int id = object->getIDInt();
			if (toggle && selected.contains(id)) {
				remove.insert(id);
			}
			else {
				ids.push_back(id);
			}
		}
		if (!remove.empty()) {
			std::erase_if(ids, [&](int id) { return remove.contains(id); });
		}
		SetSelection(std::move(ids));
	}

	ScenePick pickGui(SCENE_SYSTEM::Scene& scene, const View& view, MATH::Vector2f extent, ImDrawList* markers, bool clicked, bool editWidgets) {
		const auto mouse = clicked ? ImGui::GetIO().MouseClickedPos[ImGuiMouseButton_Left] : ImGui::GetMousePos();
		const MATH::Vector2f pixel { (mouse.x - view.origin.x) * extent.x / view.size.x, (mouse.y - view.origin.y) * extent.y / view.size.y };
		ScenePick best {};
		std::pair<int, std::int64_t> top {};
		for (const auto& object : scene.getObjects()) {
			if (!object->isAlive() || !object->getIsActive() || !object->getIsVisible() || !screenSpace(*object)) {
				continue;
			}
			const auto canvas = GUI::canvasGeometry(*object);
			const auto matrix = canvas.correction * object->tryGetTransform()->getWorldMatrix();
			const auto origin = matrix * Vec3 {};
			const auto clip = GUI::clipBounds(*object, extent);
			const auto marker = markerFor(*object);
			const bool showMarker = markers && (editWidgets || marker == Marker::Emitter);
			const ImVec2 screen { view.origin.x + origin.x * view.size.x / extent.x, view.origin.y + origin.y * view.size.y / extent.y };
			if (showMarker && clip.contains({ origin.x, origin.y })) {
				drawMarker(*markers, screen, marker, IsSelected(object->getIDInt()));
			}
			if (!clicked || !clip.contains(pixel)) {
				continue;
			}
			const auto local = GUI::localPoint(matrix, pixel);
			if (!local) {
				continue;
			}
			MATH::Vector2f size {};
			if (auto interaction = object->getComponent<ECS::InteractionComponent>()) {
				size = interaction->hitSize();
			}
			else if (auto shape = object->getComponent<ECS::VectorShapeComponent>()) {
				size = GUI::layoutSize(*object).value_or(shape->Size);
			}
			const auto order = GUI::drawOrder(*object, canvas);
			const float radius = marker == Marker::Emitter ? 10.f : 5.f;
			const bool overOrigin = showMarker && std::abs(mouse.x - screen.x) <= radius && std::abs(mouse.y - screen.y) <= radius;
			const bool inside = local->x >= 0 && local->y >= 0 && local->x <= size.x && local->y <= size.y;
			if ((overOrigin || inside) && (!best.object || order >= top)) {
				top = order;
				best = { object, view.ray(mouse).origin.z - origin.z };
			}
		}
		return best;
	}

	std::optional<ScenePick> pick(SCENE_SYSTEM::Scene& scene, const ECS::Object& camera, const View& view, ImDrawList* markers, bool clicked,
		bool preferPhysics, bool previewOwnsClick) {
		const auto mouse = clicked ? ImGui::GetIO().MouseClickedPos[ImGuiMouseButton_Left] : ImGui::GetMousePos();
		const auto ray = view.ray(mouse);
		ScenePick best { {}, ray.length };
		ScenePick marked { {}, ray.length };
		float markerOffset = std::numeric_limits<float>::infinity();
		bool previewStrike = false;
#if USE_PHYSICS_3D
		PHYSICS::CHARACTER::Hit bodyHit {};
		if (clicked && ray.length > 0 && scene.simulation()) {
			bodyHit = PHYSICS::CHARACTER::raycast(scene.physics3d(), ray.origin, ray.direction * ray.length, { .layer = ~0u, .staticsOnly = false });
		}
#else
		(void)preferPhysics;
		(void)previewOwnsClick;
#endif
		for (const auto& object : scene.getObjects()) {
			if (!object->isAlive() || !object->getIsActive() || !object->getIsVisible() || object.get() == &camera || screenSpace(*object)) {
				continue;
			}
#if USE_PHYSICS_3D
			if (previewOwnsClick && bodyHit) {
				const auto destructible = object->getComponent<ECS::DestructibleMeshComponent>();
				previewStrike |= destructible
					&& std::ranges::find(destructible->pieces(), bodyHit.body, &DESTRUCTION::DestructiblePiece::body) != destructible->pieces().end();
			}
			const auto rigid = object->getComponent<ECS::Physics3DComponent>();
			const auto ragdoll = object->getComponent<ECS::RagdollComponent>();
			const bool simulatedRagdoll = ragdoll && ragdoll->state() == ECS::RagdollState::Simulated;
			const bool physicalPick
				= (preferPhysics && rigid && rigid->simulationId() == bodyHit.body) || (simulatedRagdoll && ragdoll->ownsBody(bodyHit.body));
			if (bodyHit && physicalPick && bodyHit.distance <= best.distance + .001f) {
				best = { object, bodyHit.distance };
			}
			if (simulatedRagdoll) {
				continue;
			}
#endif
			// A zero-length ray classifies marker-only objects without testing triangles.
			const auto intersection = intersectSceneObject(*object, clicked ? ray : SceneRay {});
			if (intersection.hasGeometry) {
				if (clicked && intersection.distance < best.distance - .001f) {
					best = { object, intersection.distance };
				}
				continue;
			}
			if (!markers) {
				continue;
			}
#if USE_PHYSICS_3D
			if (preferPhysics && rigid && rigid->simulationId()) {
				continue;
			}
#endif
			const auto position = object->tryGetTransform()->getWorldPosition();
			ImVec2 screen {};
			if (!view.project(position, screen)) {
				continue;
			}
			const auto marker = markerFor(*object);
			drawMarker(*markers, screen, marker, IsSelected(object->getIDInt()));
			const float x = screen.x - mouse.x;
			const float y = screen.y - mouse.y;
			const float offset = x * x + y * y;
			const float radius = marker == Marker::Pivot ? 5.f : 10.f;
			if (offset > radius * radius) {
				continue;
			}
			const float distance = (position - ray.origin).dot(ray.direction);
			if (distance >= 0 && (offset < markerOffset || (offset == markerOffset && distance < marked.distance))) {
				marked = { object, distance };
				markerOffset = offset;
			}
		}
		if (marked.object) {
			markers->AddText({ mouse.x + 12, mouse.y - 7 }, IM_COL32(224, 241, 255, 255), marked.object->getName().c_str());
		}
		if (previewStrike || (!marked.object && !best.object)) {
			return std::nullopt;
		}
		return marked.object ? marked : best;
	}

	bool canEdit(const ECS::Object& object) {
		auto parent = object.getParent();
		return !PREFABS::Locked(object) && (!parent || std::abs(Matrix::Determinant(parent->tryGetTransform()->getWorldMatrix())) > 1e-12f);
	}

	using Roots = std::vector<std::shared_ptr<ECS::Object>>;
	Matrix parentSpace(const ECS::Object& object) {
		const auto parent = object.getParent();
		const auto parentMatrix = parent ? parent->tryGetTransform()->getWorldMatrix() : Matrix::Identity;
		return screenSpace(object) ? GUI::canvasGeometry(object).correction * parentMatrix : parentMatrix;
	}
	Vec3 editPosition(const ECS::Object& object) {
		const auto world = object.tryGetTransform()->getWorldPosition();
		return screenSpace(object) ? GUI::canvasGeometry(object).correction * world : world;
	}
	Matrix gizmoMatrix(ECS::Object& object, const Roots& roots, SceneTransformTool::Pivot pivot, ImGuizmo::OPERATION operation) {
		const auto transform = object.tryGetTransform();
		auto origin = editPosition(object);
		if (pivot == SceneTransformTool::Pivot::Center && roots.size() > 1) {
			origin = {};
			for (const auto& root : roots) {
				origin += editPosition(*root);
			}
			origin /= float(roots.size());
		}
		auto matrix = Matrix::Translation(origin) * Quaternion::ToMatrix4(transform->getWorldRotation());
		if (operation == ImGuizmo::SCALE) {
			auto scale = transform->getLocalScale();
			for (int i = 0; i < 3; ++i) {
				scale[i] = std::max(.001f, std::abs(scale[i]));
			}
			matrix *= Matrix::Scaling(scale);
		}
		return matrix;
	}
	Vec3 column(const Matrix& m, int i) {
		const auto* data = m.getData();
		return { data[i], data[4 + i], data[8 + i] };
	}
	bool finite(Vec3 v) {
		return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
	}
	// Preserve the original reflection axes. Normalizing a sheared matrix and
	// passing it straight to Quaternion would silently distort the selection.
	bool decomposeBasis(const Matrix& local, SceneLocalTransform& value) {
		auto basis = Matrix::Identity;
		for (int axis = 0; axis < 3; ++axis) {
			const auto length = Vec3::Length(column(local, axis));
			if (!std::isfinite(length) || length < 1e-6f) {
				return false;
			}
			const float scale = std::copysign(length, value.scale[axis]);
			value.scale[axis] = scale;
			for (int row = 0; row < 3; ++row) {
				basis(row, axis) = local.getData()[4 * row + axis] / scale;
			}
		}
		constexpr float tolerance = 1e-4f;
		const auto x = column(basis, 0);
		const auto y = column(basis, 1);
		const auto z = column(basis, 2);
		if (std::abs(x.dot(y)) > tolerance || std::abs(x.dot(z)) > tolerance || std::abs(y.dot(z)) > tolerance || Vec3::Cross(x, y).dot(z) < 0.f) {
			return false;
		}
		value.rotation = Quaternion::Normalize(Quaternion(MATH::Matrix3f(x.x, y.x, z.x, x.y, y.y, z.y, x.z, y.z, z.z)));
		const auto reconstructed = Quaternion::ToMatrix4(value.rotation);
		for (int axis = 0; axis < 3; ++axis) {
			const auto error = Vec3::Length(column(reconstructed, axis) - column(basis, axis));
			if (!std::isfinite(error) || error > tolerance * 3) {
				return false;
			}
		}
		return true;
	}
	Vec3 anchor(const ECS::Object& object) {
		auto& transform = object.tryGetTransform()->getTransform();
		if (!transform.isAnchorPivotMode()) {
			return {};
		}
		const auto size = transform.getLocalSize();
		const auto pivot = transform.getLocalPivot();
		return { size.x * pivot.x, size.y * pivot.y, 0 };
	}
	constexpr auto viewPath = "/ui/windows/scene-editing.json";
	constexpr auto panelTitle = "Scene Editing###json-view/scene_editing";
}

bool SceneTransformTool::capturesMouse() const {
	return enabled || active();
}

bool SceneTransformTool::active() const {
	return mGesture != Gesture::None || mMarquee.has_value() || mCamera.navigating() || components.active();
}
void SceneTransformTool::cancelComponentGesture() {
	if (components.active()) {
		components.cancel();
		mWaitForRelease = ImGui::IsMouseDown(ImGuiMouseButton_Left);
	}
}

void SceneTransformTool::finish(bool cancel) {
	Transforms before;
	Transforms after;
	for (const auto& target : mGroup) {
		auto object = target.object.lock();
		if (!object || !object->isAlive() || mScene.expired() || object->getParent() != target.parent.lock()) {
			continue;
		}
		const auto current = read(*object);
		if (current == target.before) {
			continue;
		}
		if (cancel) {
			applyTransform(*object, target.before);
		}
		else {
			before.emplace_back(object->getIDInt(), target.before);
			after.emplace_back(object->getIDInt(), current);
		}
	}
	if (!before.empty()) {
		EditorRender::GlobalState.mCommandHistory.recordApplied(
			std::make_unique<PREFABS::Command>("Scene transform", restoreTransforms(std::move(after)), restoreTransforms(std::move(before))));
	}
	mGroup.clear();
	mObject.reset();
	mParent.reset();
	mScene.reset();
	mGesture = Gesture::None;
}

void SceneTransformTool::begin(const std::shared_ptr<ECS::Object>& object, Gesture type, const Roots& roots, const Matrix& handle) {
	mGesture = type;
	mObject = object;
	mParent = object->getParent();
	mHandle = handle;
	mInitialHandle = handle;
	mWarning.clear();
	mGroup.clear();
	for (const auto& node : roots) {
		const auto parent = parentSpace(*node);
		mGroup.push_back({ node, node->getParent(), read(*node), parent * node->tryGetTransform()->getLocalMatrix(), parent });
	}
}

bool SceneTransformTool::updateGroup(const Matrix& handle) {
	const auto operation = mGesture == Gesture::Surface ? ImGuizmo::TRANSLATE : mOperation;
	const auto delta = operation == ImGuizmo::TRANSLATE ? Matrix::Translation(column(handle, 3) - column(mInitialHandle, 3))
														: handle * Matrix::Inverse(mInitialHandle);
	// Stage every local result before any Transform or physics notification.
	std::vector<std::pair<std::shared_ptr<ECS::Object>, SceneLocalTransform>> pending;
	pending.reserve(mGroup.size());
	for (const auto& initial : mGroup) {
		auto object = initial.object.lock();
		if (!object || !object->isAlive() || object->getParent() != initial.parent.lock() || !canEdit(*object)
			|| (operation == ImGuizmo::SCALE && !canScale(*object))) {
			return false;
		}
		auto value = initial.before;
		const auto inverse = Matrix::Inverse(initial.parentWorld);
		const auto before = inverse * initial.world;
		auto local = inverse * delta * initial.world;
		if (operation == ImGuizmo::SCALE && mGroup.size() == 1) {
			// A single local resize stays representable even under a non-uniform parent.
			for (int i = 0; i < 3; ++i) {
				value.scale[i] = std::copysign(std::max(.001f, Vec3::Length(column(handle, i))), value.scale[i]);
			}
			local = Matrix::Translation(column(before, 3)) * Quaternion::ToMatrix4(value.rotation) * Matrix::Scaling(value.scale);
		}
		else if (operation != ImGuizmo::TRANSLATE) {
			if (!decomposeBasis(local, value)) {
				return false;
			}
			if (operation == ImGuizmo::ROTATE) {
				for (int i = 0; i < 3; ++i) {
					if (std::abs(value.scale[i] - initial.before.scale[i]) > 1e-4f * std::abs(initial.before.scale[i])) {
						return false;
					}
				}
				value.scale = initial.before.scale;
			}
		}
		// With a GUI anchor, position is measured at the pivot, not at local (0,0).
		const auto point = anchor(*object);
		value.position += local * point - before * point;
		if (!finite(value.position) || !finite(value.scale)) {
			return false;
		}
		pending.emplace_back(std::move(object), value);
	}
	for (const auto& [object, value] : pending) {
		if (read(*object) != value) {
			applyTransform(*object, value);
		}
	}
	mHandle = handle;
	return true;
}

float& SceneTransformTool::snapStep() {
	return mOperation == ImGuizmo::ROTATE ? mRotateStep : mOperation == ImGuizmo::SCALE ? mScaleStep : mMoveStep;
}
void SceneTransformTool::drawSettings() {
	if (!mAllowScale) {
		ImGui::TextDisabled("Physics controls size. Scale is locked.");
	}
	if (mSnap) {
		ImGui::SetNextItemWidth(110);
		ImGui::DragFloat("Snap step", &snapStep(), .05f, .001f, 10000.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
	}
	if (mPanelScene && mPanelScene->isAuthoring()) {
		mCamera.drawControls(*mPanelScene);
	}
	ImGui::SeparatorText("Component Gizmos");
	components.drawSettings();
}
void SceneTransformTool::registerView([[maybe_unused]] UI::ViewHost& host) {
#if USE_JSON_VIEWS && !defined(OCULUS)
	mHost = &host;
	host.manageWindow(viewPath);
	auto controller = std::make_shared<UI::Controller>();
	host.store.factories["scene_editing"] = [controller] { return controller; };
	using UI::Json;
	using UI::ValueType;
	auto& props = controller->properties;
	props["gizmo.idle"] = { ValueType::Boolean, [this] { return !active(); }, {}, {} };
	props["gizmo.selection"] = { ValueType::String, [this] { return mSelectionInfo; }, {}, {} };
	props["gizmo.warning"] = { ValueType::String, [this] { return mWarning; }, {}, {} };
	props["gizmo.canScale"] = { ValueType::Boolean, [this] { return mAllowScale; }, {}, {} };
	props["gizmo.canOrient"] = { ValueType::Boolean, [this] { return mOperation != ImGuizmo::SCALE; }, {}, {} };
	props["gizmo.pivot"] = { ValueType::Integer, [this] { return int(pivot); },
		[this](const Json& value) { pivot = value == 1 ? Pivot::Center : Pivot::Active; }, {} };
	props["gizmo.space"] = { ValueType::Integer, [this] { return int(mSpace == ImGuizmo::LOCAL); },
		[this](const Json& value) { mSpace = value == 1 ? ImGuizmo::LOCAL : ImGuizmo::WORLD; }, {} };
	const auto flag = [&](const char* name, bool& state) {
		props[name] = { ValueType::Boolean, [&state] { return state; }, [&state](const Json& value) { state = value.get<bool>(); }, {} };
	};
	flag("gizmo.snap", mSnap);
	flag("gizmo.markers", showMarkers);
	flag("gizmo.bounds", components.bounds);
	flag("gizmo.outlines", components.outlines);
	flag("gizmo.componentHandles", components.editHandles);
	controller->commands["gizmo.move"] = { {}, [this](const Json&) {
											  if (!active()) {
												  mOperation = ImGuizmo::TRANSLATE;
											  }
										  } };
	controller->commands["gizmo.rotate"] = { {}, [this](const Json&) {
												if (!active()) {
													mOperation = ImGuizmo::ROTATE;
												}
											} };
	controller->commands["gizmo.scale"] = { {}, [this](const Json&) {
											   if (!active() && mAllowScale) {
												   mOperation = ImGuizmo::SCALE;
											   }
										   } };
	host.registerWidget("gizmo.settings", [this](const UI::Node&, UI::Controller&) { drawSettings(); });
#endif
}
bool SceneTransformTool::showPanel(SCENE_SYSTEM::Scene& scene) {
	mPanelScene = &scene;
	bool visible = true;
	bool handled = false;
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (mHost) {
		const auto it = mHost->store.windows.find(viewPath);
		if (it != mHost->store.windows.end() && it->second.instance) {
			auto& instance = *it->second.instance;
			instance.open = true;
			handled = mHost->drawWindow(viewPath);
			visible = instance.open;
		}
	}
#endif
	if (!handled) {
		ImGui::SetNextWindowSize({ 365, 445 }, ImGuiCond_FirstUseEver);
		if (ImGui::Begin(panelTitle, &visible)) {
			ImGui::TextUnformatted(mSelectionInfo.c_str());
			ImGui::BeginDisabled(active());
			if (ImGui::Button("Move (W)")) {
				mOperation = ImGuizmo::TRANSLATE;
			}
			ImGui::SameLine();
			if (ImGui::Button("Rotate (E)")) {
				mOperation = ImGuizmo::ROTATE;
			}
			ImGui::SameLine();
			ImGui::BeginDisabled(!mAllowScale);
			if (ImGui::Button("Scale (R)")) {
				mOperation = ImGuizmo::SCALE;
			}
			ImGui::EndDisabled();
			int center = int(pivot);
			if (ImGui::Combo("Pivot", &center, "Active Pivot\0Selection Center\0")) {
				pivot = static_cast<Pivot>(center);
			}
			if (mOperation != ImGuizmo::SCALE) {
				int space = int(mSpace == ImGuizmo::LOCAL);
				if (ImGui::Combo("Space", &space, "World\0Local\0")) {
					mSpace = space ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
				}
			}
			ImGui::Checkbox("Gizmo snap", &mSnap);
			ImGui::Checkbox("Markers", &showMarkers);
			ImGui::SameLine();
			ImGui::Checkbox("Outlines", &components.outlines);
			ImGui::SameLine();
			ImGui::Checkbox("Bounds", &components.bounds);
			ImGui::Checkbox("Component handles", &components.editHandles);
			drawSettings();
			ImGui::EndDisabled();
			ImGui::TextWrapped("%s", mWarning.c_str());
		}
		ImGui::End();
	}
	mPanelScene = nullptr;
	return visible;
}

void SceneTransformTool::draw(SCENE_SYSTEM::Scene& scene, bool previewOwnsClick, const Viewport* editorViewport, bool shortcuts) {
	components.beginFrame();
	auto& io = ImGui::GetIO();
	bool down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
	bool focusLost = io.AppFocusLost;
	auto dragCursor = ImGui::GetMousePos();
#if defined(USE_SDL) && defined(_WIN32)
	if (mGesture == Gesture::Surface) {
		// A secondary ImGui viewport can change ImGui's focus and mouse state mid-drag.
		float screenX = 0;
		float screenY = 0;
		down = (SDL_GetGlobalMouseState(&screenX, &screenY) & SDL_BUTTON_LMASK) != 0;
		focusLost = SDL_GetKeyboardFocus() == nullptr;
		if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
			dragCursor = { screenX, screenY };
		}
		else {
			const auto& window = RESOURCES::ServiceManager::Get<WINDOW::Window>();
			int x = 0;
			int y = 0;
			SDL_GetWindowPosition(window.getSDLWindow(), &x, &y);
			dragCursor = { screenX - x, screenY - y };
		}
	}
#endif
	if (!down) {
		mWaitForRelease = false;
	}
	auto* viewport = editorViewport && editorViewport->platformViewport ? editorViewport->platformViewport : ImGui::GetMainViewport();
	const ImVec2 viewOrigin = editorViewport ? editorViewport->origin : viewport->Pos;
	const ImVec2 viewSize = editorViewport ? editorViewport->size : viewport->Size;
	const bool onScene = (editorViewport ? editorViewport->hovered : !io.WantCaptureMouse)
		&& ImGui::IsMouseHoveringRect(viewOrigin, { viewOrigin.x + viewSize.x, viewOrigin.y + viewSize.y }, false);
	const bool authoring = scene.isAuthoring();
	if (components.active()
		&& (!authoring || focusLost || (editorViewport && !editorViewport->focused) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)
			|| ImGui::IsMouseClicked(ImGuiMouseButton_Right) || !ImGui::IsMousePosValid(&dragCursor) || !components.editHandles)) {
		cancelComponentGesture();
	}
	auto selected = selectionPivot();
	// The viewport image and picking must both use the matrices of the last rendered frame.
	auto camera = scene.findRenderCamera();
	if (authoring && viewSize.x > 0 && viewSize.y > 0) {
		mCamera.update(scene, onScene, shortcuts && selected && !screenSpace(*selected),
			mGesture != Gesture::None || mMarquee.has_value() || components.active(), viewSize.x / viewSize.y);
	}
#if USE_PHYSICS_3D
	const bool physicsPicking = camera && camera->obj->getComponent<ECS::PhysicsGrabComponent>();
#else
	constexpr bool physicsPicking = false;
#endif
	if (mMarquee
		&& (mScene.lock() != scene.lifetime || !camera || focusLost || ImGui::IsKeyPressed(ImGuiKey_Escape, false)
			|| ImGui::IsMouseClicked(ImGuiMouseButton_Right) || !ImGui::IsMousePosValid(&dragCursor))) {
		mMarquee.reset();
		mWaitForRelease = down;
	}
	if (mGesture != Gesture::None) {
		const auto object = mObject.lock();
		if (mScene.lock() != scene.lifetime) {
			mGesture = Gesture::None;
			mGroup.clear();
			mObject.reset();
			mWaitForRelease = down;
			ImGuizmo::Enable(false);
		}
		else if ((!enabled && mGesture == Gesture::Surface) || !camera || !object || !object->isAlive() || !canEdit(*object)
			|| object->getParent() != mParent.lock() || focusLost || ImGui::IsKeyPressed(ImGuiKey_Escape, false)
			|| (mGesture == Gesture::Gizmo && object != selected)) {
			finish(true);
			mWaitForRelease = down;
			ImGuizmo::Enable(false);
		}
	}
	if (!camera || viewSize.x <= 0 || viewSize.y <= 0) {
		cancelComponentGesture();
		mMarquee.reset();
		if (mGesture != Gesture::None) {
			finish(true);
			ImGuizmo::Enable(false);
		}
		return;
	}
	const auto& cameraView = camera->getCamera().getViewMatrix();
	const auto& projection = camera->getCamera().getProjectionMatrix();
	const auto viewProjection = projection * cameraView;
	if (std::abs(Matrix::Determinant(viewProjection)) < 1e-12f) {
		cancelComponentGesture();
		if (mGesture != Gesture::None) {
			finish(true);
			ImGuizmo::Enable(false);
		}
		mMarquee.reset();
		return;
	}
	const View view { viewOrigin, viewSize, viewProjection, Matrix::Inverse(viewProjection) };
	MATH::Vector2i pixels {};
	if (editorViewport) {
		pixels = editorViewport->pixels;
	}
	else {
		const auto windowPixels = RESOURCES::ServiceManager::Get<WINDOW::Window>().getPixelSize();
		pixels = MATH::Vector2i { int(windowPixels.x), int(windowPixels.y) };
	}
	if (!pixels.x || !pixels.y) {
		cancelComponentGesture();
		return;
	}
	const MATH::Vector2f pixelExtent { float(pixels.x), float(pixels.y) };
	auto guiCamera = Matrix::Identity;
	guiCamera(2, 3) = -1000.f;
	const auto guiProjection = Matrix::CreateOrthographic(0, pixelExtent.x, pixelExtent.y, 0, .1f, 2000);
	const auto guiViewProjection = guiProjection * guiCamera;
	const View guiView { view.origin, view.size, guiViewProjection, Matrix::Inverse(guiViewProjection) };
	const bool selecting = mMarquee.has_value();
	if (selecting) {
		auto& marquee = *mMarquee;
		const ImVec2 end { std::clamp(dragCursor.x, view.origin.x, view.origin.x + view.size.x),
			std::clamp(dragCursor.y, view.origin.y, view.origin.y + view.size.y) };
		const ImRect rect { ImMin(marquee.start, end), ImMax(marquee.start, end) };
		marquee.dragging |= ImLengthSqr(rect.GetSize()) >= io.MouseDragThreshold * io.MouseDragThreshold;
		if (down && marquee.dragging) {
			auto* draw = ImGui::GetForegroundDrawList(viewport);
			draw->AddRectFilled(rect.Min, rect.Max, IM_COL32(63, 161, 255, 43));
			draw->AddRect(rect.Min, rect.Max, IM_COL32(92, 184, 255, 240));
		}
		if (!down) {
			if (marquee.dragging) {
				selectRectangle(scene, camera->obj.get(), view, guiView, pixelExtent, rect, marquee.extend, marquee.toggle);
			}
			else if (!marquee.extend && !marquee.toggle) {
				SetSelection({});
			}
			mMarquee.reset();
			selected = selectionPivot();
		}
	}
	const bool clicked = onScene && !selecting && !mCamera.navigating() && !mWaitForRelease && ImGui::IsMouseClicked(ImGuiMouseButton_Left);

	auto roots = SelectionRoots();
	const auto canTransform = [&] {
		return selected && !roots.empty() && std::ranges::all_of(roots, [&](const auto& root) {
			return root.get() != &camera->obj.get() && canEdit(*root) && std::abs(Matrix::Determinant(parentSpace(*root))) > 1e-12f
				&& screenSpace(*root) == screenSpace(*selected);
		});
	};
	const bool allowScale = std::ranges::all_of(roots, [](const auto& root) { return canScale(*root); });
	mAllowScale = allowScale;
	if (mGesture != Gesture::None
		&& (!canTransform() || roots.size() != mGroup.size() || (mGesture == Gesture::Gizmo && mOperation == ImGuizmo::SCALE && !allowScale)
			|| !std::ranges::equal(roots, mGroup, [](const auto& root, const GroupTarget& target) {
				   return root == target.object.lock() && root->getParent() == target.parent.lock() && parentSpace(*root) == target.parentWorld;
			   }))) {
		finish(true);
		mWaitForRelease = down;
		ImGuizmo::Enable(false);
	}
	if (!allowScale && mOperation == ImGuizmo::SCALE && !active()) {
		mOperation = ImGuizmo::TRANSLATE;
	}
	if (shortcuts && authoring && !active() && !down && !selecting) {
		if (ImGui::IsKeyPressed(ImGuiKey_W, false)) {
			mOperation = ImGuizmo::TRANSLATE;
		}
		if (ImGui::IsKeyPressed(ImGuiKey_E, false)) {
			mOperation = ImGuizmo::ROTATE;
		}
		if (allowScale && ImGui::IsKeyPressed(ImGuiKey_R, false)) {
			mOperation = ImGuizmo::SCALE;
		}
	}
	if (!selected) {
		mWarning.clear();
	}
	if (enabled || selected) {
		ImGui::SetNextWindowPos(
			{ (editorViewport ? view.origin.x : viewport->WorkPos.x) + 12, (editorViewport ? view.origin.y : viewport->WorkPos.y) + 8 },
			ImGuiCond_FirstUseEver);

		mSelectionInfo = mOperation == ImGuizmo::ROTATE ? "Rotate" : mOperation == ImGuizmo::SCALE ? "Scale (local)" : "Move";
		if (selected) {
			mSelectionInfo += "  /  " + (roots.size() > 1 ? std::to_string(roots.size()) + " roots" : selected->getName());
			if (!canTransform()) {
				mSelectionInfo = "Select editable objects in the same space";
			}
		}
		else if (physicsPicking && !enabled) {
			mSelectionInfo = "Drag a body or use its gizmo.";
		}
		if (!showPanel(scene)) {
			cancelComponentGesture();
			finish(true);
			enabled = false;
			SetSelection({});
			ImGuizmo::Enable(false);
			return;
		}
	}

	// The panel can release the free camera. Its cached matrices are borrowed above.
	if (!camera) {
		return;
	}
	const auto start = [&](const auto& object, Gesture type, const Matrix& handle) {
		mScene = scene.lifetime;
		begin(object, type, roots, handle);
	};
	const auto change = [&](const Matrix& handle) {
		if (!updateGroup(handle)) {
			finish(true);
			mWarning = "Transform cancelled: shear or invalid scale.";
			mWaitForRelease = down;
			ImGuizmo::Enable(false);
		}
	};
	auto* game = editorViewport ? ImGui::FindWindowByName("Game") : nullptr;
	auto* overlay
		= game && game->Active ? game->DrawList : (editorViewport ? ImGui::GetForegroundDrawList(viewport) : ImGui::GetBackgroundDrawList(viewport));
	overlay->PushClipRect(view.origin, { view.origin.x + view.size.x, view.origin.y + view.size.y }, true);
	if (authoring && (enabled || selected)) {
		const auto cameraPosition = camera->obj->tryGetTransform()->getWorldPosition();
		const auto drawObject = [&](const auto& object) {
			if (!object || !object->isAlive() || !object->getIsActive() || !object->getIsVisible() || object.get() == &camera->obj.get()) {
				return;
			}
			const bool gui = screenSpace(*object);
			const auto world = object->tryGetTransform()->getWorldMatrix();
			components.draw(*object,
				{ *overlay, view.origin, view.size, gui ? guiViewProjection : viewProjection, cameraPosition, IsSelected(object->getIDInt()), gui,
				gui ? GUI::canvasGeometry(*object).correction * world : world },
				mGesture == Gesture::None && !selecting && canEdit(*object));
		};
		if (components.visibility == ComponentGizmos::Visibility::All) {
			for (const auto& object : scene.getObjects()) {
				drawObject(object);
			}
		}
		else {
			for (const int id : EditorRender::GlobalState.mSelection) {
				drawObject(scene.findObjectByID(ECS::Entity(ECS::Entity::ID(id))));
			}
		}
	}
	const bool componentWasActive = components.active();
	const bool overComponent = components.interact(scene, *overlay, dragCursor, clicked, down,
		authoring && !selecting && !mCamera.navigating() && mGesture == Gesture::None && !mWaitForRelease,
		focusLost || ImGui::IsKeyPressed(ImGuiKey_Escape, false), onScene);
	if (componentWasActive && !components.active() && down) {
		mWaitForRelease = true;
	}
	if (overComponent) {
		ImGuizmo::Enable(false);
	}
	bool overGizmo = overComponent;
	if (!overComponent && !selecting && !mCamera.navigating() && canTransform() && selected->isAlive() && scene.getObjectIndex(*selected)
		&& mGesture != Gesture::Surface && !mWaitForRelease && (allowScale || mOperation != ImGuizmo::SCALE)) {
		ImGuizmo::BeginFrame();
		// ImGuizmo checks the owner of its draw list against the hovered window.
		// In docked mode the viewport image belongs to Game.
		if (game && game->Active) {
			ImGuizmo::SetDrawlist(game->DrawList);
		}
		ImGuizmo::Enable(true);
		ImGuizmo::SetID(selected->getIDInt());
		const bool gui = screenSpace(*selected);
		ImGuizmo::SetOrthographic(gui || camera->getProjectionMode() == RENDER::Camera::ProjectionMode::ORTHOGRAPHIC);
		ImGuizmo::SetRect(view.origin.x, view.origin.y, view.size.x, view.size.y);
		auto transposedView = Matrix::Transpose(gui ? guiCamera : cameraView);
		auto transposedProjection = Matrix::Transpose(gui ? guiProjection : projection);
		const auto initial = mGesture == Gesture::Gizmo ? mHandle : gizmoMatrix(*selected, roots, pivot, mOperation);
		auto matrix = Matrix::Transpose(initial);
		const auto space = mOperation == ImGuizmo::SCALE ? ImGuizmo::LOCAL : mSpace;
		const auto operation = mOperation == ImGuizmo::ROTATE && std::ranges::any_of(roots, [](const auto& root) { return planarPhysics(*root); })
			? ImGuizmo::ROTATE_Z
			: mOperation;
		const float step = snapStep();
		const float snap[] = { step, step, step };
		const bool changed = ImGuizmo::Manipulate(
			transposedView.getData(), transposedProjection.getData(), operation, space, matrix.getData(), nullptr, mSnap ? snap : nullptr);
		const bool usingGizmo = ImGuizmo::IsUsing();
		overGizmo = ImGuizmo::IsOver();

		if ((usingGizmo || changed) && !active()) {
			start(selected, Gesture::Gizmo, initial);
		}
		if (changed && mGesture == Gesture::Gizmo) {
			change(Matrix::Transpose(matrix));
		}
	}
	if (mGesture == Gesture::Gizmo && !down) {
		finish(false);
	}
	const bool pickPressed = clicked && !active() && !overGizmo;
	auto* markers = showMarkers ? overlay : nullptr;
	auto guiHit = pickGui(scene, guiView, pixelExtent, markers, pickPressed, enabled);
	auto hit = pick(scene, camera->obj.get(), view, markers, pickPressed && !guiHit.object, physicsPicking && !enabled, previewOwnsClick && !enabled);
	overlay->PopClipRect();
	if (guiHit.object) {
		// In preview, interactive widgets keep their click. Screen emitters use their editor markers.
		if (!enabled && !screenEmitter(*guiHit.object)) {
			return;
		}
		hit = std::move(guiHit);
	}
	if (pickPressed && !hit && authoring && (enabled || !previewOwnsClick) && !ImGui::IsAnyItemActive()) {
		mScene = scene.lifetime;
		mMarquee = Marquee { io.MouseClickedPos[ImGuiMouseButton_Left], io.KeyCtrl, io.KeyShift };
	}
	else if (pickPressed && !hit && !io.KeyCtrl && !io.KeyShift) {
		SetSelection({});
	}
	if (pickPressed && hit) {
		const int id = hit->object->getIDInt();
		if (io.KeyCtrl || io.KeyShift || !IsSelected(id)) {
			SelectObject(id, io.KeyCtrl, io.KeyShift);
		}
		selected = selectionPivot();
		roots = SelectionRoots();
		if (enabled && !io.KeyCtrl && !io.KeyShift && canTransform()) {
			const bool gui = screenSpace(*selected);
			mSurfacePress = io.MouseClickedPos[ImGuiMouseButton_Left];
			mSurfaceMoved = false;
			const auto ray = (gui ? guiView : view).ray(mSurfacePress);
			mWorldStart = editPosition(*selected);
			start(selected, Gesture::Surface, Matrix::Translation(mWorldStart));
			mAnchor = ray.origin + ray.direction * hit->distance;
			mPlaneNormal = gui ? Vec3 { 0, 0, -1 } : camera->obj->tryGetTransform()->getWorldForward();
		}
	}

	if (mGesture == Gesture::Surface) {
		auto object = mObject.lock();
		const bool validCursor = ImGui::IsMousePosValid(&dragCursor);
		if (validCursor) {
			const float x = dragCursor.x - mSurfacePress.x;
			const float y = dragCursor.y - mSurfacePress.y;
			mSurfaceMoved |= x * x + y * y > io.MouseDragThreshold * io.MouseDragThreshold;
		}
		if (object && mSurfaceMoved && validCursor) {
			const auto ray = (screenSpace(*object) ? guiView : view).ray(dragCursor);
			const float denominator = ray.direction.dot(mPlaneNormal);
			if (std::abs(denominator) > 1e-6f) {
				const auto target = ray.origin + ray.direction * ((mAnchor - ray.origin).dot(mPlaneNormal) / denominator);
				auto displacement = target - mAnchor;
				if (mSnap) {
					for (int axis = 0; axis < 3; ++axis) {
						displacement[axis] = std::round(displacement[axis] / mMoveStep) * mMoveStep;
					}
				}
				change(Matrix::Translation(mWorldStart + displacement));
			}
		}
		if (down) {
			ImGui::SetNextFrameWantCaptureMouse(true);
		}
		else {
			finish(false);
		}
	}
}
}
#endif
