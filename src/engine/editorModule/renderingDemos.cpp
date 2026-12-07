#include "renderingDemos.h"
#include <nlohmann/json.hpp>

#ifdef USE_EDITOR
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/directionalSpriteComponent.h"
#include "coreModule/ecs/components/forceField2dComponent.h"
#include "coreModule/ecs/components/materialRenderer.h"
#include "coreModule/ecs/components/particleSystemComponent.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/pointLight.h"
#include "coreModule/ecs/components/spineDirectionalComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "coreModule/ecs/components/virtualMeshRenderer.h"
#include "coreModule/gui/components/spriteComponent.h"
#include "imgui.h"
#include "prefabEditor.h"
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/gameRenderer.h"
#include "renderModule/virtualGeometry/virtualGeometryRenderer.h"
#include "renderModule/virtualGeometry/virtualMeshAsset.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/scene.h"
#include <algorithm>
#include <optional>

namespace IKIGAI::EDITOR {
namespace {
	RENDER::GameRenderer* gameRenderer() {
		return dynamic_cast<RENDER::GameRenderer*>(&RESOURCES::ServiceManager::Get<RENDER::GameRendererInterface>());
	}

	constexpr char IndirectWeightUniform[] = "data_UBOIndirectWeight";

	RENDER::PipelineStage* screenProbeCompose(const RENDER::GameRendererInterface& renderer) {
		const auto& pipeline = renderer.getCurrentPipeline();
		if (pipeline.mDescriptor.Name != "hybrid-sp" || !pipeline.mDescriptor.ScreenProbes.Enabled) {
			return nullptr;
		}
		const auto stage = std::ranges::find_if(pipeline.mStages, [](const auto& entry) { return entry->mName == "Compose"; });
		return stage == pipeline.mStages.end() ? nullptr : stage->get();
	}

	void bypassProbeContribution(RENDER::PipelineStage& compose, bool bypass) {
		auto& constants = compose.mResolved.Constants;
		const auto override = std::ranges::find_if(constants, [](const auto& constant) { return constant.first == IndirectWeightUniform; });
		if (bypass && override == constants.end()) {
			constants.emplace_back(IndirectWeightUniform, 0.f);
		}
		else if (!bypass && override != constants.end()) {
			constants.erase(override);
		}
	}

	void placeDemoPanel() {
		const auto* viewport = ImGui::GetMainViewport();
		ImGui::SetNextWindowPos({ viewport->Pos.x + 12, viewport->Pos.y + ImGui::GetFrameHeight() + 10 }, ImGuiCond_Appearing);
	}

	bool beginDemoPanel(const char* title) {
		placeDemoPanel();
		return ImGui::Begin(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
	}

	void resetDemoButton(const char* path) {
		if (ImGui::Button("Reset simulation")) {
			PREFABS::Try([path] { PREFABS::Manager().loadFromFileAsync(path); });
		}
	}

	template <typename Component> void drawWindControl(SCENE_SYSTEM::Scene& scene, const char* name, int axis) {
		const auto wind = scene.findObjectByName(name);
		if (!wind) {
			return;
		}
		if (const auto field = wind->getComponent<Component>()) {
			auto vector = field->getVector();
			ImGui::SetNextItemWidth(170.f);
			if (ImGui::SliderFloat("Wind speed", &vector[axis], -12.f, 12.f, "%.1f m/s")) {
				field->setVector(vector);
			}
		}
	}

	template <int Dimension> void replayParticles(SCENE_SYSTEM::Scene& scene, const char* name, bool eventsEnabled) {
		const auto object = scene.findObjectByName(name);
		if (!object) {
			return;
		}
		if (const auto system = object->getComponent<ECS::ParticleSystemComponent<Dimension>>()) {
			system->setEventSpawnsEnabled(eventsEnabled);
			system->restart(system->getDescriptor().Seed);
		}
	}
}

void ScreenProbeRoomControls::reset() {
	if (!mIndirect) {
		if (auto* game = gameRenderer()) {
			if (auto* compose = screenProbeCompose(*game)) {
				bypassProbeContribution(*compose, false);
			}
		}
	}
	mIndirect = true;
}

void ScreenProbeRoomControls::draw(SCENE_SYSTEM::Scene& scene) {
	auto* game = gameRenderer();
	if (!game) {
		return;
	}
	placeDemoPanel();
	if (ImGui::Begin("Lumen-style | Screen Probe GI", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
		const auto features = RENDER::DriverInterface::Get()->gpuFeatures();
		if (auto* compose = screenProbeCompose(*game); compose && features.Compute && features.HalfFloatTextures) {
			const bool changed = ImGui::Checkbox("Indirect lighting", &mIndirect);
			// Keep the probe history warm during the comparison and bypass its contribution in composition.
			if (changed || !mIndirect) {
				bypassProbeContribution(*compose, !mIndirect);
			}
		}
		else {
			ImGui::TextUnformatted("Screen probes require the hybrid-sp pipeline and compute support.");
		}
		if (const auto light = scene.findObjectByName("Bounce light")) {
			auto* transform = light->tryGetTransform();
			auto position = transform->getLocalPosition();
			ImGui::SetNextItemWidth(170.f);
			if (ImGui::SliderFloat("Light position", &position.x, -3.3f, 3.3f, "%.2f m")) {
				transform->setLocalPosition(position);
			}
		}
	}
	ImGui::End();
}

void DrawVirtualGeometryGallery(SCENE_SYSTEM::Scene& scene) {
	auto* game = gameRenderer();
	const auto centerRing = scene.findObjectByName("Bronze ring");
	if (!game || !centerRing) {
		return;
	}
	const auto mesh = centerRing->getComponent<ECS::VirtualMeshRenderer>();
	if (!mesh) {
		return;
	}
	placeDemoPanel();
	if (ImGui::Begin("Nanite-style | Virtual Geometry", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
		const auto& renderer = game->virtualGeometry();
		const auto& frame = renderer.lastFrame();
		if (const auto& asset = mesh->getAsset()) {
			ImGui::Text("Source triangles per ring  %u", asset->leafTriangleCount());
		}
		else {
			ImGui::TextWrapped("%s", mesh->getLoadError().c_str());
		}
		if (frame.ClusterInstances) {
			ImGui::Text("Visible  %u clusters / %u triangles", frame.VisibleClusters, frame.VisibleTriangles);
			ImGui::Text("Selection  %s", frame.GpuSelection ? "GPU" : "CPU");
		}
		else if (frame.FallbackInstances) {
			ImGui::TextUnformatted("Fallback meshes active. Cluster rendering requires Vulkan or DirectX 12.");
		}

		ImGui::BeginDisabled(!frame.ClusterInstances);
		int debug = static_cast<int>(mesh->getDebugMode());
		float threshold = mesh->getErrorThreshold();
		ImGui::SetNextItemWidth(155.f);
		const bool debugChanged = ImGui::Combo("Color by", &debug, "Material\0Cluster\0LOD level\0Group\0");
		ImGui::SetNextItemWidth(155.f);
		const bool thresholdChanged = ImGui::SliderFloat("LOD error", &threshold, 0.f, 12.f, "%.1f px");
		ImGui::EndDisabled();
		if (debugChanged || thresholdChanged) {
			for (const auto& object : scene.getObjects()) {
				if (const auto ring = object->getComponent<ECS::VirtualMeshRenderer>()) {
					ring->setDebugMode(static_cast<VG::VirtualMeshDebugMode>(debug));
					ring->setErrorThreshold(threshold);
				}
			}
		}

		if (const auto camera = scene.findMainCamera()) {
			const auto transform = camera->obj->tryGetTransform();
			if (ImGui::Button("Near")) {
				transform->setLocalPosition({ 0, 2.75f, -4.7f });
			}
			ImGui::SameLine();
			if (ImGui::Button("Gallery")) {
				transform->setLocalPosition({ 0, 3.3f, -9.8f });
			}
			ImGui::SameLine();
			if (ImGui::Button("Far")) {
				transform->setLocalPosition({ 0, 4.3f, -18.f });
			}
		}
	}
	ImGui::End();
}

void DrawFurRabbit(SCENE_SYSTEM::Scene& scene) {
	const auto rabbit = scene.findObjectByName("Rabbit");
	if (!rabbit) {
		return;
	}
	const auto materials = rabbit->getComponent<ECS::MaterialRenderer>();
	if (!materials) {
		return;
	}
	const auto& names = materials->getMaterialNames();
	const auto coat = std::ranges::find(names, "Coat");
	if (coat == names.end() || !materials->GetMaterialAtIndex(static_cast<unsigned>(coat - names.begin()))) {
		return;
	}
	if (beginDemoPanel("Rabbit | Shell Fur")) {
		const auto current = materials->GetMaterialAtIndex(static_cast<unsigned>(coat - names.begin()));
		auto deformation = current->deformation();
		bool enabled = deformation.Mode == RENDER::DeformationMode::Fur;
		bool changed = ImGui::Checkbox("Show fur", &enabled);
		ImGui::BeginDisabled(!enabled);
		ImGui::SetNextItemWidth(145.f);
		changed |= ImGui::SliderFloat("Fur length", &deformation.FurLength, 0.025f, 0.22f, "%.3f m");
		ImGui::SetNextItemWidth(145.f);
		changed |= ImGui::SliderFloat("Density", &deformation.FurDensity, 0.25f, 1.f);
		int shells = static_cast<int>(deformation.FurShells);
		ImGui::SetNextItemWidth(145.f);
		changed |= ImGui::SliderInt("Shells", &shells, 2, 32);
		ImGui::EndDisabled();
		if (changed) {
			deformation.Mode = enabled ? RENDER::DeformationMode::Fur : RENDER::DeformationMode::None;
			deformation.FurShells = static_cast<unsigned>(shells);
			PREFABS::Try([&] {
				for (const char* name : { "Coat", "Tail" }) {
					const auto slot = std::ranges::find(names, name);
					if (slot == names.end()) {
						continue;
					}
					const auto index = static_cast<unsigned>(slot - names.begin());
					if (const auto material = materials->GetMaterialAtIndex(index)) {
						auto descriptor = material->getDescriptor();
						descriptor.Deformation = deformation;
						materials->setMaterial(index, RENDER::DriverInterface::Get()->createMaterial(descriptor));
					}
				}
			});
		}
		auto rotation = rabbit->tryGetTransform()->getLocalRotationDeg();
		ImGui::SetNextItemWidth(145.f);
		if (ImGui::SliderFloat("Turntable", &rotation.y, -180.f, 180.f, "%.0f deg")) {
			rabbit->tryGetTransform()->setLocalRotationDeg(rotation);
		}
	}
	ImGui::End();
}

void DrawClothWind(SCENE_SYSTEM::Scene& scene, bool planar) {
	if (beginDemoPanel(planar ? "2D Cloth | Wind" : "3D Cloth | Wind")) {
		if (planar) {
#if USE_PHYSICS_2D
			drawWindControl<ECS::ForceField2DComponent>(scene, "2D Wind", 0);
#endif
		}
		else {
#if USE_PHYSICS_3D
			drawWindControl<ECS::ForceField3DComponent>(scene, "Wind", 2);
#endif
		}
		resetDemoButton(planar ? Cloth2DPath : Cloth3DPath);
	}
	ImGui::End();
}

void DrawSoftBodyDemo() {
	if (beginDemoPanel("3D Soft Body")) {
		resetDemoButton(SoftBodyPath);
	}
	ImGui::End();
}

void LayeredSpineControls::draw(SCENE_SYSTEM::Scene& scene, bool directionalRig, bool inspectorOpen, const char* actorName) {
	const auto actor = scene.findObjectByName(actorName);
	std::shared_ptr<RENDER::SPINE::SpineController> controller;
	if (actor) {
		if (auto component = actor->getComponent<ECS::SpineComponent>()) {
			controller = component->spine;
		}
	}
	UTILS::WeakPtr<ECS::SpineDirectionalComponent> directional;
	if (actor) {
		directional = actor->getComponent<ECS::SpineDirectionalComponent>();
	}
	if (directional) {
		auto* viewport = ImGui::GetMainViewport();
		ImGui::SetNextWindowPos({ viewport->Pos.x + 12.f, viewport->Pos.y + 110.f }, ImGuiCond_Appearing);
		ImGui::SetNextWindowSizeConstraints({ 0, 0 }, { 350.f, std::max(150.f, viewport->Size.y - 120.f) });
	}
	const bool open = directional ? ImGui::Begin("Directional Spine", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)
								  : beginDemoPanel(directionalRig ? "Directional Rig" : "Layered Spine");
	if (!controller || !controller->_drawable) {
		if (open) {
			ImGui::TextUnformatted("Could not load the Spine skeleton or atlas.");
		}
		ImGui::End();
		return;
	}
	auto& drawable = *controller->_drawable;
	auto& data = *controller->_skeletonData;
	if (mController.lock() != controller) {
		mController = controller;
		mDisplayWidth = 0.f;
		mDisplayHeight = 0.f;
		mClips.clear();
		mBone = 1;
		mRotation = 0.f;
		mClip = 0;
		mView = 0;
		mPaused = false;
		// Sprite Baker emits one animation per view, in capture order.
		auto& animations = data.getAnimations();
		for (size_t i = 0; i < animations.size(); ++i) {
			const std::string name = animations[i]->getName().buffer();
			const auto suffix = name.rfind("_v");
			const bool numbered
				= suffix != std::string::npos && suffix + 2 < name.size() && name.find_first_not_of("0123456789", suffix + 2) == std::string::npos;
			const auto clip = numbered && !directional ? name.substr(0, suffix) : name;
			auto group = std::ranges::find(mClips, clip, &Clip::name);
			if (group == mClips.end()) {
				mClips.push_back({ clip, { name } });
				if (clip == (directional ? "idle" : "walk")) {
					mClip = static_cast<int>(mClips.size()) - 1;
				}
			}
			else {
				group->views.push_back(name);
			}
		}
		if (!mClips.empty() && mClips[mClip].views.size() > 1) {
			mView = 1;
		}
	}

	// Fit on load and resize. Leave inspector and gizmo edits intact between resizes.
	const auto display = ImGui::GetIO().DisplaySize;
	if (display.x > 0.f && display.y > 0.f && (display.x != mDisplayWidth || display.y != mDisplayHeight || mInspectorOpen != inspectorOpen)) {
		mInspectorOpen = inspectorOpen;
		mDisplayWidth = display.x;
		mDisplayHeight = display.y;
		const float margin = std::min(280.f, display.x * .36f);
		const float right = inspectorOpen ? std::min(410.f, display.x * .35f) : 0.f;
		const float scale = std::min(
			(display.x - margin - right) / std::max(1.f, data.getWidth()), display.y * (directional ? .79f : .85f) / std::max(1.f, data.getHeight()));
		const auto transform = actor->getTransform();
		// Spine already uses Y-down. Compensate for the GUI pass negating vertex Y.
		transform->setLocalScale({ scale, -scale, 1.f });
		// The additional studio models are baked around their bounding-box center.
		const bool centered = directional && std::string_view(actorName) != "Actor";
		transform->setLocalPosition(
			{ (display.x + margin - right) * .5f, centered ? (display.y + 100.f) * .5f : display.y * (directional ? .84f : .8f), 0.f });
	}

	if (open) {
		if (directional) {
			ImGui::PushItemWidth(146.f);
			ImGui::Checkbox("Apply projections", &directional->enabled);
			ImGui::Checkbox("Follow camera", &directional->followCamera);
			ImGui::SameLine();
			ImGui::Checkbox("Smooth views", &directional->smoothViews);
			ImGui::SliderFloat(directional->followCamera ? "Yaw offset" : "Yaw", &directional->yaw, -180.f, 180.f, "%.1f deg");
			ImGui::SliderFloat(directional->followCamera ? "Tilt offset" : "Elevation", &directional->elevation, -90.f, 90.f, "%.1f deg");
			if (directional->bind(controller)) {
				auto parts = directional->directions();
				if (mBone >= static_cast<int>(parts.size())) {
					mBone = 0;
				}
				if (ImGui::BeginCombo("Joint", parts[mBone].bone.c_str(), ImGuiComboFlags_HeightLargest)) {
					for (int i = 0; i < static_cast<int>(parts.size()); ++i) {
						if (ImGui::Selectable(parts[i].bone.c_str(), i == mBone)) {
							mBone = i;
						}
					}
					ImGui::EndCombo();
				}
				auto& part = parts[mBone];
				ImGui::SliderFloat("Local yaw", &part.yaw, -180.f, 180.f, "%.1f deg");
				ImGui::SliderFloat("Local pitch", &part.elevation, -90.f, 90.f, "%.1f deg");
				ImGui::SliderFloat("2D rotation", &part.rotation, -180.f, 180.f, "%.1f deg");
				ImGui::Text("Image yaw %.0f, elevation %.0f", part.selectedYaw, part.selectedElevation);
				if (ImGui::Button("Reset joints")) {
					for (auto& joint : parts) {
						joint.yaw = 0.f;
						joint.elevation = 0.f;
						joint.rotation = 0.f;
					}
				}
			}
			else {
				ImGui::TextUnformatted("Cannot bind projections. See log.");
			}
			ImGui::PopItemWidth();
		}
		if (!mClips.empty()) {
			ImGui::PushItemWidth(155.f);
			if (!directionalRig && ImGui::BeginCombo("Animation", mClips[mClip].name.c_str())) {
				for (int i = 0; i < static_cast<int>(mClips.size()); ++i) {
					if (ImGui::Selectable(mClips[i].name.c_str(), i == mClip)) {
						mClip = i;
						mView = std::min(mView, static_cast<int>(mClips[i].views.size()) - 1);
					}
				}
				ImGui::EndCombo();
			}
			if (!directional) {
				const int count = static_cast<int>(mClips[mClip].views.size());
				if (ImGui::ArrowButton("Previous view", ImGuiDir_Left)) {
					mView = (mView + count - 1) % count;
				}
				ImGui::SameLine();
				if (ImGui::ArrowButton("Next view", ImGuiDir_Right)) {
					mView = (mView + 1) % count;
				}
				ImGui::SameLine();
				ImGui::Text("View %d / %d", mView + 1, count);
			}
			auto& bones = drawable.getSkeleton()->getBones();
			if (!directionalRig) {
				ImGui::Checkbox("Pause", &mPaused);
			}
			else if (bones.size() > 1) {
				if (ImGui::BeginCombo("Bone", bones[mBone]->getData().getName().buffer())) {
					for (int i = 1; i < static_cast<int>(bones.size()); ++i) {
						if (ImGui::Selectable(bones[i]->getData().getName().buffer(), i == mBone)) {
							mBone = i;
							mRotation = 0.f;
						}
					}
					ImGui::EndCombo();
				}
				ImGui::SliderFloat("Rotation", &mRotation, -180.f, 180.f, "%.1f deg");
				if (ImGui::Button("Reset rotation")) {
					mRotation = 0.f;
				}
			}
			ImGui::PopItemWidth();
		}
		ImGui::SeparatorText("Layers");
		if (directional) {
			ImGui::BeginChild("Slots", ImVec2(245.f, 190.f));
		}
		const bool show = ImGui::Button("Show all");
		ImGui::SameLine();
		const bool hide = ImGui::Button("Hide all");
		// Attachment timelines keep advancing while a slot is transparent.
		auto& slots = drawable.getSkeleton()->getSlots();
		auto blends = directional && directional->smoothViews ? directional->slotTextureBlends() : std::span<ECS::SpineSlotBlend> {};
		if (!blends.empty()) {
			ImGui::TextUnformatted("Texture blend  /  Visible layer");
		}
		for (size_t i = slots.size(); i > 0; --i) {
			auto& slot = *slots[i - 1];
			auto& alpha = slot.getColor().a;
			bool visible = show || (!hide && alpha > 0.f);
			if (i <= blends.size() && blends[i - 1].mapped) {
				ImGui::PushID(slot.getData().getIndex());
				ImGui::SetNextItemWidth(88.f);
				ImGui::SliderFloat("##Texture blend", &blends[i - 1].amount, 0.f, 1.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
				ImGui::SetItemTooltip("0 = one sharp view, 1 = full crossfade");
				ImGui::PopID();
				ImGui::SameLine();
			}
			ImGui::Checkbox(slot.getData().getName().buffer(), &visible);
			alpha = visible ? 1.f : 0.f;
		}
		if (directional) {
			ImGui::EndChild();
		}
		if (!blends.empty()) {
			if (ImGui::Button("Reset blends")) {
				for (auto& blend : blends) {
					blend.amount = blend.authored;
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("Copy slot blends")) {
				nlohmann::json settings;
				auto& overrides = settings["slotTextureBlends"] = nlohmann::json::object();
				for (size_t i = 0; i < blends.size(); ++i) {
					if (blends[i].mapped) {
						overrides[slots[i]->getData().getName().buffer()] = std::round(blends[i].amount * 100.f) / 100.;
					}
				}
				ImGui::SetClipboardText(settings.dump(2).c_str());
			}
		}
	}
	ImGui::End();
	if (!mClips.empty()) {
		const auto& animation = mClips[mClip].views[mView];
		if (directionalRig) {
			auto& skeleton = *drawable.getSkeleton();
			const std::string skin = mView == 0 ? "default" : animation;
			if (controller->currentSkin != skin && data.findSkin(skin.c_str())) {
				controller->setSkin(skin);
			}
			// Reapply the projected rest pose before the manual offset so it never accumulates.
			if (auto* pose = data.findAnimation(animation.c_str())) {
				pose->apply(skeleton, -1.f, 0.f, false, nullptr, 1.f, spine::MixBlend_Setup, spine::MixDirection_In);
				if (skeleton.getBones().size() > 1) {
					auto* bone = skeleton.getBones()[mBone];
					bone->setRotation(bone->getRotation() + mRotation);
				}
				skeleton.updateWorldTransform(spine::Physics_Update);
			}
			return;
		}
		if (controller->currentAnimation != animation) {
			auto* state = drawable.getState();
			auto* previous = state->getCurrent(0);
			const float duration = previous ? previous->getAnimation()->getDuration() : 0.f;
			const float phase = duration > 0.f ? previous->getAnimationTime() / duration : 0.f;
			if (controller->setAnimation(animation, true)) {
				auto* current = state->getCurrent(0);
				current->setTrackTime(phase * current->getAnimation()->getDuration());
			}
		}
		controller->update(mPaused ? 0.f : ImGui::GetIO().DeltaTime);
	}
}

void DrawDirectionalSprite(SCENE_SYSTEM::Scene& scene) {
	const auto actor = scene.findObjectByName("Actor");
	const auto lamp = scene.findObjectByName("Key light");
	if (!actor || !lamp) {
		return;
	}
	auto sprite = actor->getComponent<ECS::DirectionalSpriteComponent>();
	auto light = lamp->getComponent<ECS::PointLight>();
	if (!sprite || !light) {
		return;
	}
	if (beginDemoPanel("Directional Sprite")) {
		bool blendViews = sprite->blendViews();
		if (ImGui::Checkbox("Blend views", &blendViews)) {
			sprite->setBlendViews(blendViews);
		}
		int mode = static_cast<int>(sprite->shading);
		const char* views = sprite->hasOrm() ? "PBR\0Albedo\0Normal\0Diffuse\0Ambient occlusion\0Roughness\0Metallic\0" : "Diffuse\0Albedo\0Normal\0";
		if (ImGui::Combo("View", &mode, views)) {
			sprite->shading = static_cast<ECS::SpriteShading>(mode);
		}
		if (sprite->hasOrm()) {
			const auto overrideChannel = [](const char* label, std::optional<float>& value, float initial) {
				ImGui::PushID(label);
				bool enabled = value.has_value();
				if (ImGui::Checkbox("##override", &enabled)) {
					value = enabled ? std::optional<float>(initial) : std::nullopt;
				}
				ImGui::SameLine();
				float amount = value.value_or(initial);
				ImGui::BeginDisabled(!enabled);
				if (ImGui::SliderFloat(label, &amount, 0.f, 1.f, "%.2f")) {
					value = amount;
				}
				ImGui::EndDisabled();
				ImGui::PopID();
			};
			ImGui::TextUnformatted("Check to override the baked map");
			overrideChannel("Roughness", sprite->roughnessOverride, .4f);
			overrideChannel("Metallic", sprite->metallicOverride, .8f);
			ImGui::Separator();
		}
		float intensity = light->getIntensity();
		if (ImGui::SliderFloat("Intensity", &intensity, 0.f, 10.f)) {
			light->setIntensity(intensity);
		}
		auto position = lamp->getTransform()->getLocalPosition();
		float xyz[] = { position.x, position.y, position.z };
		if (ImGui::DragFloat3("Light", xyz, .02f)) {
			lamp->getTransform()->setLocalPosition({ xyz[0], xyz[1], xyz[2] });
		}
		if (ImGui::Button("Reset light")) {
			lamp->getTransform()->setLocalPosition({ -2.f, 3.5f, 3.f });
			light->setIntensity(3.f);
		}
		ImGui::TextUnformatted("Hold LMB to walk. Scroll to orbit.\nDrag RMB to move the light.");
	}
	ImGui::End();
}

void DrawParticleEvents(SCENE_SYSTEM::Scene& scene) {
	const auto firework = scene.findObjectByName("Firework events");
	if (!firework) {
		return;
	}
	const auto effect = firework->getComponent<ECS::ParticleSystem2DComponent>();
	if (!effect || !effect->runtime()) {
		return;
	}
	if (beginDemoPanel("Particle Events")) {
		bool enabled = effect->runtime()->eventSpawnsEnabled();
		const bool changed = ImGui::Checkbox("Secondary particles", &enabled);
		if (ImGui::Button("Replay effects") || changed) {
			replayParticles<2>(scene, "Firework events", enabled);
			replayParticles<3>(scene, "Mesh death sparks", enabled);
		}
		ImGui::TextUnformatted("Launch and fragment particles trigger bursts on death.");
	}
	ImGui::End();
}
}
#endif
