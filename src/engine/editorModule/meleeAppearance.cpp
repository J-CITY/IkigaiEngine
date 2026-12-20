#include "meleeAppearance.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/componentReference.inl"
#include "coreModule/ecs/components/characterCameraComponent.h"
#include "coreModule/ecs/components/materialRenderer.h"
#include "coreModule/ecs/components/meleeComponent.h"
#include "coreModule/ecs/components/modelRenderer.h"
#include "coreModule/ecs/components/thirdPersonController.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/modelManager.h"
#include <imgui.h>

namespace IKIGAI::EDITOR {
namespace {
	constexpr const char* palettes[] = { "sprout", "sunset", "berry", "poppy" };
	constexpr const char* styles[] = { "hiker", "cat", "lamp" };
	constexpr const char* expressions[] = { "calm", "happy", "angry" };

	struct Look {
		int palette = 0;
		int style = 0;
		int expression = 0;
	};
	// The editor has one combat window. Keep its selections across F4 toggles,
	// but let the scene own all GPU resources and invalidate references on reload.
	struct Preview {
		UTILS::WeakPtr<ECS::MeleeComponent> owner {};
		UTILS::WeakPtr<ECS::CharacterCameraComponent> camera {};
		UTILS::WeakPtr<ECS::ModelRenderer> model {};
		ECS::CharacterCameraComponent::Descriptor savedSettings {};
		float savedYaw = 0;
		float savedPitch = 0;
		float savedArm = 0;
		// Compensate for the off-centre framing so the sword stays beside the face.
		float orbit = 20.f;
		Look look {};
		std::string folder {};
		bool failed = false;
	};
	Preview preview {};

	bool showModel(ECS::ModelRenderer& renderer, const Look& look) {
		std::string path = preview.folder + "sprout";
		if (look.style || look.expression) {
			path += std::string("-") + styles[look.style] + "-" + expressions[look.expression];
		}
		auto model = RESOURCES::ServiceManager::Get<RESOURCES::ModelLoader>().loadResource(path + ".model");
		if (!model || model->getMeshes().empty()) {
			return false;
		}
		renderer.setModel(std::move(model));
		return true;
	}
	bool startPreview(ECS::MeleeComponent& game) {
		if (!game.player || !game.obj->getScene()) {
			return false;
		}
		auto controller = game.obj->getComponent<ECS::ThirdPersonController>();
		auto renderer = game.player->obj->getComponent<ECS::ModelRenderer>();
		if (!controller || controller->settings.Camera.empty() || !renderer || !renderer->getModel()) {
			return false;
		}
		auto camera = ECS::Resolve<ECS::CharacterCameraComponent>(*game.obj->getScene(), controller->settings.Camera);
		const auto original = renderer->getModel();
		const auto& path = original->getPath();
		// Synchronous imports expose the GLB path, prepared models the descriptor.
		if (!camera || !camera->settings.FirstPerson || !(path.ends_with("/sprout-fps.model") || path.ends_with("/sprout-fps.glb"))) {
			return false;
		}
		preview.folder = path.substr(0, path.rfind('/') + 1);
		if (!showModel(*renderer, preview.look)) {
			return false;
		}
		game.firstPersonModel = original;
		preview.model = renderer;
		preview.camera = camera;
		preview.savedSettings = camera->settings;
		preview.savedYaw = camera->yaw;
		preview.savedPitch = camera->pitch;
		preview.savedArm = camera->arm;
		camera->settings.FirstPerson = false;
		camera->settings.Distance = 1.95f;
		camera->settings.PivotHeight = 1.1f;
		camera->settings.ShoulderOffset = -.62f;
		camera->pitch = 5.f;
		camera->following = false;
		return true;
	}
	void label(const char* title) {
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(title);
		ImGui::SameLine(130.f);
		ImGui::SetNextItemWidth(-1.f);
	}
}

void EndMeleeAppearance(ECS::MeleeComponent& game) {
	if (!game.firstPersonModel || !preview.owner || preview.owner.get() != &game) {
		return;
	}
	if (preview.model) {
		preview.model->setModel(game.firstPersonModel);
	}
	if (preview.camera) {
		preview.camera->settings = preview.savedSettings;
		preview.camera->yaw = preview.savedYaw;
		preview.camera->pitch = preview.savedPitch;
		preview.camera->arm = preview.savedArm;
		preview.camera->following = false;
	}
	game.firstPersonModel.reset();
	preview.camera = nullptr;
	preview.model = nullptr;
}

void DrawMeleeAppearance(ECS::MeleeComponent& game) {
	if (!preview.owner || preview.owner.get() != &game) {
		if (preview.owner) {
			EndMeleeAppearance(*preview.owner);
		}
		preview = {};
		preview.owner = UTILS::WeakPtr<ECS::MeleeComponent>(&game);
	}
	try {
		if (!game.firstPersonModel && !startPreview(game)) {
			ImGui::TextDisabled("Предпросмотр Ростка недоступен.");
			return;
		}
		if (!preview.camera || !preview.model) {
			EndMeleeAppearance(game);
			return;
		}
		auto next = preview.look;
		label("Костюм");
		const bool repaint = ImGui::Combo("##coat", &next.palette, "Мята\0Закат\0Черника\0Мак\0");
		label("Аксессуар");
		bool reshape = ImGui::Combo("##style", &next.style, "Без аксессуара\0Кошачьи ушки\0Фонарик\0");
		label("Эмоция");
		reshape |= ImGui::Combo("##expression", &next.expression, "Спокойствие\0Радость\0Злость\0");
		label("Обзор");
		ImGui::SliderFloat("##orbit", &preview.orbit, -180.f, 180.f, "%.0f°", ImGuiSliderFlags_NoInput);
		preview.camera->yaw = preview.savedYaw + 180.f + preview.orbit;
		if (repaint) {
			const auto path = preview.folder + palettes[next.palette] + ".mat";
			auto material = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource(path);
			auto renderer = preview.model->obj->getComponent<ECS::MaterialRenderer>();
			preview.failed = !renderer || !material;
			if (!preview.failed) {
				renderer->setMaterial(0, std::move(material));
				renderer->obj->componentChangedEvent.run(renderer.get());
				preview.look.palette = next.palette;
			}
		}
		if (reshape) {
			preview.failed = !showModel(*preview.model, next);
			if (!preview.failed) {
				preview.look.style = next.style;
				preview.look.expression = next.expression;
			}
		}
	} catch (const std::exception&) {
		preview.failed = true;
	}
	if (preview.failed) {
		ImGui::TextWrapped("Не удалось загрузить этот облик Ростка.");
	}
}
}
#endif
