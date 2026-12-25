#include "editorApi.h"
#include "coreModule/ecs/componentCatalog.h"
#include "coreModule/ecs/components/pointLight.h"
#include "coreModule/ecs/components/transform.h"
#include "ecsModule/world.h"
#include "sceneModule/sceneManager.h"
#include "sceneModule/sceneStreaming.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <list>
#include <random>
#include <thread>
#include <unordered_map>

namespace IKIGAI::EDITOR {
namespace {
	using Scene = SCENE_SYSTEM::Scene;
	using Object = ECS::Object;
	using ComponentKey = std::variant<ECS::ComponentHandle<ECS::PointLight>, ECS::ComponentHandle<ECS::TransformComponent>>;
	enum class Field { Intensity, Color, Position, Scale, Rotation };
	struct Binding {
		Field field;
		std::type_index component;
		PropertyInfo info;
	};
	const std::array bindings { Binding { Field::Intensity, typeid(ECS::PointLight), { "Intensity", FieldType::Float, "scalar" } },
		Binding { Field::Color, typeid(ECS::PointLight), { "Color", FieldType::Vector3, "rgb" } },
		Binding { Field::Position, typeid(ECS::TransformComponent), { "LocalPosition", FieldType::Vector3, "scene" } },
		Binding { Field::Scale, typeid(ECS::TransformComponent), { "LocalScale", FieldType::Vector3, "ratio" } },
		Binding { Field::Rotation, typeid(ECS::TransformComponent), { "LocalRotation", FieldType::Vector3, "degrees" } } };
	struct PropertyRef {
		ComponentKey component {};
		std::string token {};
	};
	struct ObjectRef {
		std::weak_ptr<Object> target {};
		ECS::EntityHandle entity {};
		int id = 0;
		std::string token {};
		std::unordered_map<Field, PropertyRef> properties {};
	};
	struct Cursor {
		std::string token {};
		std::optional<int> parent {};
		std::string filter {};
		std::uint64_t history = 0;
		std::uint64_t hierarchy = 0;
		std::size_t offset = 0;
	};
	std::string instanceId() {
		std::random_device source;
		std::string result = std::to_string(source());
		for (int i = 1; i < 4; ++i) {
			result += "-" + std::to_string(source());
		}
		return result;
	}
	EditorMode currentMode(const SCENE_SYSTEM::SceneManager& manager) {
		if (manager.getTransitionState() == SCENE_SYSTEM::SceneTransitionState::Failed) {
			return EditorMode::Failed;
		}
		if (manager.isEditingLocked()) {
			return EditorMode::Loading;
		}
		if (manager.isPlaying()) {
			return manager.isPlayPaused() ? EditorMode::Paused : EditorMode::Playing;
		}
		return manager.hasCurrentScene() ? EditorMode::Editing : EditorMode::NoScene;
	}
	ObjectRow row(const Object& object, const std::string& token) {
		const auto& name = object.getName();
		std::size_t length = std::min<std::size_t>(256, name.size());
		while (length && length < name.size() && (static_cast<unsigned char>(name[length]) & 0xc0) == 0x80) {
			--length;
		}
		return { token, object.getIDInt(), object.getParentId(), name.substr(0, length), length != name.size(), object.getIsSelfActive(),
			object.getIsSelfVisible() };
	}
	std::array<float, 3> vectorValue(const MATH::Vector3f& v) {
		return { v.x, v.y, v.z };
	}
}

struct EditorApi::Session {
	SCENE_SYSTEM::SceneManager& manager;
	const std::thread::id owner = std::this_thread::get_id();
	const std::string instance = instanceId();
	EVENT::EventListener loaded {};
	EVENT::EventListener unloaded {};
	std::weak_ptr<void> lifetime {};
	bool invalidated = true;
	EditorMode mode = EditorMode::NoScene;
	std::string sceneRef {};
	std::uint64_t epoch = 0;
	std::uint64_t serial = 0;
	std::list<ObjectRef> objects {};
	std::unordered_map<int, std::list<ObjectRef>::iterator> byId {};
	std::unordered_map<std::string, std::list<ObjectRef>::iterator> byToken {};
	std::deque<Cursor> cursors {};

	explicit Session(SCENE_SYSTEM::SceneManager& scenes)
		: manager(scenes) {
		loaded = manager.sceneLoadEvent.add([this] { invalidated = true; });
		unloaded = manager.sceneUnloadEvent.add([this] { invalidated = true; });
	}
	~Session() {
		manager.sceneLoadEvent.removeListener(loaded);
		manager.sceneUnloadEvent.removeListener(unloaded);
	}
	void update() {
		const auto next = currentMode(manager);
		const auto world = next == EditorMode::Editing ? manager.getCurrentScene().lifetime : std::shared_ptr<void> {};
		if (!invalidated && mode == next && lifetime.lock() == world) {
			return;
		}
		mode = next;
		lifetime = world;
		invalidated = false;
		++epoch;
		sceneRef = world ? instance + "-" + std::to_string(epoch) : std::string {};
		byId.clear();
		byToken.clear();
		objects.clear();
		cursors.clear();
	}

	std::string token(char kind) {
		return sceneRef + kind + std::to_string(++serial);
	}
	void evict(std::list<ObjectRef>::iterator victim) {
		byToken.erase(victim->token);
		byId.erase(victim->id);
		objects.erase(victim);
	}
	const std::string& remember(Scene& scene, const std::shared_ptr<Object>& object) {
		const int id = object->getIDInt();
		const auto entity = scene.getWorld().getComponentManager()->getEntityHandle(object->getID());
		if (auto existing = byId.find(id); existing != byId.end()) {
			auto slot = existing->second;
			if (slot->target.lock() == object && slot->entity == entity) {
				objects.splice(objects.end(), objects, slot);
				return slot->token;
			}
			evict(slot);
		}
		if (objects.size() >= 4096) {
			evict(objects.begin());
		}
		objects.push_back({ object, entity, id, token('o'), {} });
		const auto slot = std::prev(objects.end());
		byId.emplace(id, slot);
		byToken.emplace(slot->token, slot);
		return slot->token;
	}
	std::shared_ptr<Object> resolve(Scene& scene, const std::string& key) {
		auto found = byToken.find(key);
		if (found == byToken.end()) {
			return {};
		}
		auto slot = found->second;
		auto object = slot->target.lock();
		if (!object || !object->isAlive() || !scene.getObjectIndex(*object)
			|| scene.getWorld().getComponentManager()->resolveEntity(slot->entity) != object->getID()) {
			evict(slot);
			return {};
		}
		objects.splice(objects.end(), objects, slot);
		return object;
	}

	using SnapshotResult = UTILS::Result<EditorSnapshot, EditorError>;
	SnapshotResult selection(Scene& scene, std::span<const int> ids) {
		SelectionSnapshot result;
		if (ids.size() > 100) {
			result.truncated = true;
			ids = ids.last(100);
		}
		if (!ids.empty()) {
			// The selection contains editor-owned IDs. Match existing objects without constructing entities from numbers.
			std::unordered_map<int, std::shared_ptr<Object>> selected;
			for (int id : ids) {
				selected.emplace(id, nullptr);
			}
			for (const auto& object : scene.getObjects()) {
				if (!object || !object->isAlive()) {
					continue;
				}
				auto found = selected.find(object->getIDInt());
				if (found != selected.end()) {
					found->second = object;
				}
			}
			for (int id : ids) {
				if (const auto& object = selected.at(id)) {
					result.objects.push_back(remember(scene, object));
				}
			}
		}
		return UTILS::Ok(EditorSnapshot { std::move(result) });
	}

	SnapshotResult list(Scene& scene, const ListObjects& query, std::uint64_t history) {
		if (!query.limit || query.limit > 100 || query.nameContains.size() > 256 || query.parentId.value_or(-1) < -1) {
			return UTILS::Err(EditorError::InvalidArgument);
		}
		const auto hierarchy = scene.hierarchyRevision();
		std::size_t index = 0;
		if (!query.cursor.empty()) {
			const auto found = std::find_if(cursors.begin(), cursors.end(), [&](const auto& entry) { return entry.token == query.cursor; });
			if (found == cursors.end() || found->history != history || found->hierarchy != hierarchy || found->parent != query.parentId
				|| found->filter != query.nameContains) {
				return UTILS::Err(EditorError::StaleCursor);
			}
			index = found->offset;
		}
		ObjectPage page;
		const auto all = scene.getObjects();
		const auto end = std::min(all.size(), index + 512);
		while (index < end && page.objects.size() < query.limit) {
			const auto& object = all[index++];
			if (!object || !object->isAlive() || (query.parentId && object->getParentId() != *query.parentId)
				|| object->getName().find(query.nameContains) == std::string::npos) {
				continue;
			}
			page.objects.push_back(row(*object, remember(scene, object)));
		}
		if (index < all.size()) {
			page.nextCursor = token('c');
			if (cursors.size() >= 128) {
				cursors.pop_front();
			}
			cursors.push_back({ page.nextCursor, query.parentId, query.nameContains, history, hierarchy, index });
		}
		return UTILS::Ok(EditorSnapshot { std::move(page) });
	}
	SnapshotResult detail(Scene& scene, const GetSceneObject& query) {
		auto object = resolve(scene, query.objectRef);
		if (!object) {
			return UTILS::Err(EditorError::StaleRef);
		}
		ObjectSnapshot result;
		result.object = row(*object, query.objectRef);
		result.active = object->getIsActive();
		result.visible = object->getIsVisible();
		result.prefabMember = scene.prefabFor(object->getIDInt()) != nullptr;
		result.prefabRoot = scene.isPrefabRoot(object->getIDInt());
		result.streamed = scene.streaming() && scene.streaming()->owns(*object);
		for (const auto& [type, component] : object->getComponents()) {
			if (const auto* record = ECS::ComponentCatalog::instance().findByType(type); component && record) {
				result.components.push_back(record->name);
			}
		}
		std::sort(result.components.begin(), result.components.end());
		return UTILS::Ok(EditorSnapshot { std::move(result) });
	}
	SnapshotResult component(Scene& scene, const DescribeComponent& query, const GetProperty* read) {
		const auto& catalog = ECS::ComponentCatalog::instance();
		const auto* record = catalog.findByName(query.component);
		if (!record || record->name != query.component) {
			return UTILS::Err(EditorError::UnknownComponent);
		}
		ComponentSchema schema { record->name, {} };
		for (const auto& binding : bindings) {
			if (binding.component != record->type) {
				continue;
			}
			if (!read) {
				schema.properties.push_back(binding.info);
			}
			else if (binding.info.name == read->property) {
				return property(scene, *read, binding.field);
			}
		}
		if (read) {
			return UTILS::Err(EditorError::UnknownProperty);
		}
		return UTILS::Ok(EditorSnapshot { std::move(schema) });
	}
	SnapshotResult property(Scene& scene, const GetProperty& query, Field field) {
		auto object = resolve(scene, query.objectRef);
		if (!object) {
			return UTILS::Err(EditorError::StaleRef);
		}
		const auto& components = *scene.getWorld().getComponentManager();
		ComponentKey key;
		PropertySnapshot result;
		if (field == Field::Intensity || field == Field::Color) {
			const auto handle = components.getComponentHandle<ECS::PointLight>(object->getID());
			const auto* light = components.resolveComponent(handle);
			if (!light) {
				return UTILS::Err(EditorError::MissingComponent);
			}
			key = handle;
			if (field == Field::Intensity) {
				result.value = light->getIntensity();
			}
			else {
				result.value = vectorValue(light->getColor());
			}
		}
		else {
			const auto handle = components.getComponentHandle<ECS::TransformComponent>(object->getID());
			const auto* transform = components.resolveComponent(handle);
			if (!transform) {
				return UTILS::Err(EditorError::MissingComponent);
			}
			key = handle;
			if (field == Field::Position) {
				result.value = vectorValue(transform->getLocalPosition());
			}
			else if (field == Field::Scale) {
				result.value = vectorValue(transform->getLocalScale());
			}
			else {
				result.value = vectorValue(transform->getLocalRotationDeg());
			}
		}
		const auto finite = std::visit(
			[](const auto& value) {
				if constexpr (std::is_same_v<std::decay_t<decltype(value)>, float>) {
					return std::isfinite(value);
				}
				else {
					return std::all_of(value.begin(), value.end(), [](float v) { return std::isfinite(v); });
				}
			},
			result.value);
		if (!finite) {
			return UTILS::Err(EditorError::InvalidArgument);
		}
		auto& ref = byToken.at(query.objectRef)->properties[field];
		if (ref.token.empty() || ref.component != key) {
			ref = { key, token('p') };
		}
		result.propertyRef = ref.token;
		return UTILS::Ok(EditorSnapshot { std::move(result) });
	}
};

EditorApi::EditorApi(SCENE_SYSTEM::SceneManager& manager)
	: mSession(std::make_unique<Session>(manager)) { }
EditorApi::~EditorApi() = default;
void EditorApi::beginFrame() {
	if (mSession->owner == std::this_thread::get_id()) {
		mSession->update();
	}
}
EditorResult EditorApi::query(const EditorQuery& request, const EditorFrameState& frame) {
	auto& session = *mSession;
	if (session.owner != std::this_thread::get_id()) {
		return UTILS::Err(EditorError::Internal);
	}
	session.update();
	auto* scene = session.mode == EditorMode::Editing ? &session.manager.getCurrentScene() : nullptr;
	const bool transient = frame.transient || (scene && scene->streaming() && scene->streaming()->loading());
	EditorReply reply { session.sceneRef, frame.historyRevision, transient, {} };
	if (std::holds_alternative<GetStatus>(request)) {
		std::string path = scene ? session.manager.getCurrentSceneSourcePath() : std::string {};
		// SceneManager stores normalized virtual paths rooted at the asset mount.
		if (path.starts_with('/')) {
			path.erase(0, 1);
		}
		if (path.size() > 512 || path.find_first_of(":\\") != std::string::npos || path.starts_with('/')) {
			path.clear();
		}
		reply.snapshot = EditorStatus { session.instance, session.sceneRef, path, session.mode, frame.historyRevision, frame.dirty, transient };
		return UTILS::Ok(std::move(reply));
	}
	if (!scene) {
		return UTILS::Err(session.mode == EditorMode::NoScene ? EditorError::NoScene : EditorError::SceneBusy);
	}
	const auto result = std::visit(
		[&](const auto& query) -> Session::SnapshotResult {
			using T = std::decay_t<decltype(query)>;
			if constexpr (!std::is_same_v<T, GetStatus>) {
				if (query.sceneRef != session.sceneRef) {
					return UTILS::Err(EditorError::SceneChanged);
				}
				if constexpr (std::is_same_v<T, GetSelection>) {
					return session.selection(*scene, frame.selection);
				}
				if constexpr (std::is_same_v<T, ListObjects>) {
					return session.list(*scene, query, frame.historyRevision);
				}
				if constexpr (std::is_same_v<T, GetSceneObject>) {
					return session.detail(*scene, query);
				}
				if constexpr (std::is_same_v<T, DescribeComponent>) {
					return session.component(*scene, query, nullptr);
				}
				if constexpr (std::is_same_v<T, GetProperty>) {
					return session.component(*scene, { query.sceneRef, query.component }, &query);
				}
			}
			return UTILS::Err(EditorError::InvalidArgument);
		},
		request);
	if (result.isErr()) {
		return UTILS::Err(result.unwrapErr());
	}
	reply.snapshot = result.unwrap();
	return UTILS::Ok(std::move(reply));
}
}
