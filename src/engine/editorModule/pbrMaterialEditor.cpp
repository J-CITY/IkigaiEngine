#include "pbrMaterialEditor.h"
#ifdef USE_EDITOR
#include "coreModule/ecs/components/materialRenderer.h"
#include "coreModule/ecs/object.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/backends/interface/materialInterface.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/jsonLoader.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/scene.h"
#include <algorithm>
#include <array>
#include <future>

namespace IKIGAI::EDITOR {
namespace {
	using MaterialDescriptor = RENDER::MaterialResource;
	using Json = nlohmann::json;

	MaterialDescriptor readMaterial(const std::string& path) {
		auto loaded = UTILS::FromJson<MaterialDescriptor>(path);
		if (loaded.isErr()) {
			throw std::runtime_error(path + " " + loaded.unwrapErr().text);
		}
		auto result = loaded.unwrap();
		result.path = path;
		return result;
	}

	void drawOverrides(MaterialDescriptor& draft, const MaterialDescriptor& parent) {
		ImGui::TextWrapped("Parent %s", draft.parentPath.c_str());
		if (ImGui::Button("Reset all to parent")) {
			const auto source = draft.path;
			draft = parent;
			draft.parentPath = parent.path;
			draft.path = source;
		}
		if (!ImGui::CollapsingHeader("Parameter overrides")) {
			return;
		}
		const auto resetOperations = RESOURCES::MaterialLoader::ResetOperations(draft, parent);
		if (resetOperations.empty()) {
			ImGui::TextDisabled("All parameters inherited");
		}
		for (const auto& operation : resetOperations) {
			const auto path = operation.at("path").get<std::string>();
			ImGui::PushID(path.c_str());
			const bool reset = ImGui::SmallButton("Reset");
			ImGui::PopID();
			ImGui::SameLine();
			ImGui::TextUnformatted(path.c_str());
			if (reset) {
				const auto source = draft.path;
				auto updated = serde::serialize<Json>(draft).patch(Json::array({ operation }));
				draft = serde::deserialize<MaterialDescriptor>(updated);
				draft.path = source;
				break;
			}
		}
	}

	bool textureInput(const char* label, std::string& path) {
		bool changed = ImGui::InputText(label, &path);
		if (ImGui::BeginDragDropTarget()) {
			const auto* payload = ImGui::AcceptDragDropPayload("DND_TEXTURE_PATH");
			ImGui::EndDragDropTarget();
			if (payload && payload->DataSize > 1) {
				const std::string candidate(static_cast<const char*>(payload->Data), payload->DataSize - 1);
				if (RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().isFileExist(candidate)) {
					path = candidate;
					changed = true;
				}
			}
		}
		return changed;
	}

	void drawUniforms(MaterialDescriptor& draft) {
		for (auto& [key, value] : draft.Uniforms) {
			std::visit(
				[&](auto& entry) {
					using Value = std::decay_t<decltype(entry)>;
					const auto* label = key.c_str();
					if constexpr (std::is_same_v<Value, bool>) {
						ImGui::Checkbox(label, &entry);
					}
					else if constexpr (std::is_same_v<Value, float>) {
						ImGui::DragFloat(label, &entry, .01f);
					}
					else if constexpr (std::is_same_v<Value, int>) {
						ImGui::InputInt(label, &entry);
					}
					else if constexpr (std::is_same_v<Value, MATH::Vector2f>) {
						ImGui::DragFloat2(label, &entry.x, .01f);
					}
					else if constexpr (std::is_same_v<Value, MATH::Vector3f>) {
						ImGui::DragFloat3(label, &entry.x, .01f);
					}
					else if constexpr (std::is_same_v<Value, MATH::Vector4f>) {
						ImGui::DragFloat4(label, &entry.x, .01f);
					}
					else if constexpr (std::is_same_v<Value, std::string>) {
						textureInput(label, entry);
					}
				},
				value);
		}
	}

	void drawMapping(RENDER::PbrMappingDescriptor& mapping) {
		int projection = static_cast<int>(mapping.Projection);
		if (ImGui::Combo("Projection", &projection, "UV\0World triplanar\0Object triplanar\0")) {
			mapping.Projection = static_cast<RENDER::PbrProjection>(projection);
			if (mapping.Projection != RENDER::PbrProjection::UV) {
				mapping.Parallax = RENDER::PbrParallaxMode::None;
			}
		}
		if (mapping.Projection != RENDER::PbrProjection::UV) {
			ImGui::SliderFloat("Projection sharpness", &mapping.Sharpness, 1.0f, 32.0f);
			return;
		}
		int mode = static_cast<int>(mapping.Parallax);
		if (ImGui::Combo("Parallax", &mode, "None\0Simple\0Occlusion\0")) {
			mapping.Parallax = static_cast<RENDER::PbrParallaxMode>(mode);
		}
		if (mapping.Parallax != RENDER::PbrParallaxMode::None) {
			ImGui::SliderFloat("Parallax depth", &mapping.Depth, 0.0f, .25f);
			ImGui::DragFloat("Fade distance", &mapping.FadeDistance, .1f, .01f, 1e6f);
			if (mapping.Parallax == RENDER::PbrParallaxMode::Occlusion) {
				ImGui::SliderInt("Min steps", &mapping.MinSteps, 1, mapping.MaxSteps);
				ImGui::SliderInt("Max steps", &mapping.MaxSteps, mapping.MinSteps, 64);
			}
		}
	}

	void drawLayer(RENDER::PbrLayerDescriptor& layer) {
		ImGui::Checkbox("Enabled", &layer.Enabled);
		ImGui::ColorEdit4("Color", &layer.Color.x);
		ImGui::SliderFloat("Weight", &layer.Weight, 0.0f, 1.0f);
		ImGui::SliderFloat("Metallic", &layer.Metallic, 0.0f, 1.0f);
		ImGui::SliderFloat("Roughness", &layer.Roughness, 0.0f, 1.0f);
		ImGui::SliderFloat("Material AO", &layer.AmbientOcclusion, 0.0f, 1.0f);
		ImGui::SliderFloat("Normal strength", &layer.NormalStrength, 0.0f, 4.0f);
		textureInput("Albedo map", layer.AlbedoMap);
		textureInput("Normal map", layer.NormalMap);
		textureInput("ORM map (R=AO, G=roughness, B=metallic)", layer.OrmMap);
		textureInput("Height map", layer.HeightMap);
		drawMapping(layer.Mapping);
		textureInput("Mask map", layer.MaskMap);
		ImGui::DragFloat2("Tiling", &layer.Tiling.x, 0.05f, 0.001f, 1000.0f);
		ImGui::DragFloat2("Offset", &layer.Offset.x, 0.01f);
		ImGui::DragFloat2("Mask tiling", &layer.MaskTiling.x, 0.05f, 0.001f, 1000.0f);
		ImGui::DragFloat2("Mask offset", &layer.MaskOffset.x, 0.01f);
		int channel = static_cast<int>(layer.MaskChannel);
		if (ImGui::Combo("Mask channel", &channel, "R\0G\0B\0A\0")) {
			layer.MaskChannel = static_cast<RENDER::PbrMaskChannel>(channel);
		}
		ImGui::Checkbox("Invert mask", &layer.InvertMask);
		int mode = static_cast<int>(layer.BlendMode);
		if (ImGui::Combo("Blend mode", &mode, "Linear\0Height\0Coat\0Detail\0")) {
			layer.BlendMode = static_cast<RENDER::PbrBlendMode>(mode);
		}
		if (layer.BlendMode == RENDER::PbrBlendMode::Detail) {
			ImGui::TextWrapped("Detail adds RNM normals and fine roughness from ORM green. Roughness controls the contrast.");
		}
		else {
			int normals = static_cast<int>(layer.NormalMode);
			if (ImGui::Combo("Normal mode", &normals, "Replace\0Detail (RNM)\0")) {
				layer.NormalMode = static_cast<RENDER::PbrNormalMode>(normals);
			}
		}
		ImGui::DragFloat("Height scale", &layer.HeightScale, .01f, 0.0f, 65536.0f);
		ImGui::DragFloat("Height bias", &layer.HeightBias, .01f);
		ImGui::SliderFloat("Height influence", &layer.HeightInfluence, 0.0f, 16.0f);
		ImGui::SliderFloat("Transition width", &layer.TransitionWidth, .0001f, 1.0f);
	}
}

void DrawLayeredMaterialPlayground(SCENE_SYSTEM::Scene& scene) {
	const auto object = scene.findObjectByName("Painted steel");
	const auto renderer = object ? object->getComponent<ECS::MaterialRenderer>() : UTILS::WeakPtr<ECS::MaterialRenderer> {};
	if (!renderer || !renderer->GetMaterialAtIndex(0)) {
		return;
	}
	enum class Preview { Composite, Steel, Mask };
	struct PlaygroundState {
		std::weak_ptr<void> scene {};
		RENDER::MaterialResource original {};
		Preview preview = Preview::Composite;
		float wear = 0;
		float lightAngle = -33.f;
		std::string error {};
	};
	static PlaygroundState state;
	if (state.scene.lock() != scene.lifetime) {
		state = {};
		state.scene = scene.lifetime;
		state.original = renderer->GetMaterialAtIndex(0)->getDescriptor();
	}
	if (state.original.PbrLayers.Layers.empty()) {
		return;
	}
	const auto* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos({ viewport->Pos.x + 12, viewport->Pos.y + ImGui::GetFrameHeight() + 8 }, ImGuiCond_FirstUseEver);
	if (!ImGui::Begin("Layered Materials", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
		ImGui::End();
		return;
	}

	bool changed = false;
	if (ImGui::RadioButton("Coated", state.preview == Preview::Composite)) {
		state.preview = Preview::Composite;
		changed = true;
	}
	ImGui::SameLine();
	if (ImGui::RadioButton("Bare steel", state.preview == Preview::Steel)) {
		state.preview = Preview::Steel;
		changed = true;
	}
	ImGui::SameLine();
	if (ImGui::RadioButton("Mask", state.preview == Preview::Mask)) {
		state.preview = Preview::Mask;
		changed = true;
	}
	ImGui::BeginDisabled(state.preview != Preview::Composite);
	ImGui::SliderFloat("Wear", &state.wear, 0.f, 1.f, "%.2f");
	changed |= ImGui::IsItemDeactivatedAfterEdit();
	ImGui::EndDisabled();
	if (ImGui::SliderFloat("Light azimuth", &state.lightAngle, -85.f, 0.f, "%.0f deg")) {
		if (const auto sun = scene.findObjectByName("Sun")) {
			auto rotation = sun->getTransform()->getLocalRotationDeg();
			rotation.y = state.lightAngle;
			sun->getTransform()->setLocalRotationDeg(rotation);
		}
	}
	if (changed) {
		try {
			auto draft = state.original;
			switch (state.preview) {
			case Preview::Composite:
				draft.PbrLayers.Layers.front().Weight = 1.f - state.wear;
				break;
			case Preview::Steel:
				draft.PbrLayers.Layers.clear();
				break;
			case Preview::Mask:
				draft.Uniforms["u_AlbedoMap"] = draft.PbrLayers.Layers.front().MaskMap;
				draft.Uniforms["data_UBOu_Albedo"] = MATH::Vector4f { 1, 1, 1, 1 };
				draft.Uniforms["data_UBOu_Metallic"] = 0.f;
				draft.Uniforms["data_UBOu_Roughness"] = 1.f;
				draft.PbrLayers.Layers.clear();
				break;
			}
			renderer->setMaterial(0, RENDER::DriverInterface::Get()->createMaterial(draft));
			state.error.clear();
		} catch (const std::exception& error) {
			state.error = error.what();
		}
	}
	if (!state.error.empty()) {
		ImGui::TextWrapped("%s", state.error.c_str());
	}
	ImGui::End();
}

void DrawCarLayerCheats(SCENE_SYSTEM::Scene& scene) {
	const auto car = scene.findObjectByName("Strada");
	const auto renderer = car ? car->getComponent<ECS::MaterialRenderer>() : UTILS::WeakPtr<ECS::MaterialRenderer> {};
	auto paint = renderer ? renderer->GetMaterialAtIndex(0) : nullptr;
	constexpr std::array labels { "Rust", "Dust", "Wetness" };
	if (!paint || paint->pbrLayers().Layers.size() != labels.size()) {
		ImGui::TextDisabled("Car paint unavailable");
		return;
	}
	static std::weak_ptr<RENDER::MaterialInterface> preview;
	for (size_t index = 0; index < labels.size(); ++index) {
		const auto& layer = paint->pbrLayers().Layers[index];
		bool enabled = layer.Enabled;
		float strength = layer.Weight;
		ImGui::PushID(labels[index]);
		bool changed = ImGui::Checkbox(labels[index], &enabled);
		ImGui::BeginDisabled(!enabled);
		ImGui::SetNextItemWidth(180.f);
		changed |= ImGui::SliderFloat("Strength", &strength, 0.f, 1.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::EndDisabled();
		ImGui::PopID();
		if (changed) {
			// MaterialLoader shares assets. Give this car its own instance on first edit.
			if (paint != preview.lock()) {
				paint = RESOURCES::MaterialLoader::CreateInstance(*paint);
				renderer->setMaterial(0, paint);
				preview = paint;
			}
			paint->setPbrLayerStrength(index, enabled, strength);
		}
	}
}

void DrawPbrMaterialEditor(RENDER::MaterialInterface& material) {
	static const RENDER::MaterialInterface* selected = nullptr;
	static RENDER::MaterialResource draft;
	static RENDER::MaterialResource parent;
	static std::string instancePath;
	static std::string error;
	static std::shared_future<void> save;
	if (save.valid() && save.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
		try {
			save.get();
		} catch (const std::exception& exception) {
			error = exception.what();
		}
		save = {};
	}
	ImGui::TextUnformatted(material.getPath().c_str());
	ImGui::TextWrapped("Apply updates every object sharing this material. Save also writes the .mat file.");
	const bool apply = ImGui::Button("Apply");
	ImGui::SameLine();
	ImGui::BeginDisabled(save.valid() || material.getPath().empty());
	const bool write = ImGui::Button("Save");
	ImGui::SameLine();
	const bool reload = ImGui::Button("Reload");
	ImGui::EndDisabled();
	try {
		auto& files = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
		const bool fileBacked = !material.getPath().empty() && files.isFileExist(material.getPath());
		if (reload || selected != &material || draft.path != material.getPath()) {
			// Reading the source avoids turning shader-generated GPU defaults into overrides.
			auto updated = fileBacked ? readMaterial(material.getPath()) : material.getDescriptor();
			if (!updated.parentPath.empty()) {
				parent = readMaterial(updated.parentPath);
			}
			draft = std::move(updated);
			selected = &material;
			instancePath.clear();
			error.clear();
		}
		bool create = false;
		if (fileBacked && ImGui::CollapsingHeader("New material instance")) {
			ImGui::InputText("New .mat path", &instancePath);
			ImGui::BeginDisabled(save.valid() || instancePath.empty());
			create = ImGui::Button("Save draft as child");
			ImGui::EndDisabled();
		}
		if (apply || write || reload || create) {
			if (!draft.parentPath.empty() && serde::serialize<Json>(parent) != serde::serialize<Json>(readMaterial(draft.parentPath))) {
				throw std::runtime_error("Parent changed. Reload before editing this instance.");
			}
			auto candidate = draft;
			if (create) {
				candidate.path = RESOURCES::FileSystem::normalizePath(instancePath);
				candidate.parentPath = material.getPath();
				if (!candidate.path.ends_with(".mat") || files.isFileExist(candidate.path)) {
					throw std::runtime_error("Choose a new .mat path.");
				}
			}
			const auto serialized = write || create ? RESOURCES::MaterialLoader::Serialize(candidate).dump(2) : std::string();
			auto replacement = RENDER::DriverInterface::Get()->createMaterial(candidate);
			if (!replacement || (!create && !material.adoptReloadedMaterial(*replacement))) {
				throw std::runtime_error("Could not apply material.");
			}
			if (!serialized.empty()) {
				save = files.writeTextAtomic(candidate.path, serialized);
			}
			error.clear();
		}
	} catch (const std::exception& exception) {
		error = exception.what();
	}
	if (!error.empty()) {
		ImGui::TextWrapped("%s", error.c_str());
	}
	if (selected != &material || draft.path != material.getPath()) {
		return;
	}
	DrawMaterialFields(draft, parent, material.getShader()->supportsPbrLayers());
}

void DrawMaterialFields(MaterialDescriptor& draft, const MaterialDescriptor& parent, bool layers) {
	if (!draft.parentPath.empty()) {
		drawOverrides(draft, parent);
	}
	if (ImGui::CollapsingHeader("Render state")) {
		ImGui::Checkbox("Deferred", &draft.IsDeferred);
		ImGui::Checkbox("Blend", &draft.Blendable);
		ImGui::Checkbox("Depth test", &draft.DepthTest);
		int depth = static_cast<int>(draft.DepthFunc);
		if (ImGui::Combo("Depth function", &depth, "Equal\0Not equal\0Less\0Greater\0Less or equal\0Greater or equal\0Always\0Never\0")) {
			draft.DepthFunc = static_cast<RENDER::DepthFunction>(depth);
		}
		ImGui::Checkbox("Depth writing", &draft.DepthWriting);
		ImGui::Checkbox("Color writing", &draft.ColorWriting);
		ImGui::Checkbox("Back-face culling", &draft.BackfaceCulling);
		ImGui::Checkbox("Front-face culling", &draft.FrontfaceCulling);
	}
	if (ImGui::CollapsingHeader("Uniforms")) {
		ImGui::PushID("uniforms");
		drawUniforms(draft);
		ImGui::PopID();
	}
	if ((layers || draft.Uniforms.contains("data_UBOu_Albedo")) && ImGui::CollapsingHeader("Base PBR", ImGuiTreeNodeFlags_DefaultOpen)) {
		MATH::Vector4f color { 1, 1, 1, 1 };
		if (const auto found = draft.Uniforms.find("data_UBOu_Albedo"); found != draft.Uniforms.end()) {
			if (const auto* value = std::get_if<MATH::Vector4f>(&found->second)) {
				color = *value;
			}
		}
		if (ImGui::ColorEdit4("Base color", &color.x)) {
			draft.Uniforms["data_UBOu_Albedo"] = color;
		}
		for (const auto* property : { "Metallic", "Roughness" }) {
			const auto key = std::string("data_UBOu_") + property;
			float factor = 1.f;
			if (const auto found = draft.Uniforms.find(key); found != draft.Uniforms.end()) {
				if (const auto* value = std::get_if<float>(&found->second)) {
					factor = *value;
				}
				else if (const auto* integer = std::get_if<int>(&found->second)) {
					factor = static_cast<float>(*integer);
				}
			}
			if (ImGui::SliderFloat(property, &factor, 0.0f, 1.0f)) {
				draft.Uniforms[key] = factor;
			}
		}
		for (const auto* name : { "u_AlbedoMap", "u_NormalMap", "u_MetallicMap", "u_RoughnessMap", "u_AmbientOcclusionMap", "u_HeightMap" }) {
			std::string path;
			if (const auto found = draft.Uniforms.find(name); found != draft.Uniforms.end()) {
				if (const auto* value = std::get_if<std::string>(&found->second)) {
					path = *value;
				}
			}
			if (textureInput(name, path)) {
				if (path.empty()) {
					draft.Uniforms.erase(name);
				}
				else {
					draft.Uniforms[name] = path;
				}
			}
		}
		bool normalMapping = false;
		if (const auto found = draft.Uniforms.find("data_UBOu_EnableNormalMapping"); found != draft.Uniforms.end()) {
			if (const auto* value = std::get_if<bool>(&found->second)) {
				normalMapping = *value;
			}
		}
		if (ImGui::Checkbox("Base normal mapping", &normalMapping)) {
			draft.Uniforms["data_UBOu_EnableNormalMapping"] = normalMapping;
		}
	}
	if (ImGui::CollapsingHeader("Emission")) {
		ImGui::ColorEdit3("Emission color", &draft.Emissive.Color.x);
		ImGui::DragFloat("Intensity", &draft.Emissive.Intensity, .05f, 0.f, 10000.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
	}
	if (!layers) {
		return;
	}
	if (ImGui::TreeNode("Wind, interaction and fur")) {
		int deformation = int(draft.Deformation.Mode);
		if (ImGui::Combo("Deformation", &deformation, "None\0Grass\0Foliage\0Fur\0")) {
			draft.Deformation.Mode = RENDER::DeformationMode(deformation);
		}
		ImGui::SliderFloat("Plant height", &draft.Deformation.Height, .01f, 10);
		ImGui::DragFloat("Root height", &draft.Deformation.RootHeight, .01f);
		ImGui::SliderFloat("Stiffness", &draft.Deformation.Stiffness, 0, 1);
		ImGui::SliderFloat("Maximum bend", &draft.Deformation.MaxBend, 0, 3);
		ImGui::SliderFloat("Wind strength", &draft.Deformation.WindStrength, 0, 2);
		ImGui::SliderFloat("Leaf flutter", &draft.Deformation.Flutter, 0, 1);
		ImGui::DragFloat3("Branch pivot", &draft.Deformation.Pivot.x, .01f);
		ImGui::SliderFloat("Fur length", &draft.Deformation.FurLength, 0, 1);
		int shells = int(draft.Deformation.FurShells);
		if (ImGui::SliderInt("Fur shell budget", &shells, 2, 32)) {
			draft.Deformation.FurShells = unsigned(shells);
		}
		ImGui::SliderFloat("Fur density", &draft.Deformation.FurDensity, 0, 1);
		ImGui::SliderFloat("Weather response", &draft.Deformation.WeatherResponse, 0, 1);
		ImGui::TreePop();
	}
	int alpha = static_cast<int>(draft.PbrLayers.AlphaMode);
	if (ImGui::Combo("Alpha mode", &alpha, "Opaque\0Masked\0Blend\0")) {
		draft.PbrLayers.AlphaMode = static_cast<RENDER::PbrAlphaMode>(alpha);
	}
	ImGui::SliderFloat("Alpha cutoff", &draft.PbrLayers.AlphaCutoff, 0.0f, 1.0f);
	ImGui::DragFloat("Base height scale", &draft.PbrLayers.BaseHeightScale, .01f, 0.0f, 65536.0f);
	drawMapping(draft.PbrLayers.Mapping);
	ImGui::DragFloat("Base height bias", &draft.PbrLayers.BaseHeightBias, .01f);
	if (draft.parentPath.empty() && draft.PbrLayers.Layers.size() < 3 && ImGui::Button("Add layer")) {
		draft.PbrLayers.Layers.emplace_back();
	}
	for (size_t index = 0; index < draft.PbrLayers.Layers.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		const auto title = "Layer " + std::to_string(index + 1);
		if (ImGui::TreeNode(title.c_str())) {
			auto& layers = draft.PbrLayers.Layers;
			if (draft.parentPath.empty() && index > 0 && ImGui::Button("Move up")) {
				std::swap(layers[index], layers[index - 1]);
			}
			if (draft.parentPath.empty() && index + 1 < layers.size() && ImGui::Button("Move down")) {
				std::swap(layers[index], layers[index + 1]);
			}
			const bool remove = draft.parentPath.empty() && ImGui::Button("Remove");
			if (!remove) {
				drawLayer(layers[index]);
			}
			ImGui::TreePop();
			if (remove) {
				layers.erase(layers.begin() + index);
				ImGui::PopID();
				break;
			}
		}
		ImGui::PopID();
	}
}
} // namespace IKIGAI::EDITOR
#endif
