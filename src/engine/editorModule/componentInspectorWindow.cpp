#ifdef USE_EDITOR
#define IMGUI_DEFINE_MATH_OPERATORS
#endif
#include "componentInspectorWindow.h"
#include "api/lightEdit.h"
#include "audioModule/audioSource.h"
#include "coreModule/ecs/components/audioComponent.h"
#include "coreModule/ecs/components/decalComponent.h"
#include "coreModule/ecs/components/environmentComponent.h"
#include "coreModule/ecs/components/facialAnimationComponent.h"
#include "coreModule/ecs/components/foliageComponent.h"
#include "coreModule/ecs/components/gpuParticleSystem3DComponent.h"
#include "coreModule/ecs/components/modelRenderer.h"
#include "coreModule/ecs/components/particleSystemComponent.h"
#include "coreModule/ecs/components/pointLight.h"
#include "coreModule/ecs/components/postProcessVolumeComponent.h"
#include "coreModule/ecs/components/surfaceComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "coreModule/ecs/components/vegetationInteractorComponent.h"
#include "decalEditor.h"
#include "destructionEditor.h"
#include "environmentEditor.h"
#include "fileBrowser.h"
#include "renderModule/backends/interface/materialInterface.h"
#include "renderModule/camera.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/modelManager.h"
#include "sceneEdits.h"
#include "surfaceEditor.h"
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/stringUtils.h"
#include <magic_enum.hpp>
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

namespace {
struct FieldScope {
	FieldScope(const std::string& field, bool disabled) {
		ImGui::PushID(field.c_str());
		ImGui::BeginDisabled(disabled);
	}
	~FieldScope() {
		ImGui::EndDisabled();
		ImGui::PopID();
	}
};

std::vector<std::string> ComponentNames() {
	std::vector<std::string> names;
	for (const auto* info : IKIGAI::UTILS::ReflectionManager::Instance().getTypesInGroup("Component")) {
		if (info->mFields.contains("ClassName")) {
			auto name = info->mFields.at("ClassName").get<std::string>(nullptr);
			if (name != "TransformComponent") {
				names.push_back(name);
			}
		}
	}
	std::sort(names.begin(), names.end());
	names.erase(std::unique(names.begin(), names.end()), names.end());
	return names;
}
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
	ImGui::Text("ID %d", selectObject->getIDInt());

	auto edit = [&](const char* label, std::string value, auto setter) {
		const auto field = ImGui::GetID(label);
		const auto before = value;
		const bool changed = ImGui::InputText(label, &value);
		if (ImGui::IsItemActivated()) {
			mEditingField = 0;
		}
		if (changed) {
			auto& history = EditorRender::GlobalState.mCommandHistory;
			if (mEditingField != field || !mTextDraft || mLastRevision != history.revision()) {
				// The command keeps the final text even when selection changes before deactivation.
				mTextDraft = std::make_shared<std::string>(value);
				auto apply = [id = selectObject->getIDInt(), setter](auto text) {
					return [id, setter, text](SCENE_SYSTEM::Scene& scene) {
						auto object = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
						if (object) {
							std::invoke(setter, *object, *text);
						}
					};
				};
				history.addCommand(std::make_unique<PREFABS::Command>(
					std::string("Change ") + label, apply(mTextDraft), apply(std::make_shared<const std::string>(before))));
				mEditingField = field;
				mLastRevision = history.revision();
			}
			else {
				*mTextDraft = value;
				std::invoke(setter, *selectObject, value);
			}
		}
		if (ImGui::IsItemDeactivated() && mEditingField == field) {
			mEditingField = 0;
		}
	};
	edit("Name", selectObject->getName(), &ECS::Object::setName);
	edit("Tag", selectObject->getTag(), &ECS::Object::setTag);
}

void ComponentInspectorWindow::drawAddComponent(std::shared_ptr<ECS::Object> selectObject) {
	if (ImGui::Button("Add Component")) {
		mComponentName.clear();
		ImGui::OpenPopup("Choose component");
	}
	if (ImGui::BeginPopup("Choose component")) {
		if (ImGui::IsWindowAppearing()) {
			ImGui::SetKeyboardFocusHere();
		}
		ImGui::InputTextWithHint("##type", "Search components", &mComponentName);
		static const auto names = ComponentNames();
		const auto query = UTILS::ToLower(mComponentName);
		for (const auto& name : names) {
			const auto* record = ECS::ComponentCatalog::instance().findByName(name);
			if (!record || UTILS::ToLower(name).find(query) == std::string::npos) {
				continue;
			}
			const bool present = !!record->resolve(*selectObject);
			ImGui::BeginDisabled(present);
			const bool add = ImGui::Selectable(name.c_str());
			ImGui::EndDisabled();
			if (present) {
				ImGui::SetItemTooltip("Already attached");
			}
			if (add) {
				try {
					AddSceneComponent(*selectObject, name);
					mError.clear();
				} catch (const std::exception& e) {
					mError = e.what();
				}
				break;
			}
		}
		ImGui::EndPopup();
	}
}

namespace IKIGAI::EDITOR {
namespace {
	std::string DropPath(const char* type) {
		if (!ImGui::BeginDragDropTarget()) {
			return {};
		}
		const auto* data = ImGui::AcceptDragDropPayload(type);
		ImGui::EndDragDropTarget();
		if (!data || data->DataSize <= 1) {
			return {};
		}
		auto path = RESOURCES::FileSystem::normalizePath(std::string(static_cast<const char*>(data->Data), data->DataSize - 1));
		if (!RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().isFileExist(path)) {
			throw std::runtime_error("Missing asset: " + path);
		}
		return path;
	}

	template <typename Component, typename Resource, typename Assign>
	void AssignResource(int id, const std::string& label, std::shared_ptr<Resource> before, std::shared_ptr<Resource> after, Assign assign) {
		if (!after) {
			throw std::runtime_error("The asset could not be loaded");
		}
		if (before == after) {
			return;
		}
		auto change = [id, assign](const auto& value) {
			return [id, assign, value](SCENE_SYSTEM::Scene& scene) {
				auto object = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
				if (!object) {
					throw std::runtime_error("Missing asset owner");
				}
				auto target = object->getComponent<Component>();
				if (!target) {
					throw std::runtime_error("Missing asset component");
				}
				assign(*target, value);
			};
		};
		EditorRender::GlobalState.mCommandHistory.addCommand(std::make_unique<PREFABS::Command>(label, change(after), change(before)));
	}

	void drawParticleSlot(const std::string& path) {

		ImGui::TextWrapped("%s", path.c_str());
		ImGui::BeginDisabled(path.empty());
		if (ImGui::Button("Open Particle Editor")) {
			EditorRender::GlobalState.mResPath = path;
			EditorRender::GlobalState.mResType = File::FileType::PARTICLE;
		}
		ImGui::EndDisabled();
	}

	void DrawResourceSlots(ECS::Object& object, ECS::ComponentBase& component) {
		if (auto* effect = dynamic_cast<ECS::ParticleSystem2DComponent*>(&component)) {
			drawParticleSlot(effect->getDescriptor().EffectPath);
		}
		if (auto* effect = dynamic_cast<ECS::ParticleSystem3DComponent*>(&component)) {
			drawParticleSlot(effect->getDescriptor().EffectPath);
		}
		if (auto* burst = dynamic_cast<ECS::GpuParticleSystem3DComponent*>(&component)) {
			drawParticleSlot(burst->getDescriptor().EffectPath);
			ImGui::TextDisabled("GPU bursts use the saved effect on resource load.");
		}
		if (auto* model = dynamic_cast<ECS::ModelRenderer*>(&component)) {
			const auto current = model->getModel();
			ImGui::TextUnformatted("Model");
			ImGui::Button(current ? current->getPath().c_str() : "Drop a model here", ImVec2(-1, 0));
			auto path = DropPath("DND_MODEL_PATH");
			if (!path.empty()) {
				auto resource = RESOURCES::ServiceManager::Get<RESOURCES::ModelLoader>().loadResource(
					path, path.ends_with(".model") ? RESOURCES::ELoadingType::RESOURCE : RESOURCES::ELoadingType::FILE);
				AssignResource<ECS::ModelRenderer>(
					object.getIDInt(), "Assign model", current, resource, [](auto& target, const auto& value) { target.setModel(value); });
			}
		}
		if (auto* renderer = dynamic_cast<ECS::MaterialRenderer*>(&component)) {
			const auto& materials = renderer->getMaterials();
			for (unsigned i = 0; i < materials.size(); ++i) {
				const auto current = materials[i];
				ImGui::Text("Material %u", i);
				if (current) {
					ImGui::SameLine();
					if (ImGui::SmallButton(("Edit shared material##" + std::to_string(i)).c_str())) {
						EditorRender::GlobalState.mSelectMaterial = current;
					}
				}
				ImGui::PushID(static_cast<int>(i));
				ImGui::Button(current ? current->getPath().c_str() : "Drop a .mat here", ImVec2(-1, 0));
				ImGui::PopID();
				auto path = DropPath("DND_MATERIAL_PATH");
				if (!path.empty()) {
					auto resource = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource(path);
					AssignResource<ECS::MaterialRenderer>(object.getIDInt(), "Assign material", current, resource,
						[i](auto& target, const auto& value) { target.setMaterial(i, value); });
				}
				// MaterialRenderer serializes a dense prefix of occupied slots.
				if (!current) {
					break;
				}
			}
		}
	}
}
}
void ComponentInspectorWindow::drawComponent(std::shared_ptr<ECS::Object> selectObject, UTILS::WeakPtr<ECS::ComponentBase> component,
	const std::string& compName, const std::string& typeIdName, const std::string& iconStr) {
	auto title = iconStr + std::string(" ") + compName;

	const auto type = std::type_index(typeid(*component));
	const bool removable = type != typeid(ECS::TransformComponent) && !PREFABS::Member(*selectObject);
	bool keep = true;
	const bool expanded
		= ImGui::CollapsingHeader(title.c_str(), removable ? &keep : nullptr, ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow);
	if (!keep) {
		try {
			RemoveSceneComponent(*selectObject, type);
			mError.clear();
		} catch (const std::exception& e) {
			mError = e.what();
		}
		return;
	}
	if (expanded) {
#if USE_LUA || USE_IKIGAI_SCRIPT
		try {
			if (DrawSceneScript(*selectObject, *component, mScriptInspector)) {
				return;
			}
		} catch (const std::exception& e) {
			mError = e.what();
			return;
		}
#endif
		auto* typeInfo = UTILS::ReflectionManager::Instance().getType(typeIdName);
		// Custom editors may change topology or shared assets. A prefab instance
		// only exposes the reflected property editors below.
		const bool prefabMember = PREFABS::Member(*selectObject);
		ImGui::BeginDisabled(prefabMember);
		try {
			DrawResourceSlots(*selectObject, *component);
		} catch (const std::exception& e) {
			mError = e.what();
		}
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
		if (type == typeid(ECS::AudioComponent)) {
			ImGui::TextWrapped("The scene stores the audio source path. Playback settings only affect the current session.");
		}
		bool hasEditorFields = false;
		if (typeInfo) {
			for (auto& [fieldName, field] : typeInfo->mFields) {
				auto wType = field.metadata.get<UTILS::WidgetType>("EditWidget", UTILS::WidgetType::NONE);
				auto wFlags = field.metadata.get<std::vector<std::string>>("Flags", {});

				if (std::find(wFlags.begin(), wFlags.end(), "USE_IN_EDITOR_COMPONENT_INSPECTOR") == wFlags.end()) {
					continue;
				}

				hasEditorFields = true;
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

				float min = 0.0f;
				float max = 0.0f;
				float step = 0.1f;
				if (field.metadata.contains("EditRange")) {
					auto range = field.metadata.get<MATH::Vector2f>("EditRange", MATH::Vector2f(0.0f, 0.0f));
					min = range.x;
					max = range.y;
				}
				if (field.metadata.contains("EditStep")) {
					step = field.metadata.get<float>("EditStep", 0.1f);
				}

				ImGuiID fieldId = ImGui::GetID(fieldName.c_str());
				if (!field.getter) {
					ImGui::TextDisabled("Unreadable property: %s", fieldName.c_str());
					continue;
				}
				try {
					// Capture before the setter. A checkbox can activate, change and finish in one frame.
					auto before = field.getter(component.get());
					FieldScope scope(fieldName, wType == UTILS::WidgetType::MATERIAL ? prefabMember : !field.setter);
					bool changed = false;
					bool activated = false;
					bool deactivated = false;

					switch (wType) {
					case UTILS::WidgetType::DRAG_FLOAT: {
						float val = UTILS::any_cast<float>(before);
						changed = ImGui::DragFloat(fieldName.c_str(), &val, step, min, max);
						activated = ImGui::IsItemActivated();
						deactivated = ImGui::IsItemDeactivatedAfterEdit();
						if (fieldName == "Intensity" && dynamic_cast<ECS::PointLight*>(component.get())) {
							auto& history = EditorRender::GlobalState.mCommandHistory;
							if (activated) {
								mEditingField = 0;
							}
							if (changed && field.setter) {
								const bool merge = mEditingField == fieldId && mLastRevision == history.revision();
								if (auto failure
									= changeIntensity(PREFABS::Manager(), history, selectObject, UTILS::any_cast<float>(before), val, merge)) {
									mEditingField = 0;
									mError = *failure == EditorError::RollbackFailed
										? "Cannot verify light intensity. Check the scene and reload before editing."
										: "Unable to apply light intensity.";
								}
								else {
									mEditingField = fieldId;
									mLastRevision = history.revision();
								}
							}
							if (ImGui::IsItemDeactivated() && mEditingField == fieldId) {
								mEditingField = 0;
							}
							continue;
						}
						if (changed) {
							field.set<float>(component.get(), val);
						}
						break;
					}
					case UTILS::WidgetType::DRAG_INT: {
						int val = UTILS::any_cast<int>(before);
						changed = ImGui::DragInt(fieldName.c_str(), &val, step, min, max);
						activated = ImGui::IsItemActivated();
						deactivated = ImGui::IsItemDeactivatedAfterEdit();
						if (changed) {
							field.set<int>(component.get(), val);
						}
						break;
					}
					case UTILS::WidgetType::BOOL: {
						bool val = UTILS::any_cast<bool>(before);
						changed = ImGui::Checkbox(fieldName.c_str(), &val);
						activated = ImGui::IsItemActivated();
						deactivated = ImGui::IsItemDeactivatedAfterEdit();
						if (changed) {
							field.set<bool>(component.get(), val);
						}
						break;
					}
					case UTILS::WidgetType::STRING: {
						std::string val = UTILS::any_cast<std::string>(before);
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
							MATH::Vector2f val = UTILS::any_cast<MATH::Vector2f>(before);
							int state = IMGUI::DrawCombineVecEdit(fieldName, 2, val, min, max, step, false);
							changed = state & 1;
							activated = state & 2;
							deactivated = state & 4;
							if (changed) {
								field.set<MATH::Vector2f>(component.get(), val);
							}
						}
						else {
							MATH::Vector3f val = UTILS::any_cast<MATH::Vector3f>(before);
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
						MATH::Vector4f val = UTILS::any_cast<MATH::Vector4f>(before);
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
						MATH::Vector3f val = UTILS::any_cast<MATH::Vector3f>(before);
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
						MATH::Vector4f val = UTILS::any_cast<MATH::Vector4f>(before);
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
						// Keep the actual enum in Any for both the setter and Undo.
						auto drawEnum = [&]<class E>(E current) {
							if (ImGui::BeginCombo(fieldName.c_str(), magic_enum::enum_name(current).data())) {
								for (auto option : magic_enum::enum_values<E>()) {
									if (ImGui::Selectable(magic_enum::enum_name(option).data(), option == current) && option != current) {
										try {
											EditorRender::GlobalState.mCommandHistory.addCommand(std::make_unique<ReflectionChangePropertyCommand>(
												selectObject, typeIdName, fieldName, current, option));
										} catch (const std::exception& e) {
											mError = e.what();
										}
									}
								}
								ImGui::EndCombo();
							}
						};
						if (auto value = UTILS::any_cast<RENDER::ProjectionMode>(&before)) {
							drawEnum(*value);
						}
						else if (auto value = UTILS::any_cast<AUDIO::SoundStatus>(&before)) {
							drawEnum(*value);
						}
						else {
							ImGui::TextDisabled("Unsupported enum: %s", fieldName.c_str());
						}
						break;
					}
					case UTILS::WidgetType::MATERIAL: {
						auto materials = UTILS::any_cast<ECS::MaterialRenderer::MaterialList>(before);
						ImGui::TextWrapped(
							"Uniform changes affect all users of this material for this session. Use Edit shared material to save the asset.");
						DrawMaterialWidget(materials);
						break;
					}
					default:
						ImGui::Text("Unsupported widget for %s", fieldName.c_str());
						break;
					}

					if (activated) {
						mEditingField = 0;
					}
					if (changed && field.setter && before.has_value()) {
						auto& history = EditorRender::GlobalState.mCommandHistory;
						auto after = field.getter(component.get());
						auto* previous = mEditingField == fieldId && history.revision() == mLastRevision && history.getCurrentIndex() >= 0
							? dynamic_cast<ReflectionChangePropertyCommand*>(history.getCommands().back().get())
							: nullptr;
						if (previous) {
							previous->setFinalValue(std::move(after));
						}
						else {
							history.recordApplied(std::make_unique<ReflectionChangePropertyCommand>(
								selectObject, typeIdName, fieldName, std::move(before), std::move(after)));
						}
						mEditingField = fieldId;
						mLastRevision = history.revision();
					}
					if (deactivated && mEditingField == fieldId) {
						mEditingField = 0;
					}

				} catch (const std::exception& error) {
					mError = fieldName + ": " + error.what();
				}
			}
		}

		if (!hasEditorFields && !prefabMember) {
			inspectComponent(component);
		}
	}
}

void ComponentInspectorWindow::draw() {
	if (ImGui::Begin("Component Inspector###json-view/component_inspector", &mIsOpen)) {
		ImGui::InputTextWithHint("##filter", "Filter components", &filter);
		drawContents();
	}
	ImGui::End();
}

void ComponentInspectorWindow::drawContents() {
	const auto selectObject = EditorRender::GlobalState.mSelectObject;
	if (!selectObject || !selectObject->isAlive()) {
		ImGui::TextDisabled("Select an object in the hierarchy or viewport");
		return;
	}
	auto& scene = PREFABS::Manager().getCurrentScene();
	if (mScene.lock() != scene.lifetime) {
		mScene = scene.lifetime;
		mEditingField = 0;
		mError.clear();
	}
	const auto& ids = EditorRender::GlobalState.mSelection;
	if (ids.size() > 1) {
		ImGui::Text("%zu selected", ids.size());
		if (ImGui::Button("Duplicate")) {
			PREFABS::Try(DuplicateSelection);
			return;
		}
		ImGui::SameLine();
		if (ImGui::Button("Delete")) {
			PREFABS::Try(DeleteSelection);
			return;
		}
		if (ImGui::Button("Show all")) {
			PREFABS::Try([] { SetSelectionFlag(false, true); });
		}
		ImGui::SameLine();
		if (ImGui::Button("Hide all")) {
			PREFABS::Try([] { SetSelectionFlag(false, false); });
		}
		if (ImGui::Button("Enable all")) {
			PREFABS::Try([] { SetSelectionFlag(true, true); });
		}
		ImGui::SameLine();
		if (ImGui::Button("Disable all")) {
			PREFABS::Try([] { SetSelectionFlag(true, false); });
		}
		ImGui::Separator();
		ImGui::TextWrapped("Properties below apply to %s only.", selectObject->getName().c_str());
	}
	ImGui::PushID(selectObject->getIDInt());
	if (!mError.empty()) {
		ImGui::TextWrapped("%s", mError.c_str());
		if (ImGui::SmallButton("Dismiss")) {
			mError.clear();
		}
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
	const auto query = UTILS::ToLower(filter);
	for (auto& [_, component] : components) {
		if (!component) {
			continue;
		}
		auto compName = component->getName();
		if (!query.empty() && UTILS::ToLower(compName).find(query) == std::string::npos) {
			continue;
		}
		auto typeIdName = component->getTypeidName();
		auto iconIt = iconComp.find(compName);
		auto iconStr = (iconIt != iconComp.end()) ? iconIt->second : ICON_FA_GLOBE;

		ImGui::BeginDisabled(streamed || (instance && PREFABS::Locked(*selectObject)));
		ImGui::PushID(typeIdName.c_str());
		drawComponent(selectObject, component, compName, typeIdName, iconStr);
		ImGui::PopID();
		ImGui::EndDisabled();
	}
	ImGui::PopID();
}
#endif
