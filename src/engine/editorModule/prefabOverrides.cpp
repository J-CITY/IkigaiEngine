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
	std::function<bool()> timelinePreviewActive;
	std::function<void()> stopTimelinePreview;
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
	bool EqualField(const UTILS::Any& left, const UTILS::Any& right) {
		if (left.type() != right.type()) {
			return false;
		}
		if (const auto* value = UTILS::any_cast<float>(&left)) {
			return *value == UTILS::any_cast<float>(right);
		}
		if (const auto* value = UTILS::any_cast<int>(&left)) {
			return *value == UTILS::any_cast<int>(right);
		}
		if (const auto* value = UTILS::any_cast<bool>(&left)) {
			return *value == UTILS::any_cast<bool>(right);
		}
		if (const auto* value = UTILS::any_cast<std::string>(&left)) {
			return *value == UTILS::any_cast<std::string>(right);
		}
		if (const auto* value = UTILS::any_cast<MATH::Vector2f>(&left)) {
			return *value == UTILS::any_cast<MATH::Vector2f>(right);
		}
		if (const auto* value = UTILS::any_cast<MATH::Vector3f>(&left)) {
			return *value == UTILS::any_cast<MATH::Vector3f>(right);
		}
		if (const auto* value = UTILS::any_cast<MATH::Vector4f>(&left)) {
			return *value == UTILS::any_cast<MATH::Vector4f>(right);
		}
		return false;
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
		StopTimelinePreview();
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
		StopTimelinePreview();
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
	struct ReloadEdit {
		std::vector<std::function<void(Scene&, bool)>> fields;
		std::vector<DOCUMENT::Instance> before;
		std::vector<DOCUMENT::Instance> after;
	};
	std::shared_ptr<ECS::Object> RequireObject(Scene& scene, int id) {
		auto object = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
		if (!object) {
			throw std::runtime_error("Missing prefab object " + std::to_string(id));
		}
		return object;
	}
	const Json& FindObject(const Json& objects, int id) {
		const auto object = std::ranges::find_if(objects, [id](const auto& entry) { return entry.at("Id") == id; });
		if (object == objects.end()) {
			throw std::runtime_error("Prefab member changed: " + std::to_string(id));
		}
		return *object;
	}
	bool IsLocalComponentValue(const Json& oldBase, const std::string& type, const std::string& name, const Json& value) {
		const auto found
			= std::ranges::find_if(oldBase.at("Components"), [&](const auto& component) { return DOCUMENT::ComponentTypeKey(component) == type; });
		if (found == oldBase.at("Components").end() || !found->contains(name)) {
			return true;
		}
		const auto* record = ECS::ComponentCatalog::instance().findInJson(*found);
		const auto* info = record ? UTILS::ReflectionManager::Instance().getType(record->typeName) : nullptr;
		if (!info || !info->mFields.contains(name)) {
			return true;
		}
		const auto& field = info->mFields.at(name);
		// Scene descriptors write native float/vector values. A decimal authored
		// in a JSON file may serialize with additional digits, even without an edit.
		const auto original = ReadField(field, found->at(name));
		const auto current = ReadField(field, value);
		return !original || !current || !EqualField(*original, *current);
	}
	Json InheritedChanges(const Json& oldBase, const Json& newBase, const Json& current) {
		auto changes = DOCUMENT::DiffObject(oldBase, newBase);
		const auto local = DOCUMENT::DiffObject(oldBase, current);
		for (const auto& [name, value] : local.items()) {
			if (!changes.contains(name)) {
				continue;
			}
			if (name == "Transform") {
				for (const auto& [field, ignored] : value.items()) {
					changes[name].erase(field);
				}
			}
			else if (name == "Components") {
				for (const auto& [type, fields] : value.items()) {
					if (changes[name].contains(type)) {
						for (const auto& [field, currentValue] : fields.items()) {
							if (IsLocalComponentValue(oldBase, type, field, currentValue)) {
								changes[name][type].erase(field);
							}
						}
						if (changes[name][type].empty()) {
							changes[name].erase(type);
						}
					}
				}
			}
			else {
				changes.erase(name);
			}
		}
		return changes;
	}
	void CheckRemovedFields(const Json& before, const Json& after) {
		for (const char* name : { "Name", "Tag", "IsActive", "IsVisible" }) {
			if (before.contains(name) && !after.contains(name)) {
				throw std::runtime_error("Removing object fields requires reopening the scene: " + std::string(name));
			}
		}
		for (const auto& component : before.at("Components")) {
			const auto type = DOCUMENT::ComponentTypeKey(component);
			const auto next
				= std::ranges::find_if(after.at("Components"), [&](const auto& value) { return DOCUMENT::ComponentTypeKey(value) == type; });
			for (const auto& [field, value] : component.items()) {
				if (next == after.at("Components").end() || !next->contains(field)) {
					throw std::runtime_error("Removing component fields requires reopening the scene: " + type + "." + field);
				}
			}
		}
	}
	void AddReloadFields(ReloadEdit& edit, ECS::Object& object, const Json& current, Json& target, const Json& changes) {
		const int id = object.getIDInt();
		const Values before { object.getDescriptor(), object.getTransform()->getDescriptor() };
		const Values after { serde::deserialize<SceneObjectDocument>(target),
			serde::deserialize<ECS::TransformComponent::Descriptor>(DOCUMENT::Transform(target)) };
		std::vector<Field> fields;
		for (const auto& [name, field] : std::initializer_list<std::pair<const char*, Field>> {
			 { "Name", Field::Name }, { "Tag", Field::Tag }, { "IsActive", Field::Active }, { "IsVisible", Field::Visible } }) {
			if (changes.contains(name)) {
				fields.push_back(field);
			}
		}
		if (changes.contains("Transform")) {
			for (const auto& [name, field] : std::initializer_list<std::pair<const char*, Field>> {
				 { "LocalPosition", Field::Position }, { "LocalRotation", Field::Rotation }, { "LocalScale", Field::Scale } }) {
				if (changes.at("Transform").contains(name)) {
					fields.push_back(field);
				}
			}
		}
		if (!fields.empty()) {
			edit.fields.emplace_back([id, before, after, fields](Scene& scene, bool undo) {
				// Reload supports unchanged child structure as well as the prefab root.
				auto object = RequireObject(scene, id);
				const auto& values = undo ? before : after;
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
			});
		}
		if (!changes.contains("Components")) {
			return;
		}
		for (const auto& [type, data] : changes.at("Components").items()) {
			const auto componentData
				= std::ranges::find_if(current.at("Components"), [&](const auto& c) { return DOCUMENT::ComponentTypeKey(c) == type; });
			if (componentData == current.at("Components").end()) {
				throw std::runtime_error("Missing prefab component: " + type);
			}
			const auto* record = ECS::ComponentCatalog::instance().findInJson(*componentData);
			auto component = record ? record->resolve(object) : nullptr;
			if (!component) {
				throw std::runtime_error("Missing live component: " + type);
			}
			const auto* info = UTILS::ReflectionManager::Instance().getType(component->getTypeidName());
			for (const auto& [name, value] : data.items()) {
				const auto failure = "Live reload cannot safely update " + type + "." + name + ". Reopen the scene to apply it.";
				if (!info || !info->mFields.contains(name)) {
					throw std::runtime_error(failure);
				}
				const auto field = info->mFields.at(name);
				const auto flags = field.metadata.get<std::vector<std::string>>("Flags", {});
				auto after = ReadField(field, value);
				if (!field.getter || !field.setter || !after || std::ranges::find(flags, "USE_IN_EDITOR_COMPONENT_INSPECTOR") == flags.end()) {
					throw std::runtime_error(failure);
				}
				const auto before = field.getter(dynamic_cast<void*>(component.get()));
				const auto serializedBefore = componentData->contains(name) ? ReadField(field, componentData->at(name)) : std::nullopt;
				if (before.type() != after->type() || !serializedBefore || !EqualField(before, *serializedBefore)) {
					throw std::runtime_error(failure);
				}
				edit.fields.emplace_back([id, record, field, name, before, after = std::move(*after)](Scene& scene, bool undo) {
					auto object = RequireObject(scene, id);
					auto component = record->resolve(*object);
					if (!component) {
						throw std::runtime_error("Prefab component was removed");
					}
					const auto& expected = undo ? before : after;
					field.setter(dynamic_cast<void*>(component.get()), expected);
					auto serialized = ReadField(field, record->write(*component).at(name));
					if (!serialized || !EqualField(*serialized, expected)) {
						throw std::runtime_error("Component did not accept prefab field " + record->name + "." + name);
					}
				});
			}
		}
	}
	void CommitReload(Scene& scene, const ReloadEdit& edit, bool undo) {
		StopTimelinePreview();
		const auto& expected = undo ? edit.after : edit.before;
		if (scene.prefabInstances.size() != expected.size()) {
			throw std::runtime_error("Prefab instances changed since preparing the reload");
		}
		for (std::size_t i = 0; i < expected.size(); ++i) {
			const auto& live = scene.prefabInstances[i];
			if (live.entry != expected[i].entry || live.baseline != expected[i].baseline || live.variantParent != expected[i].variantParent) {
				throw std::runtime_error("Prefab instances changed since preparing the reload");
			}
		}
		auto replacement = undo ? edit.before : edit.after;
		std::size_t applied = 0;
		try {
			for (; applied < edit.fields.size(); ++applied) {
				const auto index = undo ? edit.fields.size() - 1 - applied : applied;
				edit.fields[index](scene, undo);
			}
		} catch (...) {
			// A setter might have changed a value before reporting an error.
			const auto failure = std::current_exception();
			bool rollbackFailed = false;
			for (std::size_t count = applied + 1; count > 0; --count) {
				const auto index = undo ? edit.fields.size() - count : count - 1;
				try {
					edit.fields[index](scene, !undo);
				} catch (...) {
					rollbackFailed = true;
				}
			}
			if (rollbackFailed) {
				throw std::runtime_error("A component refused to restore its value after a failed prefab reload.");
			}
			std::rethrow_exception(failure);
		}
		scene.prefabInstances.swap(replacement);
	}
	bool InheritsFrom(std::string source, const std::string& path, const DOCUMENT::ReadFn& read) {
		std::set<std::string> parents;
		while (!source.empty()) {
			source = DOCUMENT::Path(source);
			if (source == path) {
				return true;
			}
			if (!parents.insert(source).second || parents.size() > 64) {
				throw std::runtime_error("Cycle or depth limit in prefab inheritance: " + source);
			}
			source = read(source).value("##parent", std::string {});
		}
		return false;
	}
	bool NestedAffected(const Json& entry, const std::string& path, const DOCUMENT::ReadFn& read) {
		if (const auto nested = entry.find("NestedInstances"); nested != entry.end()) {
			for (const auto& child : *nested) {
				if (InheritsFrom(child.at("Prefab").get<std::string>(), path, read) || NestedAffected(child, path, read)) {
					return true;
				}
			}
		}
		return false;
	}
}
void SetTimelinePreviewCallbacks(std::function<bool()> active, std::function<void()> stop) {
	timelinePreviewActive = std::move(active);
	stopTimelinePreview = std::move(stop);
}
void StopTimelinePreview() {
	if (stopTimelinePreview && timelinePreviewActive && timelinePreviewActive()) {
		stopTimelinePreview();
	}
}
std::size_t ReloadInstances(const std::string& path, const SCENE_SYSTEM::DOCUMENT::ReadFn& read) {
	using namespace SCENE_SYSTEM;
	auto& manager = Manager();
	if (!manager.hasCurrentScene() || !manager.isAuthoring() || manager.isPlaying() || manager.isEditingLocked()) {
		throw std::runtime_error("Reload prefab instances in Edit mode when scene operations are idle");
	}
	StopTimelinePreview();
	auto& scene = manager.getCurrentScene();
	auto combined = scene.serializeObjects();
	auto edit = std::make_shared<ReloadEdit>();
	edit->before = scene.prefabInstances;
	edit->after = edit->before;
	std::size_t changed = 0;
	for (auto& instance : edit->after) {
		const auto source = instance.entry.at("Prefab").get<std::string>();
		// A saved variant may have changed its parent since the instance was loaded.
		if (!InheritsFrom(source, path, read) && !InheritsFrom(instance.variantParent, path, read) && !NestedAffected(instance.entry, path, read)) {
			continue;
		}
		if (instance.entry.contains("NestedInstances")) {
			throw std::runtime_error("Live reload of nested prefab instances requires reopening the scene");
		}
		auto reference = instance.entry;
		reference.erase("Overrides");
		reference.erase("RootOverrides");
		const int root = DOCUMENT::Id(reference.at("Id"));
		reference["ParentId"] = RequireObject(scene, root)->getParentId();
		DOCUMENT::Resolver resolver(Json::array({ reference }));
		auto expanded = resolver.Expand(reference, read);
		auto& next = expanded.instances.front();
		if (next.entry.contains("NestedInstances") || DOCUMENT::ReadMap(instance.entry) != DOCUMENT::ReadMap(next.entry)) {
			throw std::runtime_error("Prefab member IDs or nesting changed. Reopen the scene to apply structural edits.");
		}
		if (instance.baseline == next.baseline && instance.entry == next.entry && instance.variantParent == next.variantParent) {
			continue;
		}
		for (const auto& oldBase : instance.baseline) {
			const int id = DOCUMENT::Id(oldBase.at("Id"));
			const auto& newBase = FindObject(next.baseline, id);
			const auto found = std::ranges::find_if(combined, [id](const auto& entry) { return entry.at("Id") == id; });
			if (found == combined.end() || !DOCUMENT::SameStructure(oldBase, *found, id != root)
				|| !DOCUMENT::SameStructure(oldBase, newBase, id != root)) {
				throw std::runtime_error("Prefab hierarchy or component structure changed. Reopen the scene to apply structural edits.");
			}
			CheckRemovedFields(oldBase, newBase);
			const auto current = *found;
			const auto changes = InheritedChanges(oldBase, newBase, current);
			DOCUMENT::ApplyObjectOverrides(*found, changes);
			AddReloadFields(*edit, *RequireObject(scene, id), current, *found, changes);
		}
		instance = std::move(next);
		++changed;
	}
	if (!changed) {
		return 0;
	}
	// Check all preserved instance overrides and references before touching the live objects.
	DOCUMENT::Validate(combined);
	(void)ReadSceneObjectDescriptors(combined);
	(void)DOCUMENT::Compact(combined, edit->after);
	EditorRender::GlobalState.mCommandHistory.addCommand(std::make_unique<Command>(
		"Reload Prefab Instances", [edit](auto& scene) { CommitReload(scene, *edit, false); },
		[edit](auto& scene) { CommitReload(scene, *edit, true); }));
	return changed;
}
void ApplyRootOverrides(int id) {
	using namespace SCENE_SYSTEM;
	auto& manager = Manager();
	if (!manager.hasCurrentScene() || !manager.isAuthoring() || manager.isEditingLocked()) {
		throw std::runtime_error("Apply prefab overrides in Edit mode when scene operations are idle");
	}
	StopTimelinePreview();
	auto& scene = manager.getCurrentScene();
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
	if (timelinePreviewActive && timelinePreviewActive()) {
		ImGui::TextDisabled("Stop Timeline Preview to edit prefab overrides.");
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
