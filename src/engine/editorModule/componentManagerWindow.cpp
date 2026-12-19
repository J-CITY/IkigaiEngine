#ifdef USE_EDITOR
#define IMGUI_DEFINE_MATH_OPERATORS
#endif
#include "componentManagerWindow.h"
#include "coreModule/ecs/components/decalComponent.h"
#include "coreModule/ecs/components/environmentComponent.h"
#include "coreModule/ecs/components/facialAnimationComponent.h"
#include "coreModule/ecs/components/foliageComponent.h"
#include "coreModule/ecs/components/postProcessVolumeComponent.h"
#include "coreModule/ecs/components/surfaceComponent.h"
#include "coreModule/ecs/components/vegetationInteractorComponent.h"
#include "decalEditor.h"
#include "destructionEditor.h"
#include "environmentEditor.h"
#include "surfaceEditor.h"
#include "utilsModule/log/loggerDefine.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/destructibleMeshComponent.h"
#include "coreModule/ecs/components/ragdollComponent.h"
#endif
#include "prefabEditor.h"
#include "prefabOverrides.h"

#ifdef USE_EDITOR
#include <functional>
#include <map>
#include <string>
#include <type_traits>
#include <variant>

#include "IconsFontAwesome5.h"
#include "commandHistory.h"
#include "componentEditorCatalog.h"
#include "coreModule/ecs/componentCatalog.h"
#include "coreModule/ecs/object.h"
#include "coreModule/gui/components/guiAnimationComponent.h"
#include "ecsModule/weakPtr.h"
#include "editorModule/imguiHelper/imguiWidgets.h"
#include "editorRender.h"
#include "guiAnimationInspector.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"
#include "reflectionModule/reflection.h"

using namespace IKIGAI::EDITOR;

std::vector<std::string> genComponentsStringArray2() {
	std::vector<std::string> res;
	auto& manager = IKIGAI::UTILS::ReflectionManager::Instance();
	for (auto* typeInfo : manager.getTypesInGroup("Component")) {
		if (typeInfo->mFields.contains("ClassName")) {
			auto shortName = typeInfo->mFields.at("ClassName").get<std::string>(nullptr);
			if (shortName != "ComponentBase" && shortName != "TransformComponent") {
				res.push_back(shortName);
			}
		}
	}
	return res;
}

//----------------------------------

std::vector<std::string> genComponentsStringArray() {
	return IKIGAI::ECS::ComponentCatalog::instance().typeNames();
}

void addComponentForObject(std::shared_ptr<IKIGAI::ECS::Object> obj, std::string_view compName) {
	IKIGAI::ECS::ComponentCatalog::instance().createOnObject(*obj, compName);
}

void getProps(IKIGAI::UTILS::WeakPtr<IKIGAI::ECS::ComponentBase> comp) {
	IKIGAI::EDITOR::inspectComponent(comp);
}

const std::string& drawSearchBox(const char* lable, const std::vector<std::string>& autocomplete) {
	static std::map<std::string, std::string> inputs;
	static std::map<std::string, bool> isOpens;

	std::string& input = inputs[lable];
	bool& isOpen = isOpens[lable];

	ImGui::InputText(lable, &input);
	ImGui::SameLine();

	bool isFocused = ImGui::IsItemFocused();
	isOpen |= ImGui::IsItemActive();
	if (isOpen) {
		ImGui::SetNextWindowPos({ ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y });
		ImGui::SetNextWindowSize({ ImGui::GetItemRectSize().x, 0 });
		const std::string popUpId = std::string("##popup") + lable;
		if (ImGui::Begin(popUpId.c_str(), &isOpen,
				ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_Tooltip)) {
			ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
			isFocused |= ImGui::IsWindowFocused();
			for (int i = 0; i < autocomplete.size(); i++) {
				if (strstr(autocomplete[i].c_str(), input.c_str()) == NULL) {
					continue;
				}
				if (ImGui::Selectable(autocomplete[i].c_str()) || (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter))) {
					input = autocomplete[i];
					isOpen = false;
				}
			}
		}
		ImGui::End();
		isOpen &= isFocused;
	}
	return input;
}

//----------------------------------

void addComponentForObject2(std::shared_ptr<IKIGAI::ECS::Object> obj, std::string_view compName) {
	auto& manager = IKIGAI::UTILS::ReflectionManager::Instance();
	if (auto* typeInfo = manager.getType(compName)) {
		if (typeInfo->mMethods.contains("AddComponent")) {
			typeInfo->mMethods.at("AddComponent").invoke(nullptr, { obj });
		}
	}
}

//----------------------------------

void removeComponentFromObject2(std::shared_ptr<IKIGAI::ECS::Object> obj, std::string_view compName) {
	auto& manager = IKIGAI::UTILS::ReflectionManager::Instance();
	if (auto* typeInfo = manager.getType(compName)) {
		if (typeInfo->mMethods.contains("RemoveComponent")) {
			typeInfo->mMethods.at("RemoveComponent").invoke(nullptr, { obj });
		}
	}
}

//----------------------------------

void ComponentManagerWindow::draw() {
	const auto selectObject = EditorRender::GlobalState.mSelectObject;

	ImGui::Begin((ICON_FA_DATABASE + std::string(" Component Inspector")).c_str());
	if (!selectObject) {
		ImGui::Text("Object not selected");
		ImGui::End();
		return;
	}

	if (PREFABS::Member(*selectObject)) {
		ImGui::TextWrapped("Prefab instance: use Component Inspector V2. Unpack to edit its contents.");
		ImGui::End();
		return;
	}
	static std::map<std::string, std::string> iconComp = {
		{ "TransformComponent", ICON_FA_GLOBE },
		{ "SpotLight", ICON_FA_LIGHTBULB },
		{ "DirectionalLight", ICON_FA_SUN },
		{ "PointLight", ICON_FA_LIGHTBULB },
		{ "AmbientSphereLight", ICON_FA_CIRCLE },
		{ "AmbientLight", ICON_FA_SQUARE },
		{ "CameraComponent", ICON_FA_CAMERA },
		{ "AudioListenerComponent", ICON_FA_MUSIC },
		{ "AudioComponent", ICON_FA_MUSIC },
		{ "InputComponent", ICON_FA_HAND_POINT_UP },
		{ "LogicComponent", ICON_FA_CODE },
		{ "MaterialRenderer", ICON_FA_IMAGE },
		{ "ModelRenderer", ICON_FA_CUBE },
		{ "PhysicsComponent", ICON_FA_WEIGHT },
		{ "ScriptComponent", ICON_FA_CODE },
		{ "IkigaiScriptComponent", ICON_FA_CODE },
	};

	ImGui::Text(("Id: " + std::to_string(static_cast<int>(selectObject->getID().getUniqueId()))).c_str());

	auto name = selectObject->getName();
	if (IMGUI::InputText("Name:", "##object_name", name)) {
		selectObject->setName(name);
	}

	auto tag = selectObject->getTag();
	if (IMGUI::InputText("Tag:", "##object_tag", tag)) {
		selectObject->setTag(tag);
	}

	// Add new component to object
	static auto componentNames = genComponentsStringArray();
	const auto& componentToAdd = drawSearchBox("##input_search_component_manager_win", componentNames);
	if (ImGui::Button("Add")) {
		if (!componentToAdd.empty()) {
			addComponentForObject(selectObject, componentToAdd);
		}
	}

	auto components = selectObject->getComponents();
	for (auto& [type, component] : components) {
		auto title = iconComp[component->getName()] + std::string(" ") + component->getName();
		bool needDelComponent = true;
		if (ImGui::CollapsingHeader(title.c_str(), PREFABS::Member(*selectObject) ? nullptr : &needDelComponent,
				ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow)) {
			if (!needDelComponent) {
				ECS::ComponentCatalog::instance().removeFromObject(*selectObject, type);
				break;
			}

			if (component->getName() == "MaterialRenderer") {
				ECS::MaterialRenderer::InitReflection();

				auto& manager = UTILS::ReflectionManager::Instance();
				auto* typeInfo = manager.getType<ECS::MaterialRenderer>();
				auto& field = typeInfo->mFields.at("materials");
				auto materials = field.get<ECS::MaterialRenderer::MaterialList>(component.get());

				DrawMaterialWidget(materials);
			}
			else {
				getProps(component);
			}
		}
	}
	ImGui::End();
}

void IKIGAI::EDITOR::DrawMaterialWidget(ECS::MaterialRenderer::MaterialList& materials) {
	for (size_t materialIndex = 0; materialIndex < materials.size(); ++materialIndex) {
		auto& material = materials[materialIndex];
		if (!material || !material->getShader()) {
			continue;
		}
		ImGui::PushID(static_cast<int>(materialIndex));
		const auto drawUniform = [&](const std::string& name) {
			const auto* stored = material->findUniform(name);
			// Bindless and engine-owned parameters need not have a material slot.
			if (!stored) {
				return;
			}
			auto edited = *stored;
			ImGui::PushID(name.c_str());
			// Shader reflection can lower a GLSL bool to an integer. Edit the
			// material's actual typed value instead of std::get on that guess.
			const bool changed = std::visit(
				[&](auto& value) -> bool {
					using Value = std::decay_t<decltype(value)>;
					if constexpr (std::is_same_v<Value, float>) {
						return ImGui::DragFloat(name.c_str(), &value, 0.01f);
					}
					else if constexpr (std::is_same_v<Value, int>) {
						return ImGui::DragInt(name.c_str(), &value);
					}
					else if constexpr (std::is_same_v<Value, bool>) {
						return ImGui::Checkbox(name.c_str(), &value);
					}
					else if constexpr (std::is_same_v<Value, MATH::Vector2f>) {
						return ImGui::DragFloat2(name.c_str(), &value.x, 0.01f);
					}
					else if constexpr (std::is_same_v<Value, MATH::Vector3f>) {
						return ImGui::DragFloat3(name.c_str(), &value.x, 0.01f);
					}
					else if constexpr (std::is_same_v<Value, MATH::Vector4f>) {
						return ImGui::DragFloat4(name.c_str(), &value.x, 0.01f);
					}
					else if constexpr (std::is_same_v<Value, std::shared_ptr<RENDER::TextureInterface>>) {
						ImGui::TextUnformatted(name.c_str());
						if (value) {
							ImGui::Image(reinterpret_cast<ImTextureID>(value->getImguiId()), ImVec2(100, 100), ImVec2(0, 1), ImVec2(1, 0));
						}
						else {
							ImGui::TextDisabled("No texture assigned");
						}
					}
					else {
						ImGui::TextDisabled("%s (matrix)", name.c_str());
					}
					return false;
				},
				edited);
			if (changed) {
				material->set(name, edited);
			}
			ImGui::PopID();
		};
		for (const auto& uniform : material->getShader()->getReflection().mUniforms) {
			if (material->isEngineUniform(uniform.mName)) {
				continue;
			}
			if (uniform.mType == RENDER::ShaderReflection::UniformType::UNIFORM_BUFFER) {
				for (const auto& member : uniform.mMembers) {
					drawUniform(uniform.mName + member.mName);
				}
			}
			else {
				drawUniform(uniform.mName);
			}
		}
		ImGui::PopID();
	}
}

void ComponentInspectorWindow::drawObjectInfo(std::shared_ptr<ECS::Object> selectObject) {
	ImGui::Text(("Id: " + std::to_string(static_cast<int>(selectObject->getID().getUniqueId()))).c_str());

	auto name = selectObject->getName();
	if (IMGUI::InputText("Name:", "##object_name_v2", name)) {
		selectObject->setName(name);
	}

	auto tag = selectObject->getTag();
	if (IMGUI::InputText("Tag:", "##object_tag_v2", tag)) {
		selectObject->setTag(tag);
	}
}

void ComponentInspectorWindow::drawAddComponent(std::shared_ptr<ECS::Object> selectObject) {
	static auto componentNames = genComponentsStringArray2();
	const auto& componentToAdd = drawSearchBox("##input_search_component_manager_win_id", componentNames);
	if (ImGui::Button("Add")) {
		if (!componentToAdd.empty()) {
			addComponentForObject2(selectObject, componentToAdd);
		}
	}
}

void ComponentInspectorWindow::drawComponent(std::shared_ptr<ECS::Object> selectObject, UTILS::WeakPtr<ECS::ComponentBase> component,
	const std::string& compName, const std::string& typeIdName, const std::string& iconStr) {
	auto title = iconStr + std::string(" ") + compName;

	bool needDelComponent = true;
	if (ImGui::CollapsingHeader(title.c_str(), PREFABS::Member(*selectObject) ? nullptr : &needDelComponent,
			ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow)) {
		if (!needDelComponent) {
			removeComponentFromObject2(selectObject, typeIdName);
			return;
		}

		auto* typeInfo = UTILS::ReflectionManager::Instance().getType(typeIdName);
		// Custom editors may change topology or shared assets. A prefab instance
		// only exposes the reflected property editors below.
		const bool prefabMember = PREFABS::Member(*selectObject);
		ImGui::BeginDisabled(prefabMember);
		if (auto surface = dynamic_cast<ECS::SurfaceComponent*>(component.get())) {
			DrawSurfaceEditor(*surface);
		}
		if (auto voxels = dynamic_cast<ECS::ChunkModelRenderer*>(component.get())) {
			DrawSurfaceEditor(*voxels);
		}
		if (auto foliage = dynamic_cast<ECS::FoliageComponent*>(component.get())) {
			DrawSurfaceEditor(*foliage);
		}
		if (auto environment = dynamic_cast<ECS::EnvironmentComponent*>(component.get())) {
			DrawEnvironmentEditor(*environment);
		}
		if (auto decal = dynamic_cast<ECS::DecalComponent*>(component.get())) {
			DrawDecalEditor(*decal);
		}
		if (auto interactor = dynamic_cast<ECS::VegetationInteractorComponent*>(component.get())) {
			DrawVegetationInteractorEditor(*interactor);
		}
		if (auto* volume = dynamic_cast<ECS::PostProcessVolumeComponent*>(component.get())) {
			auto settings = volume->getDescriptor();
			bool changed = ImGui::Checkbox("Enabled", &settings.Enabled);
			int shape = settings.Shape == "Global" ? 0 : settings.Shape == "Box" ? 1 : 2;
			if (ImGui::Combo("Shape", &shape, "Global\0Box\0Sphere\0")) {
				settings.Shape = shape == 0 ? "Global" : shape == 1 ? "Box" : "Sphere";
				changed = true;
			}
			if (shape == 1) {
				changed |= ImGui::DragFloat3("Half extents", &settings.HalfExtents.x, .05f, .001f, 1e6f);
			}
			if (shape == 2) {
				changed |= ImGui::DragFloat("Radius", &settings.Radius, .05f, .001f, 1e6f);
			}
			if (shape) {
				changed |= ImGui::DragFloat("Blend distance", &settings.BlendDistance, .05f, 0.f, 1e6f);
			}
			changed |= ImGui::InputInt("Priority", &settings.Priority);
			changed |= ImGui::SliderFloat("Weight", &settings.Weight, 0.f, 1.f);
			const bool reload
				= ImGui::InputText("Profile", &settings.Profile, ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::Button("Reload profile");
			if (changed || reload) {
				try {
					volume->configure(settings, reload);
				} catch (const std::exception& error) {
					LOG_ERROR << error.what();
				}
			}
		}
		if (auto animation = dynamic_cast<ECS::GuiAnimationComponent*>(component.get())) {
			drawGuiAnimationInspector(*animation);
		}
		if (auto facial = dynamic_cast<ECS::FacialAnimationComponent*>(component.get())) {
			if (auto model = selectObject->getComponent<ECS::ModelRenderer>(); model && model->getModel()) {
				facial->bind(*model->getModel());
			}
			for (const auto& target : facial->availableTargets()) {
				float value = facial->weight(target);
				if (ImGui::SliderFloat(target.c_str(), &value, 0.0f, 1.0f)) {
					facial->setWeight(target, value);
				}
			}
			if (!facial->availableTargets().empty() && ImGui::Button("Reset facial weights")) {
				facial->clearWeights();
			}
			for (const auto& clip : facial->availableClips()) {
				if (ImGui::Button(("Play " + clip).c_str())) {
					facial->play(clip);
				}
			}
		}
		if (typeInfo && typeInfo->mMethods.contains("Configuration")) {
			try {
				auto value = typeInfo->mMethods.at("Configuration").invoke(component.get(), {});
				const auto config = UTILS::any_cast<nlohmann::json>(value);
#if USE_PHYSICS_3D
				if (auto destructible = dynamic_cast<ECS::DestructibleMeshComponent*>(component.get())) {
					DrawDestructionEditor(*destructible);
				}
				if (auto ragdoll = dynamic_cast<ECS::RagdollComponent*>(component.get())) {
					ImGui::Text("State: %s",
						ragdoll->state() == ECS::RagdollState::Simulated	? "Simulated"
							: ragdoll->state() == ECS::RagdollState::Active ? "Active"
																			: "Animated");
					if (!ragdoll->lastError().empty()) {
						ImGui::TextWrapped("%s", ragdoll->lastError().c_str());
					}
					ImGui::InputText("Definition", &ragdoll->settings.Definition);
					if (ImGui::Button("Activate ragdoll")) {
						ragdoll->activate();
					}
					ImGui::SameLine();
					if (ImGui::Button("Reset ragdoll")) {
						ragdoll->reset();
					}
				}
#endif
				for (const auto& [name, field] : config.items()) {
					if (name.ends_with("Type")) {
						continue;
					}
					if (field.is_object() && field.contains("ObjectId") && field.contains("Component")) {
						auto target
							= PREFABS::Manager().getCurrentScene().findObjectByID(ECS::Entity(ECS::Entity::ID(field.at("ObjectId").get<int>())));
						ImGui::Text("%s: %s / %s", name.c_str(), target ? target->getName().c_str() : "Missing object",
							field.at("Component").get<std::string>().c_str());
					}
					else if (ImGui::TreeNode(name.c_str())) {
						ImGui::TextWrapped("%s", field.dump(2).c_str());
						ImGui::TreePop();
					}
				}
				if (auto context = dynamic_cast<ECS::VariableContextComponent*>(component.get()); context && context->tick() > 0) {
					if (ImGui::TreeNode("Context snapshot")) {
						for (const auto& [name, slot] : context->runtime()->schema().names) {
							const auto& current = context->runtime()->readSnapshot(slot);
							if (!current) {
								ImGui::Text("%s = Unset", name.c_str());
								continue;
							}
							std::string text = std::visit(
								[](const auto& v) -> std::string {
									using V = std::decay_t<decltype(v)>;
									if constexpr (std::is_same_v<V, MATH::Vector3f>) {
										return std::to_string(v.x) + ", " + std::to_string(v.y) + ", " + std::to_string(v.z);
									}
									else if constexpr (std::is_same_v<V, bool>) {
										return v ? "true" : "false";
									}
									else if constexpr (std::is_same_v<V, DATA::EntityRef>) {
										return "Entity " + std::to_string(v.id) + (v.alive() ? "" : " (expired)");
									}
									else {
										return std::to_string(v);
									}
								},
								*current);
							ImGui::Text("%s = %s", name.c_str(), text.c_str());
						}
						ImGui::TreePop();
					}
				}
				if (auto graph = dynamic_cast<ECS::SkeletalStateGraphComponent*>(component.get()); graph && graph->instance) {
					auto* state = graph->instance->runtime();
					ImGui::Text("State: %s | time %.3f | blend %.2f", state->state().c_str(), state->stateTime(), state->blendWeight());
					const auto& transition = state->lastTransitionText();
					ImGui::TextWrapped("Last transition: %s", transition.empty() ? "null" : transition.c_str());
				}
			} catch (const std::exception& e) {
				ImGui::TextWrapped("%s", e.what());
			}
		}
		ImGui::EndDisabled();
		if (typeInfo) {
			for (auto& [fieldName, field] : typeInfo->mFields) {
				auto wType = field.metadata.get<UTILS::WidgetType>("EditWidget", UTILS::WidgetType::NONE);
				auto wFlags = field.metadata.get<std::vector<std::string>>("Flags", {});

				if (std::find(wFlags.begin(), wFlags.end(), "USE_IN_EDITOR_COMPONENT_INSPECTOR") == wFlags.end()) {
					continue;
				}

				if (wType == UTILS::WidgetType::NONE) {
					if (field.typeId == UTILS::ReflectionManager::GetTypeId<float>()) {
						wType = UTILS::WidgetType::DRAG_FLOAT;
					}
					else if (field.typeId == UTILS::ReflectionManager::GetTypeId<int>()) {
						wType = UTILS::WidgetType::DRAG_INT;
					}
					else if (field.typeId == UTILS::ReflectionManager::GetTypeId<bool>()) {
						wType = UTILS::WidgetType::BOOL;
					}
					else if (field.typeId == UTILS::ReflectionManager::GetTypeId<std::string>()) {
						wType = UTILS::WidgetType::STRING;
					}
					else if (field.typeId == UTILS::ReflectionManager::GetTypeId<MATH::Vector2f>()) {
						wType = UTILS::WidgetType::DRAG_FLOAT_3;
					}
					else if (field.typeId == UTILS::ReflectionManager::GetTypeId<MATH::Vector3f>()) {
						wType = UTILS::WidgetType::DRAG_FLOAT_3;
					}
					else if (field.typeId == UTILS::ReflectionManager::GetTypeId<MATH::Vector4f>()) {
						wType = UTILS::WidgetType::DRAG_FLOAT_4;
					}
				}

				float min = 0.0f, max = 0.0f, step = 0.1f;
				if (field.metadata.contains("EditRange")) {
					auto range = field.metadata.get<MATH::Vector2f>("EditRange", MATH::Vector2f(0.0f, 0.0f));
					min = range.x;
					max = range.y;
				}
				if (field.metadata.contains("EditStep")) {
					step = field.metadata.get<float>("EditStep", 0.1f);
				}

				ImGuiID fieldId = ImGui::GetID(fieldName.c_str());
				ImGui::PushID(fieldName.c_str());

				bool changed = false;
				bool activated = false;
				bool deactivated = false;

				switch (wType) {
				case UTILS::WidgetType::DRAG_FLOAT: {
					float val = field.get<float>(component.get());
					changed = ImGui::DragFloat(fieldName.c_str(), &val, step, min, max);
					activated = ImGui::IsItemActivated();
					deactivated = ImGui::IsItemDeactivatedAfterEdit();
					if (changed) {
						field.set<float>(component.get(), val);
					}
					break;
				}
				case UTILS::WidgetType::DRAG_INT: {
					int val = field.get<int>(component.get());
					changed = ImGui::DragInt(fieldName.c_str(), &val, step, min, max);
					activated = ImGui::IsItemActivated();
					deactivated = ImGui::IsItemDeactivatedAfterEdit();
					if (changed) {
						field.set<int>(component.get(), val);
					}
					break;
				}
				case UTILS::WidgetType::BOOL: {
					bool val = field.get<bool>(component.get());
					changed = ImGui::Checkbox(fieldName.c_str(), &val);
					activated = ImGui::IsItemActivated();
					deactivated = ImGui::IsItemDeactivatedAfterEdit();
					if (changed) {
						field.set<bool>(component.get(), val);
					}
					break;
				}
				case UTILS::WidgetType::STRING: {
					std::string val = field.get<std::string>(component.get());
					changed = IMGUI::InputText(fieldName, "##str_edit", val);
					activated = ImGui::IsItemActivated();
					deactivated = ImGui::IsItemDeactivatedAfterEdit();
					if (changed) {
						field.set<std::string>(component.get(), val);
					}
					break;
				}
				case UTILS::WidgetType::DRAG_FLOAT_3: {
					if (field.typeId == UTILS::ReflectionManager::GetTypeId<MATH::Vector2f>()) {
						MATH::Vector2f val = field.get<MATH::Vector2f>(component.get());
						int state = IMGUI::DrawCombineVecEdit(fieldName, 2, val, min, max, step, false);
						changed = state & 1;
						activated = state & 2;
						deactivated = state & 4;
						if (changed) {
							field.set<MATH::Vector2f>(component.get(), val);
						}
					}
					else {
						MATH::Vector3f val = field.get<MATH::Vector3f>(component.get());
						int state = IMGUI::DrawCombineVecEdit(fieldName, 3, val, min, max, step, false);
						changed = state & 1;
						activated = state & 2;
						deactivated = state & 4;
						if (changed) {
							field.set<MATH::Vector3f>(component.get(), val);
						}
					}
					break;
				}
				case UTILS::WidgetType::DRAG_FLOAT_4: {
					MATH::Vector4f val = field.get<MATH::Vector4f>(component.get());
					int state = IMGUI::DrawCombineVecEdit(fieldName, 4, val, min, max, step, false);
					changed = state & 1;
					activated = state & 2;
					deactivated = state & 4;
					if (changed) {
						field.set<MATH::Vector4f>(component.get(), val);
					}
					break;
				}
				case UTILS::WidgetType::DRAG_COLOR_3: {
					MATH::Vector3f val = field.get<MATH::Vector3f>(component.get());
					int state = IMGUI::DrawCombineVecEdit(fieldName, 3, val, min, max, step, true);
					changed = state & 1;
					activated = state & 2;
					deactivated = state & 4;
					if (changed) {
						field.set<MATH::Vector3f>(component.get(), val);
					}
					break;
				}
				case UTILS::WidgetType::DRAG_COLOR_4: {
					MATH::Vector4f val = field.get<MATH::Vector4f>(component.get());
					int state = IMGUI::DrawCombineVecEdit(fieldName, 4, val, min, max, step, true);
					changed = state & 1;
					activated = state & 2;
					deactivated = state & 4;
					if (changed) {
						field.set<MATH::Vector4f>(component.get(), val);
					}
					break;
				}
				case UTILS::WidgetType::COMBO: {
					auto* enumInfo = UTILS::ReflectionManager::Instance().getEnum(field.typeId);
					if (enumInfo) {
						int val = field.get<int>(component.get());
						std::string currentName = enumInfo->valueToName.count(val) ? enumInfo->valueToName[val] : "Unknown";
						if (ImGui::BeginCombo(fieldName.c_str(), currentName.c_str())) {
							for (const auto& [name, v] : enumInfo->nameToValue) {
								bool isSelected = (v == val);
								if (ImGui::Selectable(name.c_str(), isSelected)) {
									try {
										field.set<int>(component.get(), v);
										EditorRender::GlobalState.mCommandHistory.addCommand(
											std::make_unique<ReflectionChangePropertyCommand>(selectObject, typeIdName, fieldName, val, v));
									} catch (...) { }
								}
								if (isSelected) {
									ImGui::SetItemDefaultFocus();
								}
							}
							ImGui::EndCombo();
						}
					}
					else {
						ImGui::Text("Enum info missing for %s", fieldName.c_str());
					}
					break;
				}
				case UTILS::WidgetType::MATERIAL: {
					ImGui::BeginDisabled(prefabMember);
					auto materials = field.get<ECS::MaterialRenderer::MaterialList>(component.get());
					DrawMaterialWidget(materials);
					ImGui::EndDisabled();
					break;
				}
				default:
					ImGui::Text("Unsupported widget for %s", fieldName.c_str());
					break;
				}

				static std::map<ImGuiID, UTILS::Any> activeEdits;
				if (activated && field.getter) {
					activeEdits[fieldId] = field.getter(component.get());
				}
				if (deactivated && field.getter) {
					if (activeEdits.contains(fieldId)) {
						UTILS::Any oldVal = activeEdits[fieldId];
						UTILS::Any newVal = field.getter(component.get());
						EditorRender::GlobalState.mCommandHistory.addCommand(std::make_unique<ReflectionChangePropertyCommand>(
							selectObject, typeIdName, fieldName, std::move(oldVal), std::move(newVal)));
						activeEdits.erase(fieldId);
					}
				}

				ImGui::PopID();
			}
		}
		else {
			ImGui::Text("No reflection data for %s", compName.c_str());
		}
	}
}

void ComponentInspectorWindow::draw() {
	const auto selectObject = EditorRender::GlobalState.mSelectObject;

	ImGui::Begin((ICON_FA_DATABASE + std::string(" Component Inspector V2")).c_str(), &mIsOpen);

	if (!selectObject) {
		ImGui::Text("Object not selected");
		ImGui::End();
		return;
	}

	static std::map<std::string, std::string> iconComp = {
		{ "TransformComponent", ICON_FA_GLOBE },
		{ "SpotLight", ICON_FA_LIGHTBULB },
		{ "DirectionalLight", ICON_FA_SUN },
		{ "PointLight", ICON_FA_LIGHTBULB },
		{ "AmbientSphereLight", ICON_FA_CIRCLE },
		{ "AmbientLight", ICON_FA_SQUARE },
		{ "CameraComponent", ICON_FA_CAMERA },
		{ "AudioListenerComponent", ICON_FA_MUSIC },
		{ "AudioComponent", ICON_FA_MUSIC },
		{ "InputComponent", ICON_FA_HAND_POINT_UP },
		{ "LogicComponent", ICON_FA_CODE },
		{ "MaterialRenderer", ICON_FA_IMAGE },
		{ "ModelRenderer", ICON_FA_CUBE },
		{ "PhysicsComponent", ICON_FA_WEIGHT },
		{ "ScriptComponent", ICON_FA_CODE },
		{ "IkigaiScriptComponent", ICON_FA_CODE },
	};

	const bool streamed = PREFABS::Streamed(*selectObject);
	if (streamed) {
		ImGui::TextWrapped("Streamed cell. Edit the source prefab to keep changes.");
	}
	const auto* instance = PREFABS::Manager().getCurrentScene().prefabFor(selectObject->getIDInt());
	if (instance) {
		ImGui::TextWrapped("Prefab: %s", instance->entry.at("Prefab").get<std::string>().c_str());
		if (!PREFABS::Locked(*selectObject)) {
			PREFABS::DrawOverrides(*selectObject, *instance);
		}
	}
	ImGui::BeginDisabled(PREFABS::Locked(*selectObject));
	drawObjectInfo(selectObject);
	ImGui::EndDisabled();
	ImGui::BeginDisabled(streamed || instance != nullptr);
	drawAddComponent(selectObject);
	ImGui::EndDisabled();

	auto components = selectObject->getComponents();
	for (auto& [_, component] : components) {
		auto compName = component->getName();
		auto typeIdName = component->getTypeidName();
		auto iconIt = iconComp.find(compName);
		auto iconStr = (iconIt != iconComp.end()) ? iconIt->second : ICON_FA_GLOBE;

		ImGui::BeginDisabled(streamed || (instance && PREFABS::Locked(*selectObject)));
		drawComponent(selectObject, component, compName, typeIdName, iconStr);
		ImGui::EndDisabled();
	}
	ImGui::End();
}
#endif
