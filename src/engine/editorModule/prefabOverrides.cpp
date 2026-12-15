#include "prefabOverrides.h"
#ifdef USE_EDITOR
#include "coreModule/ecs/componentCatalog.h"
#include "prefabEditor.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/jsonLoader.h"
#include "sceneModule/prefabVariant.h"
#include "sceneModule/sceneObjectDescriptor.h"
namespace IKIGAI::EDITOR::PREFABS {
namespace {
	using namespace SCENE_SYSTEM;
	using DOCUMENT::Json;
	std::optional<UTILS::Any> ReadField(const UTILS::FieldInfo& field, Json value) {
		using Types = UTILS::ReflectionManager;
		if (field.typeId == Types::GetTypeId<float>() && value.is_number()) {
			return UTILS::Any(serde::deserialize<float>(value));
		}
		if (field.typeId == Types::GetTypeId<int>() && value.is_number_integer()) {
			return UTILS::Any(serde::deserialize<int>(value));
		}
		if (field.typeId == Types::GetTypeId<bool>() && value.is_boolean()) {
			return UTILS::Any(serde::deserialize<bool>(value));
		}
		if (field.typeId == Types::GetTypeId<std::string>() && value.is_string()) {
			return UTILS::Any(serde::deserialize<std::string>(value));
		}
		if (field.typeId == Types::GetTypeId<MATH::Vector2f>() && value.is_object()) {
			return UTILS::Any(serde::deserialize<MATH::Vector2f>(value));
		}
		if (field.typeId == Types::GetTypeId<MATH::Vector3f>() && value.is_object()) {
			return UTILS::Any(serde::deserialize<MATH::Vector3f>(value));
		}
		if (field.typeId == Types::GetTypeId<MATH::Vector4f>() && value.is_object()) {
			return UTILS::Any(serde::deserialize<MATH::Vector4f>(value));
		}
		return {};
	}
	void ComponentFields(const ECS::Object& object, const Json& base, const Json& changes) {
		const auto components = object.getComponents();
		for (const auto& data : base.at("Components")) {
			const auto* record = ECS::ComponentCatalog::instance().findInJson(data);
			if (!record || !changes.contains(record->typeKey) || !components.contains(record->type)) {
				continue;
			}
			auto component = components.at(record->type);
			if (!component) {
				continue;
			}
			const auto type = component->getTypeidName();
			const auto* info = UTILS::ReflectionManager::Instance().getType(type);
			for (const auto& [name, value] : changes.at(record->typeKey).items()) {
				const auto label = record->name + "." + name;
				if (info && info->mFields.contains(name) && data.contains(name)) {
					const auto& field = info->mFields.at(name);
					const auto flags = field.metadata.get<std::vector<std::string>>("Flags", {});
					if (field.getter && field.setter && std::ranges::find(flags, "USE_IN_EDITOR_COMPONENT_INSPECTOR") != flags.end()) {
						if (auto source = ReadField(field, data.at(name))) {
							ImGui::PushID(label.c_str());
							const bool revert = ImGui::SmallButton("Revert");
							ImGui::PopID();
							ImGui::SameLine();
							if (revert) {
								auto selected = Manager().getCurrentScene().findObjectByID(object.getID());
								EditorRender::GlobalState.mCommandHistory.addCommand(std::make_unique<ReflectionChangePropertyCommand>(
									selected, type, name, field.getter(component.get()), std::move(*source)));
							}
						}
					}
				}
				ImGui::TextUnformatted(label.c_str());
			}
		}
	}
	struct AssetEdit {
		std::string path {};
		int root = 0;
		std::string before {};
		std::string after {};
		Json oldBaseline {};
		Json newBaseline {};
	};
	std::string ReadText(const std::string& path) {
		auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getFile(path);
		if (!file || !file->isValid()) {
			throw std::runtime_error("Cannot read " + path);
		}
		return file->readStr();
	}
	void CommitEdit(Scene& scene, const AssetEdit& edit, bool undo) {
		auto instance = std::ranges::find_if(
			scene.prefabInstances, [&](const auto& item) { return item.entry.at("Id") == edit.root && item.entry.at("Prefab") == edit.path; });
		const auto& expected = undo ? edit.after : edit.before;
		if (instance == scene.prefabInstances.end() || instance->baseline != (undo ? edit.newBaseline : edit.oldBaseline)
			|| ReadText(edit.path) != expected) {
			throw std::runtime_error("Prefab changed since this edit. Reload before applying overrides.");
		}
		const auto& text = undo ? edit.before : edit.after;
		auto baseline = undo ? edit.oldBaseline : edit.newBaseline;
		auto& files = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
		files.writeAtomic(edit.path, { reinterpret_cast<const uint8_t*>(text.data()), text.size() }).get();
		instance->baseline.swap(baseline);
	}
	enum class Field { Name, Tag, Active, Visible, Position, Rotation, Scale };
	struct Values {
		ECS::Object::Descriptor object {};
		ECS::TransformComponent::Descriptor transform {};
	};
	void Restore(Scene& scene, int id, const Values& values, const std::vector<Field>& fields) {
		auto object = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
		if (!object || !scene.isPrefabRoot(id)) {
			throw std::runtime_error("Prefab root no longer exists");
		}
		for (const auto field : fields) {
			switch (field) {
			case Field::Name:
				object->setName(values.object.Name);
				break;
			case Field::Tag:
				object->setTag(values.object.Tag);
				break;
			case Field::Active:
				object->setActive(values.object.IsActive);
				break;
			case Field::Visible:
				object->setVisible(values.object.IsVisible);
				break;
			case Field::Position:
				object->getTransform()->setLocalPosition(values.transform.LocalPosition);
				break;
			case Field::Rotation:
				object->getTransform()->setLocalRotation(MATH::QuaternionF(values.transform.LocalRotation));
				break;
			case Field::Scale:
				object->getTransform()->setLocalScale(values.transform.LocalScale);
				break;
			}
		}
	}
}
void ApplyRootOverrides(int id) {
	using namespace SCENE_SYSTEM;
	auto& scene = Manager().getCurrentScene();
	const auto* instance = scene.prefabFor(id);
	auto object = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
	if (!instance || !object || !scene.isPrefabRoot(id) || instance->entry.contains("NestedInstances")) {
		throw std::runtime_error("Select a flat prefab root");
	}
	auto reference = instance->entry;
	auto edit = std::make_shared<AssetEdit>();
	edit->root = id;
	edit->path = reference.at("Prefab").get<std::string>();
	edit->before = ReadText(edit->path);
	auto source = Json::parse(edit->before, nullptr, true, true);
	auto resolved = UTILS::ApplyPatches(source, edit->path);
	if (resolved.isErr()) {
		throw std::runtime_error(resolved.unwrapErr().text);
	}
	const auto& parent = resolved.unwrap();
	const auto baseline = [&](const Json& asset) {
		DOCUMENT::Resolver resolver(Json::array({ reference }));
		return resolver
			.Expand(reference,
				[&](const std::string& path) {
					if (path != edit->path) {
						throw std::runtime_error("Prefab structure changed. Reload before applying overrides.");
					}
					return asset;
				})
			.instances.front()
			.baseline;
	};
	edit->oldBaseline = baseline(parent);
	if (edit->oldBaseline != instance->baseline) {
		throw std::runtime_error("Prefab source changed. Reload before applying overrides.");
	}
	const auto original = std::ranges::find_if(edit->oldBaseline, [id](const auto& entry) { return entry.at("Id") == id; });
	if (original == edit->oldBaseline.end()) {
		throw std::runtime_error("Missing prefab root");
	}
	auto overrides = DOCUMENT::DiffObject(*original, WriteSceneObject(*object));
	if (overrides.empty()) {
		return;
	}
	reference["Overrides"][std::to_string(DOCUMENT::Id(parent.at("RootId")))] = std::move(overrides);
	const auto delta = DOCUMENT::MakeVariant(parent, reference);
	const auto& patch = delta.at(UTILS::PATCH_KEY);
	auto changed = parent.patch(patch);
	DOCUMENT::ValidatePrefab(changed);
	edit->newBaseline = baseline(changed);
	if (source.contains(UTILS::PATCH_KEY)) {
		auto& operations = source.at(UTILS::PATCH_KEY);
		operations.insert(operations.end(), patch.begin(), patch.end());
	}
	else {
		source = std::move(changed);
	}
	edit->after = source.dump(2) + "\n";
	EditorRender::GlobalState.mCommandHistory.addCommand(std::make_unique<Command>(
		"Apply Prefab Overrides", [edit](auto& scene) { CommitEdit(scene, *edit, false); }, [edit](auto& scene) { CommitEdit(scene, *edit, true); }));
}
void DrawOverrides(const ECS::Object& object, const SCENE_SYSTEM::DOCUMENT::Instance& instance) {
	using namespace SCENE_SYSTEM;
	const int id = object.getIDInt();
	if (!instance.variantParent.empty()) {
		ImGui::TextWrapped("Variant of %s", instance.variantParent.c_str());
	}
	if (instance.entry.contains("NestedInstances")) {
		for (const auto& nested : instance.entry.at("NestedInstances")) {
			if (nested.at("Id") == id) {
				ImGui::TextWrapped("Variant of %s", nested.at("Prefab").get_ref<const std::string&>().c_str());
			}
		}
	}
	if (!ImGui::CollapsingHeader("Prefab root overrides")) {
		return;
	}
	try {
		const auto found = std::ranges::find_if(instance.baseline, [id](const auto& entry) { return entry.at("Id") == id; });
		if (found == instance.baseline.end()) {
			throw std::runtime_error("Missing prefab baseline");
		}
		auto base = *found;
		const auto patch = DOCUMENT::DiffObject(base, WriteSceneObject(object));
		if (!patch.empty() && !instance.entry.contains("NestedInstances")) {
			if (ImGui::Button("Apply root overrides to asset...")) {
				ImGui::OpenPopup("Apply prefab changes");
			}
			bool apply = false;
			if (ImGui::BeginPopupModal("Apply prefab changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
				ImGui::Text("Update %s?", instance.entry.at("Prefab").get_ref<const std::string&>().c_str());
				ImGui::TextUnformatted("Includes local transform and component edits. Reload other instances to see changes.");
				if (ImGui::Button("Apply")) {
					apply = true;
					ImGui::CloseCurrentPopup();
				}
				ImGui::SameLine();
				if (ImGui::Button("Cancel")) {
					ImGui::CloseCurrentPopup();
				}
				ImGui::EndPopup();
			}
			if (apply) {
				ApplyRootOverrides(id);
				return;
			}
		}
		if (patch.contains("Components")) {
			ComponentFields(object, base, patch.at("Components"));
		}
		std::vector<Field> changed;
		std::vector<Field> revert;
		const auto row = [&](const DOCUMENT::Json& changes, const char* key, Field field) {
			if (!changes.contains(key)) {
				return;
			}
			changed.push_back(field);
			ImGui::PushID(key);
			if (ImGui::SmallButton("Revert")) {
				revert.push_back(field);
			}
			ImGui::SameLine();
			ImGui::TextUnformatted(key);
			ImGui::PopID();
		};
		row(patch, "Name", Field::Name);
		row(patch, "Tag", Field::Tag);
		row(patch, "IsActive", Field::Active);
		row(patch, "IsVisible", Field::Visible);
		if (patch.contains("Transform")) {
			const auto& transform = patch.at("Transform");
			row(transform, "LocalPosition", Field::Position);
			row(transform, "LocalRotation", Field::Rotation);
			row(transform, "LocalScale", Field::Scale);
		}
		if (patch.empty()) {
			ImGui::TextUnformatted("No editable root overrides");
		}
		if (changed.size() > 1 && ImGui::Button("Revert object and transform")) {
			revert = changed;
		}
		if (revert.empty()) {
			return;
		}
		const Values before { object.getDescriptor(), object.getTransform()->getDescriptor() };
		const Values after { serde::deserialize<SceneObjectDocument>(base),
			serde::deserialize<ECS::TransformComponent::Descriptor>(DOCUMENT::Transform(base)) };
		EditorRender::GlobalState.mCommandHistory.addCommand(std::make_unique<Command>(
			"Revert Prefab Overrides", [id, after, revert](auto& scene) { Restore(scene, id, after, revert); },
			[id, before, revert](auto& scene) { Restore(scene, id, before, revert); }));
	} catch (const std::exception& exception) {
		ImGui::TextWrapped("Cannot inspect prefab overrides: %s", exception.what());
	}
}
}
#endif
