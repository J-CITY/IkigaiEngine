#include "destructionEditor.h"
#if defined(USE_EDITOR) && USE_PHYSICS_3D
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/destructibleMeshComponent.h"
#include "coreModule/ecs/object.h"
#include "imgui.h"
#include "physicsModule/characterMotor.h"
#include "sceneModule/scene.h"
#include "scenePicking.h"
#include <algorithm>
#include <unordered_map>

namespace IKIGAI::EDITOR {
namespace {
	using Vec3 = MATH::Vector3f;
	using Component = ECS::DestructibleMeshComponent;
	struct Section {
		unsigned impacts = 0;
		std::uint64_t excavation = 0;
		std::uint64_t detachment = 0;
		std::uint64_t struckPiece = 0;
		Vec3 point {};
		Vec3 impulse {};
		Vec3 surfaceNormal {};
		bool loose = false;
	};
	struct Playground {
		std::weak_ptr<void> scene {};
		std::unordered_map<ECS::Entity, Section> sections {};
		std::string message {};
		double nextShot = 0;
		double flashUntil = 0;
		ImVec2 flash {};
	};
	void releaseRoof(SCENE_SYSTEM::Scene& scene, Playground& state, ECS::Object& support) {
		// Each authored bay shares a tag. Its roof is seated on the gable and the window wall.
		for (const auto& object : scene.getObjects()) {
			if (object->getTag() != support.getTag()
				|| object->tryGetTransform()->getWorldPosition().y <= support.tryGetTransform()->getWorldPosition().y) {
				continue;
			}
			auto component = object->getComponent<Component>();
			auto& section = state.sections[object->getID()];
			if (component && !section.loose && !section.detachment) {
				section.detachment = component->setSupportAnchorEnabled(1, false);
			}
		}
	}
	void updateDamage(SCENE_SYSTEM::Scene& scene, Playground& state) {
		for (const auto& object : scene.getObjects()) {
			auto found = state.sections.find(object->getID());
			if (found == state.sections.end()) {
				continue;
			}
			auto component = object->getComponent<Component>();
			if (!component) {
				continue;
			}
			auto& section = found->second;
			if (section.excavation) {
				auto result = component->requestResult(section.excavation);
				if (result && result->stage == DESTRUCTION::RequestStage::Completed) {
					section.excavation = 0;
					if (result->status == DESTRUCTION::SliceStatus::Split) {
						++section.impacts;
					}
					else if (section.impacts && !section.detachment
						&& (result->status == DESTRUCTION::SliceStatus::BudgetExceeded || result->status == DESTRUCTION::SliceStatus::TooSmall
							|| result->status == DESTRUCTION::SliceStatus::UnsupportedMesh)) {
						// A damaged section that can no longer be chipped within the geometry budget breaks at its authored joint.
						section.detachment = component->setSupportAnchorEnabled(1, false);
					}
					else if (!result->error.empty()) {
						state.message = result->error;
					}
				}
			}
			if (!section.detachment) {
				continue;
			}
			auto result = component->supportAnchorResult(section.detachment);
			if (!result || result->status == DESTRUCTION::SupportAnchorStatus::Queued) {
				continue;
			}
			section.detachment = 0;
			if (result->status != DESTRUCTION::SupportAnchorStatus::Applied && result->status != DESTRUCTION::SupportAnchorStatus::Unchanged) {
				state.message = result->error;
				continue;
			}
			section.loose = true;
			for (const auto& piece : component->pieces()) {
				if (piece.id == section.struckPiece) {
					scene.physics3d().applyImpulse(piece.body, section.impulse, section.point);
				}
			}
			releaseRoof(scene, state, *object);
		}
	}
	void fire(SCENE_SYSTEM::Scene& scene, Playground& state, const SceneRay& ray, ImVec2 mouse) {
		const auto hit
			= PHYSICS::CHARACTER::raycast(scene.physics3d(), ray.origin, ray.direction * ray.length, { .layer = ~0u, .staticsOnly = false });
		if (!hit) {
			return;
		}
		for (const auto& object : scene.getObjects()) {
			auto component = object->getComponent<Component>();
			if (!component) {
				continue;
			}
			const auto& pieces = component->pieces();
			const auto piece = std::ranges::find(pieces, hit.body, &DESTRUCTION::DestructiblePiece::body);
			if (piece == pieces.end() || component->pendingRequests()) {
				continue;
			}
			state.flash = mouse;
			state.flashUntil = ImGui::GetTime() + .15;
			state.message.clear();
			auto& section = state.sections[object->getID()];
			const auto impulse = (ray.direction * 3.5f + Vec3 { 0, .8f, 0 }) * piece->mass;
			if (scene.physics3d().body(hit.body)->type == PHYSICS::BodyType::Dynamic) {
				scene.physics3d().applyImpulse(hit.body, impulse, hit.point);
				return;
			}
			section.struckPiece = piece->id;
			section.point = hit.point;
			section.impulse = impulse;
			if (section.impacts >= 2) {
				section.detachment = component->setSupportAnchorEnabled(1, false);
			}
			else {
				// A corner chips the finish. The next impact knocks a larger plug out along the masonry axes.
				const bool shallow = section.impacts == 0;
				if (shallow) {
					section.surfaceNormal = hit.normal;
				}
				const float radius = shallow ? .17f : .35f;
				const auto center = hit.point + hit.normal * (shallow ? .12f : -.05f);
				const auto orientation = shallow ? MATH::QuaternionF(Vec3 { 24, 31, 17 }) : scene.physics3d().body(hit.body)->getOrientation();
				// The plug must clear the wall along its exterior normal, even if the ray now hits a sloping crater face.
				const auto outward = section.surfaceNormal.dot(ray.direction) < -.25f ? section.surfaceNormal : hit.normal;
				const auto eject = outward * (piece->mass * 4.f);
				section.excavation = component->cutoutBox(piece->id, center, { radius, radius * .85f, radius }, orientation, eject);
			}
			return;
		}
	}
}
void DrawDestructionPlayground(SCENE_SYSTEM::Scene& scene, bool acceptSceneClick) {
	static Playground state {};
	if (state.scene.lock() != scene.lifetime) {
		state = {};
		state.scene = scene.lifetime;
	}
	updateDamage(scene, state);
	const auto* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos({ viewport->Pos.x + 12, viewport->Pos.y + ImGui::GetFrameHeight() + 8 }, ImGuiCond_FirstUseEver);
	if (ImGui::Begin("Destruction Playground", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
		ImGui::TextUnformatted("Click or hold LMB to fire.\nKeep hitting a wall to bring down its roof section.");
		if (ImGui::Button("Reset cottage")) {
			for (const auto& object : scene.getObjects()) {
				if (auto component = object->getComponent<Component>()) {
					component->reset();
				}
			}
			state = {};
			state.scene = scene.lifetime;
		}
		unsigned dents = 0;
		unsigned loose = 0;
		for (const auto& [entity, section] : state.sections) {
			dents += section.impacts;
			loose += section.loose;
		}
		ImGui::Text("Local impacts: %u    Loose sections: %u", dents, loose);
		if (!state.message.empty()) {
			ImGui::TextWrapped("%s", state.message.c_str());
		}
	}
	ImGui::End();
	const bool pressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
	const auto mouse = pressed ? ImGui::GetIO().MouseClickedPos[ImGuiMouseButton_Left] : ImGui::GetMousePos();
	const auto now = ImGui::GetTime();
	const bool firing = pressed || (ImGui::IsMouseDown(ImGuiMouseButton_Left) && now >= state.nextShot);
	if (firing && acceptSceneClick && !ImGui::GetIO().WantCaptureMouse && viewport->Size.x > 0 && viewport->Size.y > 0
		&& ImGui::IsMouseHoveringRect(viewport->Pos, { viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y }, false)) {
		state.nextShot = now + .22;
		if (auto camera = scene.findMainCamera()) {
			const auto& optics = camera->getCamera();
			const auto inverse = MATH::Matrix4f::Inverse(optics.getProjectionMatrix() * optics.getViewMatrix());
			const auto ray = unprojectSceneRay(
				inverse, { (mouse.x - viewport->Pos.x) * 2.f / viewport->Size.x - 1.f, 1.f - (mouse.y - viewport->Pos.y) * 2.f / viewport->Size.y });
			if (ray.length > 0) {
				fire(scene, state, ray, mouse);
			}
		}
	}
	if (now < state.flashUntil) {
		auto* draw = ImGui::GetBackgroundDrawList();
		draw->AddLine({ state.flash.x + 26, state.flash.y + 38 }, state.flash, IM_COL32(255, 211, 134, 180), 2);
		draw->AddCircle(state.flash, 5, IM_COL32(255, 230, 172, 230), 8, 2);
	}
}
}
#endif
