#include "spineShowcase.h"
#ifdef USE_EDITOR
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/spineDirectionalComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "coreModule/gui/components/spriteComponent.h"
#include "imgui.h"
#include "sceneModule/scene.h"
#include "spineInspector.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <string>

namespace IKIGAI::EDITOR {
namespace {
	constexpr std::array<const char*, 3> examples { "Left example", "Middle example", "Right example" };
	struct Model {
		const char* label;
		const char* actor;
		const char* gallery;
		const char* clip;
	};
	constexpr Model models[] { { "Robot", "Actor", "Left example", "walk" }, { "Roadster", "Roadster", "Roadster ensemble", "drive" },
		{ "Drone", "Drone", "Drone ensemble", "scan" }, { "Spider", "Spider", "Spider ensemble", "walk" },
		{ "Dragon", "Dragon", "Dragon ensemble", "fly" } };
	constexpr ImU32 aqua = IM_COL32(102, 225, 227, 255);
	constexpr ImU32 white = IM_COL32(237, 243, 249, 255);
	void centered(ImDrawList& draw, float x, float y, const char* text, ImU32 color, float size) {
		auto* font = ImGui::GetFont();
		const float width = ImGui::CalcTextSize(text).x * size / ImGui::GetFontSize();
		draw.AddText(font, size, { x - width * .5f, y }, color, text);
	}
}
const char* SpineShowcase::studioActor() const {
	return models[mModel].actor;
}
bool SpineShowcase::draw(SCENE_SYSTEM::Scene& scene, bool inspectorOpen) {
	auto actor = scene.findObjectByName("Actor");
	if (!actor) {
		return false;
	}
	if (mScene.lock() != scene.lifetime) {
		*this = SpineShowcase {};
		mScene = scene.lifetime;
	}
	const auto* vp = ImGui::GetMainViewport();
	const auto dt = ImGui::GetIO().DeltaTime;
	const auto previousMode = mMode;
	const int previousModel = mModel;
	const int previousFocus = mFocus;
	const bool wasGallery = mMode != Mode::Studio;
	if (wasGallery && ImGui::IsKeyPressed(ImGuiKey_F8, false)) {
		mClean = !mClean;
	}
	if (!mClean) {
		ImGui::SetNextWindowPos({ vp->Pos.x + 12, vp->Pos.y + 28 });
		ImGui::SetNextWindowSize({ std::max(300.f, vp->Size.x - 24), 74 });
		ImGui::Begin("Spine examples", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
		auto button = [&](Mode mode, const char* name) {
			if (mMode == mode) {
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.08f, .42f, .45f, 1.f));
			}
			const bool pressed = ImGui::Button(name);
			if (mMode == mode) {
				ImGui::PopStyleColor();
			}
			if (pressed && mMode != mode) {
				mMode = mode;
				mSpin = mode == Mode::Turntable || mode == Mode::Ensemble;
				mOrbit = 0.f;
				mTilt = 0.f;
				mPause = false;
				mCameraDirty = true;
			}
		};
		button(Mode::Studio, "Studio");
		ImGui::SameLine();
		button(Mode::Turntable, "Turntable");
		ImGui::SameLine();
		button(Mode::Gaze, "Follow cursor");
		ImGui::SameLine();
		button(Mode::Breakdown, "Breakdown");
		ImGui::SameLine();
		button(Mode::Ensemble, "Ensemble");
		if (mMode == Mode::Ensemble) {
			ImGui::SameLine();
			ImGui::SetNextItemWidth(118.f);
			if (ImGui::BeginCombo("Focus", mFocus < 0 ? "All" : models[mFocus].label)) {
				if (ImGui::Selectable("All", mFocus < 0)) {
					mFocus = -1;
				}
				for (int i = 0; i < static_cast<int>(std::size(models)); ++i) {
					if (ImGui::Selectable(models[i].label, mFocus == i)) {
						mFocus = i;
					}
				}
				ImGui::EndCombo();
			}
		}
		if (mMode == Mode::Studio) {
			ImGui::SameLine();
			ImGui::SetNextItemWidth(145.f);
			if (ImGui::BeginCombo("Model", models[mModel].label)) {
				for (int i = 0; i < static_cast<int>(std::size(models)); ++i) {
					if (ImGui::Selectable(models[i].label, i == mModel)) {
						mModel = i;
					}
				}
				ImGui::EndCombo();
			}
		}
		if (mMode != Mode::Studio) {
			ImGui::SameLine();
			ImGui::Checkbox("Pause", &mPause);
			ImGui::SameLine();
			ImGui::Checkbox("Labels", &mLabels);
			ImGui::SameLine();
			if (ImGui::Button("Hide UI (F8)")) {
				mClean = true;
			}
		}
		ImGui::SetNextItemWidth(155.f);
		if (ImGui::SliderFloat("Camera yaw", &mOrbit, -180.f, 180.f, "%.1f deg")) {
			mCameraDirty = true;
		}
		ImGui::SameLine();
		ImGui::SetNextItemWidth(120.f);
		if (ImGui::SliderFloat("Tilt", &mTilt, -75.f, 75.f, "%.1f deg")) {
			mCameraDirty = true;
		}
		ImGui::SameLine();
		ImGui::Checkbox("Orbit", &mSpin);
		ImGui::SameLine();
		if (ImGui::Button("Reset camera")) {
			mOrbit = 0.f;
			mTilt = 0.f;
			mSpin = false;
			mCameraDirty = true;
		}
		ImGui::End();
	}
	if (mSpin && !mPause) {
		mOrbit = std::remainder(mOrbit + dt * 28.f, 360.f);
		mCameraDirty = true;
	}
	if (mCameraDirty) {
		if (auto camera = scene.findMainCamera()) {
			auto transform = camera->obj->getTransform();
			const MATH::QuaternionF rotation(MATH::Vector3f { mTilt, mOrbit, 0 });
			transform->setLocalRotation(rotation);
			transform->setLocalPosition((rotation * MATH::Vector3f::Forward) * -7.f);
		}
		mCameraDirty = false;
	}
	const bool gallery = mMode != Mode::Studio;
	const bool ensemble = mMode == Mode::Ensemble;
	actor->setRuntimeHidden(gallery || mModel != 0);
	if (previousMode != mMode || previousModel != mModel || previousFocus != mFocus) {
		for (int i = 1; i < static_cast<int>(std::size(models)); ++i) {
			if (auto object = scene.findObjectByName(models[i].actor)) {
				object->setVisible(!gallery && i == mModel);
			}
			if (auto object = scene.findObjectByName(models[i].gallery)) {
				object->setVisible(ensemble && (mFocus < 0 || mFocus == i));
			}
		}
		for (size_t i = 0; i < examples.size(); ++i) {
			if (auto object = scene.findObjectByName(examples[i])) {
				object->setVisible(gallery && (!ensemble || (i == 0 && mFocus <= 0)));
			}
		}
	}
	if (!gallery) {
		return false;
	}

	const float width = vp->Size.x - (inspectorOpen && !mClean ? std::min(410.f, vp->Size.x * .35f) : 0.f);
	const float top = mClean ? 30.f : 108.f;
	const float height = std::max(100.f, vp->Size.y - top);
	const float column = width / 3.f;
	const float size = std::min(column * 1.18f, height * .73f);
	const float baseline = top + height * .48f + size * .36f;
	auto* draw = ImGui::GetBackgroundDrawList();
	if (ensemble) {
		// Gallery instances keep studio edits, including hidden slots, independent.
		for (int i = 0; i < static_cast<int>(std::size(models)); ++i) {
			const auto& model = models[i];
			auto object = scene.findObjectByName(model.gallery);
			if (!object || !object->getIsVisible()) {
				continue;
			}
			auto spine = object->getComponent<ECS::SpineComponent>();
			auto dir = object->getComponent<ECS::SpineDirectionalComponent>();
			if (!spine || !dir || !dir->bind(spine->spine)) {
				continue;
			}
			auto& controller = *spine->spine;
			if (controller.currentAnimation != model.clip) {
				controller.setAnimation(model.clip, true);
			}
			controller.update(mPause ? 0.f : dt);
			dir->enabled = true;
			dir->followCamera = true;
			dir->yaw = i == 4 ? 60.f : 30.f;
			for (auto& joint : dir->directions()) {
				joint.yaw = 0.f;
				joint.rotation = 0.f;
			}
			const bool solo = mFocus >= 0;
			const bool lower = i >= 3;
			const float cell = solo ? width : width / (lower ? 2.f : 3.f);
			const float x = solo ? width * .5f : cell * (.5f + (lower ? i - 3 : i));
			const float y = top + height * (solo ? .46f : lower ? .70f : .21f);
			const float fraction = solo ? (i == 4 ? 1.05f : .95f) : (i == 0 ? .50f : i == 4 ? .71f : lower ? .58f : .46f);
			const float extent = std::min(cell * .91f, height * fraction);
			const float scale = extent / std::max(1.f, controller._skeletonData->getWidth());
			object->getTransform()->setLocalScale({ scale, -scale, 1 });
			object->getTransform()->setLocalPosition({ x, y + (i == 0 ? extent * .34f : 0.f), 0 });
			if (mLabels) {
				centered(*draw, vp->Pos.x + x,
					vp->Pos.y + top
						+ height
							* (solo			? .91f
									: lower ? .945f
											: .417f),
					model.label, aqua, std::clamp(width * .016f, 14.f, 23.f));
			}
		}
		return true;
	}
	const bool gaze = mMode == Mode::Gaze;
	const bool breakdown = mMode == Mode::Breakdown;
	const auto mouse = ImGui::GetMousePos();
	if (mLabels) {
		const char* title = gaze ? "Independent gaze" : breakdown ? "From motion to projection" : "One walk, three viewpoints";
		centered(*draw, vp->Pos.x + width * .5f, vp->Pos.y + top + height * .04f, title, white, std::clamp(width * .027f, 17.f, 34.f));
	}
	for (int i = 0; i < 3; ++i) {
		auto object = scene.findObjectByName(examples[i]);
		if (!object) {
			continue;
		}
		auto spine = object->getComponent<ECS::SpineComponent>();
		auto dir = object->getComponent<ECS::SpineDirectionalComponent>();
		if (!spine || !dir || !spine->spine || !dir->bind(spine->spine)) {
			continue;
		}
		auto& controller = *spine->spine;
		const float x = (i + .5f) * column;
		float scale = size / std::max(1.f, controller._skeletonData->getWidth());
		object->getTransform()->setLocalScale({ scale, -scale, 1 });
		object->getTransform()->setLocalPosition({ x, baseline, 0 });
		const std::string clip = gaze ? "idle" : "walk";
		if (controller.currentAnimation != clip) {
			controller.setAnimation(clip, true);
		}
		controller.update(mPause ? 0.f : dt);
		dir->enabled = !breakdown || i != 0;
		dir->followCamera = true;
		dir->yaw = breakdown ? 45.f : gaze ? 45.f * (1 - i) : 45.f * i;
		dir->elevation = 0.f;
		for (auto& part : dir->directions()) {
			if (part.bone != "Head") {
				continue;
			}
			if (!gaze) {
				part.yaw = 0.f;
				part.rotation = 0.f;
			}
			else if (!mPause && ImGui::IsMousePosValid()) {
				const float dx = (mouse.x - vp->Pos.x - x) / column;
				const float dy = (mouse.y - vp->Pos.y - baseline + size * .58f) / column;
				const float target = -std::atan2(dx, .55f) * 180.f / std::numbers::pi_v<float>;
				part.yaw = std::clamp(std::remainder(target - dir->viewYaw(), 360.f), -100.f, 100.f);
				part.rotation = std::clamp(dy * dx * 18.f, -14.f, 14.f);
			}
		}
		if (breakdown && i == 2) {
			drawSpineBones(scene, *object, false, true);
		}
		if (mLabels) {
			constexpr const char* stages[] { "Spine animation", "Projected parts", "Bones and bounds" };
			char angle[64] {};
			const float view = std::remainder(dir->directions().front().selectedYaw, 360.f);
			std::snprintf(angle, sizeof(angle), gaze ? "Body  %+.0f deg" : "View  %+.0f deg", view);
			const float labelY = vp->Pos.y + top + height * .88f;
			const float center = vp->Pos.x + x;
			draw->AddLine({ center - 18, labelY - 12 }, { center + 18, labelY - 12 }, aqua, 2.f);
			centered(*draw, center, labelY, breakdown ? stages[i] : angle, white, std::clamp(column * .05f, 13.f, 22.f));
		}
	}
	if (gaze && ImGui::IsMousePosValid() && !ImGui::GetIO().WantCaptureMouse) {
		draw->AddCircle(mouse, 13.f, aqua, 24, 2.f);
		draw->AddCircleFilled(mouse, 3.f, aqua);
	}
	return true;
}
}
#endif
