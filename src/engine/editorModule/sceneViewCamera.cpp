#include "sceneViewCamera.h"

#ifdef USE_EDITOR
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/modelRenderer.h"
#include "coreModule/ecs/components/virtualMeshRenderer.h"
#include "imgui.h"
#include "sceneEdits.h"
#include "sceneModule/scene.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace IKIGAI::EDITOR {
namespace {
	using Vec3 = MATH::Vector3f;
	using Projection = RENDER::Camera::ProjectionMode;

	RENDER::BoundingSphere objectBounds(ECS::Object& object) {
		auto transform = object.tryGetTransform();
		RENDER::BoundingSphere local {};
		std::shared_ptr<RENDER::ModelInterface> model;
		if (auto renderer = object.getComponent<ECS::ModelRenderer>()) {
			if (renderer->getFrustumBehaviour() == ECS::EFrustumBehaviour::CULL_CUSTOM) {
				local = renderer->getCustomBoundingSphere();
			}
			else {
				model = renderer->getModel();
			}
		}
		else if (auto lod = object.getComponent<ECS::ModelLODRenderer>()) {
			model = lod->getModelByDistance(0.f);
		}
		else if (auto mesh = object.getComponent<ECS::VirtualMeshRenderer>()) {
			model = mesh->getFallbackModel();
		}
		if (model) {
			local = model->getBoundingSphere();
		}
		const auto scale = transform->getWorldScale();
		return { transform->getWorldMatrix() * local.position, local.radius * std::max({ std::abs(scale.x), std::abs(scale.y), std::abs(scale.z) }) };
	}

	void includeBranch(ECS::Object& object, std::optional<RENDER::BoundingSphere>& bounds) {
		auto sphere = objectBounds(object);
		if (bounds) {
			RENDER::BoundingSphere merged {};
			merged.createFromTwo(*bounds, sphere);
			bounds = merged;
		}
		else {
			bounds = sphere;
		}
		for (auto& child : object.getChildren()) {
			if (child && child->isAlive() && child->getIsActive() && child->getIsVisible()) {
				includeBranch(*child, bounds);
			}
		}
	}
}

SceneViewCamera::SceneViewCamera() = default;
SceneViewCamera::~SceneViewCamera() = default;

bool SceneViewCamera::navigating() const {
	return mFlying;
}

void SceneViewCamera::activate(SCENE_SYSTEM::Scene& scene) {
	if (mCamera) {
		return;
	}

	// The renderer expects an ECS camera. Keep even its transform out of scene queries.
	if (!mWorld) {
		mWorld = std::make_unique<ECS::World>();
	}
	mCamera = std::make_shared<ECS::Object>(mWorld->createEntity(), "__SceneView", "", mWorld.get());
	mCamera->addComponent<ECS::CameraComponent>();
	auto camera = mCamera->getComponent<ECS::CameraComponent>();
	auto transform = mCamera->tryGetTransform();
	if (auto source = scene.findMainCamera()) {
		auto sourceTransform = source->obj->tryGetTransform();
		transform->setLocalPosition(sourceTransform->getWorldPosition());
		transform->setLocalRotation(sourceTransform->getWorldRotation());
		camera->setProjectionMode(source->getProjectionMode());
		camera->setSize(source->getSize());
		if (source->getFov() > 0 && source->getFov() < 179) {
			camera->setFov(source->getFov());
		}
		camera->setFar(std::max(10000.f, source->getFar()));
		camera->exposure = source->exposure;
		camera->setFrustumGeometryCulling(source->isFrustumGeometryCulling());
		camera->setFrustumGeometryBVHCulling(source->isFrustumGeometryBVHCulling());
		camera->setFrustumLightCulling(source->isFrustumLightCulling());
	}
	else {
		transform->setLocalPosition({ 0, 0, -5 });
		camera->setFar(10000.f);
	}
	scene.editorCamera = mCamera;
}

void SceneViewCamera::focus(float aspect) {
	std::optional<RENDER::BoundingSphere> bounds;
	for (auto& root : SelectionRoots()) {
		includeBranch(*root, bounds);
	}
	if (!bounds) {
		return;
	}
	auto camera = mCamera->getComponent<ECS::CameraComponent>();
	auto transform = mCamera->tryGetTransform();
	const float radius = bounds->radius > 0.001f ? bounds->radius * 1.15f : 1.5f;
	const float fit = std::min(1.f, aspect);
	float distance = radius + 1.f;
	if (camera->getProjectionMode() == Projection::ORTHOGRAPHIC) {
		camera->setSize(radius / fit);
	}
	else {
		// Use the tighter half-angle so portrait viewports also contain the sphere.
		const float tangent = std::tan(camera->getFov() * std::numbers::pi_v<float> / 360.f) * fit;
		distance = std::max(radius + camera->getNear() * 2.f, radius / std::sin(std::atan(tangent)));
	}
	camera->setFar(std::max(camera->getFar(), distance + radius * 2.f));
	transform->setLocalPosition(bounds->position - transform->getWorldForward() * distance);
}

void SceneViewCamera::update(SCENE_SYSTEM::Scene& scene, bool hovered, bool shortcuts, bool busy, float aspect) {
	if (mScene.lock() != scene.lifetime) {
		mCamera.reset();
		mScene = scene.lifetime;
		mFlying = false;
	}
	auto& io = ImGui::GetIO();
	const bool blocked = busy || io.AppFocusLost || io.WantTextInput || io.KeyCtrl || io.KeyAlt || io.KeySuper || ImGui::IsAnyItemActive()
		|| ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)
		|| ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
	const bool start = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
	mFlying = !blocked && (mFlying || start) && ImGui::IsMouseDown(ImGuiMouseButton_Right);
	const bool frameSelection = !blocked && shortcuts && !mFlying && ImGui::IsKeyPressed(ImGuiKey_F, false);
	const float wheel = !blocked && hovered ? io.MouseWheel : 0.f;
	if (!mFlying && !frameSelection && wheel == 0) {
		if (!mCamera && !scene.findMainCamera()) {
			activate(scene);
		}
		return;
	}
	activate(scene);
	if (frameSelection) {
		focus(aspect);
		return;
	}
	auto camera = mCamera->getComponent<ECS::CameraComponent>();
	auto transform = mCamera->tryGetTransform();
	if (!mFlying && camera->getProjectionMode() == Projection::ORTHOGRAPHIC) {
		camera->setSize(std::clamp(camera->getSize() * std::pow(.85f, wheel), .01f, 1e6f));
		return;
	}
	Vec3 forward = transform->getWorldForward();
	Vec3 offset = forward * (wheel * mSpeed * .25f);
	if (mFlying) {
		camera->setProjectionMode(Projection::PERSPECTIVE);
		if (!start && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
			const auto yaw = std::atan2(forward.x, forward.z) - io.MouseDelta.x * .004f;
			const auto pitch = std::clamp(std::asin(std::clamp(forward.y, -1.f, 1.f)) - io.MouseDelta.y * .004f, -1.55334f, 1.55334f);
			forward = { std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch) };
			transform->setLocalRotation(MATH::QuaternionF::LookAt(forward, Vec3::Up));
		}
		const auto axis = [](ImGuiKey positive, ImGuiKey negative) { return float(ImGui::IsKeyDown(positive)) - float(ImGui::IsKeyDown(negative)); };
		// CreateView uses +Z forward, so the first row of the view is forward cross up.
		const auto right = Vec3::Cross(forward, transform->getWorldRotation() * Vec3::Up);
		const auto direction
			= forward * axis(ImGuiKey_W, ImGuiKey_S) + right * axis(ImGuiKey_D, ImGuiKey_A) + Vec3::Up * axis(ImGuiKey_E, ImGuiKey_Q);
		offset += direction * (mSpeed * (io.KeyShift ? 4.f : 1.f) * std::min(io.DeltaTime, .1f) / std::max(1.f, direction.magnitude()));
	}
	transform->setLocalPosition(transform->getWorldPosition() + offset);
}

void SceneViewCamera::drawControls(SCENE_SYSTEM::Scene& scene) {
	ImGui::SeparatorText("Camera");
	ImGui::TextDisabled("RMB + WASD / QE   Shift: fast   F: focus");
	ImGui::SetNextItemWidth(95);
	ImGui::DragFloat("Fly speed", &mSpeed, .1f, .01f, 10000.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
	ImGui::SameLine();
	if (mCamera) {
		ImGui::BeginDisabled(!scene.findMainCamera());
		if (ImGui::Button("Game camera")) {
			scene.editorCamera.reset();
			mCamera.reset();
		}
		ImGui::EndDisabled();
	}
	else if (ImGui::Button("Free camera")) {
		activate(scene);
	}
}
}
#endif
