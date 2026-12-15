#include "sceneStreaming.h"
#include "coreModule/ecs/componentCatalog.h"
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/surfaceComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "sceneLoadingContext.h"
#include "sceneStreamingConfig.h"
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include "worldPosition.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>

namespace IKIGAI::SCENE_SYSTEM {
namespace {
	using Key = std::pair<int, int>;
	using Json = nlohmann::json;
	using Snapshot = std::map<Key, Json>;

	template <class Work> void measure(bool enabled, double& last, double& peak, Work&& work) {
		if (!enabled) {
			work();
			return;
		}
		using Clock = std::chrono::steady_clock;
		const auto start = Clock::now();
		work();
		last = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
		peak = std::max(peak, last);
	}

	SURFACE::Settings terrainSettings(const StreamingGrid& grid, Key key) {
		SURFACE::Settings surface;
		surface.TilesX = 1;
		surface.TilesZ = 1;
		surface.TileSize = grid.CellSize;
		surface.Resolution = grid.Terrain.Resolution;
		surface.Noise = grid.Terrain.Noise;
		surface.Layers.front().Material = grid.Terrain.Material;
		surface.Layers.front().TextureScale = grid.Terrain.TextureScale;
		surface.SampleOffsetX = (double(key.first) + .5) * grid.CellSize;
		surface.SampleOffsetZ = (double(key.second) + .5) * grid.CellSize;
		// Identical edge tessellation on all cells. Streaming already limits visibility.
		surface.LodDistances = { std::numeric_limits<float>::max() };
		surface.ViewDistance = float(grid.UnloadRadius + 2.) * grid.CellSize * 2;
		surface.SkirtDepth = 0;
		return surface;
	}

	struct SavedCell {
		int X = 0;
		int Z = 0;
		std::string Prefab = {};
		Json Objects = Json::array();
		template <class Context> static constexpr void serde(Context& context, SavedCell& value) {
			serde::serde_struct(context, value)
				.field(&SavedCell::X, "X")
				.field(&SavedCell::Z, "Z")
				.field(&SavedCell::Prefab, "Prefab")
				.field(&SavedCell::Objects, "Objects");
		}
	};

	struct SavedWorld {
		int Version = 1;
		int OriginX = 0;
		int OriginZ = 0;
		float CellSize = 0.f;
		std::vector<SavedCell> Cells = {};
		StreamingTerrain Terrain = {};
		template <class Context> static constexpr void serde(Context& context, SavedWorld& value) {
			serde::serde_struct(context, value)
				.field(&SavedWorld::Version, "Version")
				.field(&SavedWorld::OriginX, "OriginX")
				.field(&SavedWorld::OriginZ, "OriginZ")
				.field(&SavedWorld::CellSize, "CellSize")
				.field(&SavedWorld::Cells, "Cells")
				.field(&SavedWorld::Terrain, "Terrain", serde::attribute::default_ { StreamingTerrain {} });
		}
	};

	enum class Phase { Preparing, Creating, Linking, Resolving, Activating, Complete };
	struct Pending {
		Key key = {};
		std::shared_ptr<SceneLoadState> state = std::make_shared<SceneLoadState>();
		std::vector<SceneObjectDescriptor> descriptors = {};
		std::vector<std::shared_ptr<void>> resources = {};
		COROUTINE::TaskHandle task = {};
		Phase phase = Phase::Preparing;
		std::size_t cursor = 0;
		Scene* target = nullptr;
		std::vector<int> created = {};
		std::optional<SURFACE::Settings> terrain = {};
	};

	void reportError(Key key, const std::string& path, const std::exception& error) {
		const auto message = "Streaming cell (" + std::to_string(key.first) + ", " + std::to_string(key.second) + ") " + path + ": " + error.what();
		if (UTILS::ServiceManager::Check<UTILS::LOGG::Logger>()) {
			LOG_ERROR << message;
		}
		else {
			IKIGAI_COUT(message);
		}
	}

	// A stable parent-first order ensures each child's onStart observes its parent's active flag.
	std::vector<std::size_t> parentOrder(const Json& objects) {
		std::unordered_map<int, std::vector<std::size_t>> children;
		std::vector<std::size_t> order;
		order.reserve(objects.size());
		for (std::size_t i = 0; i < objects.size(); ++i) {
			int parent = objects[i].value("ParentId", -1);
			if (parent > 0) {
				children[parent].push_back(i);
			}
			else {
				order.push_back(i);
			}
		}
		for (std::size_t i = 0; i < order.size(); ++i) {
			auto found = children.find(DOCUMENT::Id(objects[order[i]].at("Id")));
			if (found != children.end()) {
				order.insert(order.end(), found->second.begin(), found->second.end());
			}
		}
		if (order.size() != objects.size()) {
			throw std::runtime_error("Invalid streaming hierarchy");
		}
		return order;
	}

	// No references into the live scene or grid survive I/O.
	COROUTINE::Task<> prepareCell(std::shared_ptr<Pending> pending, MATH::Vector3f displacement, Json objects) {
		auto& state = pending->state;
		state->status = SceneLoadStatus::Running;
		try {
			const bool restoring = !objects.is_null();
			if (!restoring && !state->path.empty()) {
				std::vector<std::string> paths { state->path };
				const auto cache = co_await PreloadPrefabs(std::move(paths), state->control);
				state->control->check();
				Json entry { { "Prefab", state->path }, { "Id", 1 }, { "ParentId", -1 } };
				DOCUMENT::Resolver resolver(Json::array({ entry }));
				objects = resolver.Expand(entry, [&](const std::string& path) { return cache.at(path); }).objects;
			}
			if (!restoring && pending->terrain) {
				const float half = pending->terrain->TileSize * .5f;
				auto transform = std::make_shared<ECS::TransformComponent::Descriptor>();
				transform->Type = ECS::GetType<ECS::TransformComponent>();
				transform->LocalPosition = displacement + MATH::Vector3f { half, 0, half };
				transform->LocalScale = { 1, 1, 1 };
				transform->LocalRotation = { 0, 0, 0 };
				auto surface = std::make_shared<ECS::SurfaceComponent::Descriptor>();
				surface->Type = ECS::GetType<ECS::SurfaceComponent>();
				surface->Surface = std::move(*pending->terrain);
				SceneObjectDescriptor tile;
				tile.Name = "Terrain " + std::to_string(pending->key.first) + ", " + std::to_string(pending->key.second);
				tile.Id = static_cast<int>(ECS::Entity::create().getUniqueId());
				tile.IsActive = true;
				tile.Components.push_back({ typeid(ECS::TransformComponent), transform });
				tile.Components.push_back({ typeid(ECS::SurfaceComponent), surface });
				for (const auto& component : tile.Components) {
					const auto* record = ECS::ComponentCatalog::instance().findByType(component.type);
					if (!record) {
						throw std::runtime_error("Missing component for generated terrain");
					}
					if (record->prepare) {
						co_await record->prepare(*component.value, state, pending->resources);
						state->control->check();
					}
				}
				pending->descriptors.push_back(std::move(tile));
			}
			if (objects.is_null()) {
				objects = Json::array();
			}
			DOCUMENT::Validate(objects, restoring || state->path.empty() ? 0 : 1);
			DOCUMENT::IdMap ids;
			for (const auto& object : objects) {
				ids.emplace(DOCUMENT::Id(object.at("Id")), static_cast<int>(ECS::Entity::create().getUniqueId()));
			}
			for (auto index : parentOrder(objects)) {
				state->control->check();
				auto& object = objects[index];
				DOCUMENT::Remap(object, ids);
				auto descriptor = ReadSceneObjectDescriptor(object);
				for (auto& component : descriptor.Components) {
					if (!restoring && descriptor.ParentId <= 0 && component.type == typeid(ECS::TransformComponent)) {
						using Transform = ECS::TransformComponent::Descriptor;
						auto root = std::make_shared<Transform>(static_cast<const Transform&>(*component.value));
						root->LocalPosition += displacement;
						if (!std::isfinite(root->LocalPosition.x) || !std::isfinite(root->LocalPosition.z)) {
							throw std::runtime_error("Streaming cell position overflow");
						}
						component.value = std::move(root);
					}
					const auto& record = *ECS::ComponentCatalog::instance().findByType(component.type);
					if (record.prepare) {
						co_await record.prepare(*component.value, state, pending->resources);
						state->control->check();
					}
				}
				pending->descriptors.push_back(std::move(descriptor));
				co_await COROUTINE::YieldIfBudgetExceeded();
			}
			state->status = SceneLoadStatus::Completed;
		} catch (const RESOURCES::ResourceLoadCancelled&) {
			state->status = SceneLoadStatus::Cancelled;
		} catch (const std::exception& error) {
			state->status = SceneLoadStatus::Failed;
			state->error = error.what();
		}
	}
}

struct SceneStreaming::Impl {
	StreamingGrid grid = {};
	std::map<Key, std::size_t> index = {};
	std::map<Key, std::vector<int>> loaded = {};
	std::unordered_map<int, std::weak_ptr<ECS::Object>> members = {};
	std::set<Key> failed = {};
	std::set<Key> unsaved = {};
	std::shared_ptr<Pending> pending = {};
	std::map<int, std::weak_ptr<ECS::Object>> sources = {};
	std::vector<Key> centers = {};
	std::vector<Key> settled = {};
	Snapshot snapshots = {};
	StreamingProfile profile = {};
	std::optional<Key> unloading = {};
	std::vector<int> retiring = {};

	std::string prefab(Key key) const {
		const auto found = index.find(key);
		return found == index.end() ? std::string {} : grid.Cells.at(found->second).Prefab;
	}
	Json snapshot(const Scene& scene, const std::vector<int>& ids) const {
		Json objects = Json::array();
		DOCUMENT::IdMap local;
		for (const int id : ids) {
			if (auto member = members.at(id).lock(); member && scene.getObjectIndex(*member) && member->isAlive()) {
				local.emplace(id, static_cast<int>(objects.size() + 1));
				objects.push_back(WriteSceneObject(*member));
			}
		}
		for (auto& object : objects) {
			DOCUMENT::Remap(object, local);
		}
		DOCUMENT::Validate(objects);
		return objects;
	}

	std::shared_ptr<ECS::Object> findMember(Scene& scene, int id) const {
		auto object = members.at(id).lock();
		if (!object || !scene.getObjectIndex(*object) || !object->isAlive()) {
			throw std::runtime_error("Cell changed during activation");
		}
		return object;
	}

	// Each step handles one object. Never retain a span into the scene across frames.
	void advance(Scene& scene) {
		auto& work = *pending;
		if (work.phase == Phase::Preparing) {
			work.target = &scene;
			work.created.reserve(work.descriptors.size());
			std::unordered_set<int> reserved;
			for (const auto& descriptor : work.descriptors) {
				reserved.insert(descriptor.Id);
			}
			for (const auto& object : scene.getObjects()) {
				if (reserved.contains(object->getIDInt())) {
					throw std::runtime_error("Streamed entity ID is already in use");
				}
			}
			work.phase = work.descriptors.empty() ? Phase::Complete : Phase::Creating;
		}
		using Clock = std::chrono::steady_clock;
		const auto deadline = Clock::now() + std::chrono::duration<double, std::milli>(grid.ActivationBudgetMs);
		for (int step = 0; step < grid.ActivationBatch && work.phase != Phase::Complete; ++step) {
			const auto& descriptor = work.descriptors.at(work.cursor);
			const auto next = [&](Phase phase) {
				if (++work.cursor == work.descriptors.size()) {
					work.phase = phase;
					work.cursor = 0;
				}
			};
			switch (work.phase) {
			case Phase::Creating: {
				auto object = scene.createDeferredObject(descriptor);
				work.created.push_back(descriptor.Id);
				members.emplace(descriptor.Id, object);
				object->setRuntimeHidden(true);
				object->setVisible(descriptor.IsVisible);
				for (const auto& component : descriptor.Components) {
					AddSceneComponent(*object, component);
				}
				next(Phase::Linking);
				break;
			}
			case Phase::Linking: {
				if (descriptor.ParentId > 0) {
					findMember(scene, descriptor.Id)->setParent(findMember(scene, descriptor.ParentId));
				}
				next(Phase::Resolving);
				break;
			}
			case Phase::Resolving: {
				auto object = findMember(scene, descriptor.Id);
				scene.postLoadObject(*object);
				if (auto foliage = object->getComponent<ECS::FoliageComponent>()) {
					foliage->bind(scene);
				}
				next(Phase::Activating);
				break;
			}
			case Phase::Activating: {
				auto object = findMember(scene, descriptor.Id);
				object->setRuntimeHidden(false);
				object->setPendingActive(descriptor.IsActive);
				object->activateLoaded();
				next(Phase::Complete);
				break;
			}
			default:
				throw std::logic_error("Unexpected streaming activation phase");
			}
			if (Clock::now() >= deadline) {
				break;
			}
		}
	}
};

SceneStreaming::SceneStreaming(std::unique_ptr<Impl> impl)
	: mImpl(std::move(impl)) { }
SceneStreaming::~SceneStreaming() = default;

void SceneStreaming::validate(const Json& document, const Json& expandedObjects) {
	(void)read(document, expandedObjects);
}

std::unique_ptr<SceneStreaming> SceneStreaming::read(const Json& document, const Json& objects) {
	auto field = document.find("Streaming");
	if (field == document.end()) {
		return {};
	}
	auto impl = std::make_unique<Impl>();
	auto& grid = impl->grid;
	grid = DATA::readDescriptor<StreamingGrid>(*field);
	if (!std::isfinite(grid.CellSize) || grid.CellSize <= 0 || grid.LoadRadius < 0 || grid.LoadRadius > 64 || grid.UnloadRadius < grid.LoadRadius
		|| (!grid.Terrain.Enabled && grid.Cells.empty())) {
		throw std::runtime_error("Streaming requires positive CellSize, LoadRadius in [0,64], UnloadRadius >= LoadRadius and Cells or Terrain");
	}
	if (grid.UnloadBatch < 0) {
		throw std::runtime_error("UnloadBatch cannot be negative");
	}
	if (grid.Terrain.Enabled) {
		terrainSettings(grid, {}).validate();
	}
	if (grid.ActivationBatch <= 0 || !std::isfinite(grid.ActivationBudgetMs) || grid.ActivationBudgetMs <= 0) {
		throw std::runtime_error("ActivationBatch and ActivationBudgetMs must be positive");
	}
	const auto addSource = [&](int id) {
		if (id < 0 || (id && std::ranges::none_of(objects, [&](const auto& object) { return object.at("Id") == id; }))) {
			throw std::runtime_error("Streaming source is missing from the persistent scene");
		}
		if (!impl->sources.try_emplace(id).second) {
			throw std::runtime_error("Duplicate streaming source");
		}
	};
	addSource(grid.SourceId);
	for (int id : grid.AdditionalSourceIds) {
		addSource(id);
	}
	for (std::size_t i = 0; i < grid.Cells.size(); ++i) {
		auto& cell = grid.Cells[i];
		cell.Prefab = DOCUMENT::Path(cell.Prefab);
		(void)WorldPosition { cell.X, cell.Z, {} }.inScene(grid);
		if (!impl->index.emplace(Key { cell.X, cell.Z }, i).second) {
			throw std::runtime_error("Duplicate streaming cell at " + std::to_string(cell.X) + ", " + std::to_string(cell.Z));
		}
	}
	return std::unique_ptr<SceneStreaming>(new SceneStreaming(std::move(impl)));
}

void SceneStreaming::write(Json& document) const {
	for (const auto& [sourceId, source] : mImpl->sources) {
		if (sourceId != 0 && std::ranges::none_of(document.at("Objects"), [&](const auto& entry) { return DOCUMENT::OwnsId(entry, sourceId); })) {
			throw std::runtime_error("Cannot save a scene without its streaming source. Select a persistent object or the main camera.");
		}
	}
	document["Streaming"] = serde::serialize<Json>(mImpl->grid);
	if (mImpl->grid.Cells.empty()) {
		document["Streaming"]["Cells"] = Json::array();
	}
	if (mImpl->grid.AdditionalSourceIds.empty()) {
		document["Streaming"].erase("AdditionalSourceIds");
	}
}

const StreamingGrid& SceneStreaming::configuration() const {
	return mImpl->grid;
}
const StreamingProfile& SceneStreaming::profile() const {
	return mImpl->profile;
}
bool SceneStreaming::owns(const ECS::Object& object) const {
	auto found = mImpl->members.find(object.getIDInt());
	return found != mImpl->members.end() && found->second.lock().get() == &object;
}
std::size_t SceneStreaming::loadedCellCount() const {
	return mImpl->loaded.size();
}
bool SceneStreaming::loading() const {
	return bool(mImpl->pending) || mImpl->unloading.has_value();
}
CellStatus SceneStreaming::status(int x, int z) const {
	Key key { x, z };
	if (mImpl->unloading == key) {
		return CellStatus::Unloading;
	}
	if (mImpl->loaded.contains(key)) {
		return CellStatus::Loaded;
	}
	if (mImpl->failed.contains(key)) {
		return CellStatus::Failed;
	}
	if (mImpl->pending && mImpl->pending->key == key) {
		return mImpl->pending->phase == Phase::Preparing ? CellStatus::Preparing : CellStatus::Activating;
	}
	return CellStatus::Unloaded;
}
void SceneStreaming::removeMembers(Scene& scene, const std::vector<int>& ids) {
	std::unordered_set<int> live;
	for (int id : ids) {
		auto it = mImpl->members.find(id);
		if (it != mImpl->members.end()) {
			if (auto object = it->second.lock(); object && scene.getObjectIndex(*object)) {
				live.insert(id);
			}
		}
	}
	if (!live.empty()) {
		scene.removeObjects(live);
	}
	for (int id : ids) {
		mImpl->members.erase(id);
	}
}

void SceneStreaming::advanceUnload(Scene& scene) {
	auto& runtime = *mImpl;
	auto& ids = runtime.retiring;
	auto& profile = runtime.profile;
	measure(runtime.grid.Profile, profile.LastUnloadMs, profile.PeakUnloadMs, [&] {
		// Descriptors are in parent-first order. Remove children before detaching their parents.
		const auto limit = static_cast<std::size_t>(runtime.grid.UnloadBatch);
		if (limit && ids.size() > limit) {
			const auto begin = ids.end() - static_cast<std::ptrdiff_t>(limit);
			const std::vector<int> batch(begin, ids.end());
			removeMembers(scene, batch);
			ids.erase(begin, ids.end());
			return;
		}
		removeMembers(scene, ids);
		ids.clear();
		runtime.unloading.reset();
		if (runtime.grid.Profile) {
			++profile.UnloadedCells;
		}
	});
}

void SceneStreaming::cancelPending() {
	if (auto pending = std::exchange(mImpl->pending, {})) {
		pending->state->cancel();
		pending->task.cancel();
		if (pending->target) {
			removeMembers(*pending->target, pending->created);
		}
	}
}

void SceneStreaming::clear(Scene& scene) {
	cancelPending();
	if (mImpl->unloading) {
		removeMembers(scene, mImpl->retiring);
		mImpl->retiring.clear();
		mImpl->unloading.reset();
	}
	for (const auto& [key, ids] : mImpl->loaded) {
		removeMembers(scene, ids);
	}
	mImpl->loaded.clear();
	mImpl->failed.clear();
	mImpl->unsaved.clear();
	mImpl->settled.clear();
}

void SceneStreaming::configure(SceneManager& manager, const StreamingGrid* grid) {
	if (manager.isEditingLocked() || !manager.hasCurrentScene()) {
		throw std::logic_error("Scene is not ready to configure streaming");
	}
	auto& scene = manager.getCurrentScene();
	std::unique_ptr<SceneStreaming> next;
	if (grid) {
		next = read(Json { { "Streaming", serde::serialize<Json>(*grid) } }, scene.serializeObjects(false));
	}
	auto& old = scene.mStreaming;
	if (old) {
		// Keep snapshots only when their coordinates and prefab still describe the same authored cell.
		if (next && next->mImpl->grid.KeepState && old->mImpl->grid.KeepState && grid->CellSize == old->mImpl->grid.CellSize
			&& grid->OriginX == old->mImpl->grid.OriginX && grid->OriginZ == old->mImpl->grid.OriginZ
			&& serde::serialize<Json>(grid->Terrain) == serde::serialize<Json>(old->mImpl->grid.Terrain)) {
			const auto compatible = [&](Key key) { return old->mImpl->prefab(key) == next->mImpl->prefab(key); };
			for (const auto& [key, ids] : old->mImpl->loaded) {
				if (compatible(key)) {
					next->mImpl->snapshots.emplace(key, old->mImpl->snapshot(scene, ids));
				}
			}
			for (const auto& [key, objects] : old->mImpl->snapshots) {
				if (compatible(key)) {
					next->mImpl->snapshots.emplace(key, objects);
				}
			}
		}
		old->clear(scene);
	}
	old = std::move(next);
}

Json SceneStreaming::captureState(const Scene& scene) const {
	const auto& grid = mImpl->grid;
	if (scene.streaming() != this || !grid.KeepState) {
		throw std::logic_error("Enable KeepState on the current scene before capturing cells");
	}
	SavedWorld save { 1, grid.OriginX, grid.OriginZ, grid.CellSize, {}, grid.Terrain };
	for (const auto& [key, objects] : mImpl->snapshots) {
		if (!mImpl->loaded.contains(key)) {
			save.Cells.push_back({ key.first, key.second, mImpl->prefab(key), objects });
		}
	}
	for (const auto& [key, ids] : mImpl->loaded) {
		save.Cells.push_back({ key.first, key.second, mImpl->prefab(key), mImpl->snapshot(scene, ids) });
	}
	auto document = serde::serialize<Json>(save);
	if (save.Cells.empty()) {
		document["Cells"] = Json::array();
	}
	return document;
}

void SceneStreaming::restoreState(SceneManager& manager, const Json& state) {
	if (manager.isEditingLocked() || !manager.hasCurrentScene()) {
		throw std::logic_error("Scene is not ready for restoring cells");
	}
	auto& scene = manager.getCurrentScene();
	auto& streaming = scene.mStreaming;
	if (!streaming || !streaming->mImpl->grid.KeepState) {
		throw std::logic_error("Enable KeepState before restoring cells");
	}
	auto& runtime = *streaming->mImpl;
	auto save = DATA::readDescriptor<SavedWorld>(state);
	if (save.Version != 1 || save.OriginX != runtime.grid.OriginX || save.OriginZ != runtime.grid.OriginZ || save.CellSize != runtime.grid.CellSize
		|| !state.at("Cells").is_array() || serde::serialize<Json>(save.Terrain) != serde::serialize<Json>(runtime.grid.Terrain)) {
		throw std::runtime_error("Incompatible streaming save");
	}
	Snapshot restored;
	for (auto& cell : save.Cells) {
		const Key key { cell.X, cell.Z };
		if ((!runtime.grid.Terrain.Enabled && !runtime.index.contains(key)) || runtime.prefab(key) != cell.Prefab || restored.contains(key)) {
			throw std::runtime_error("Missing, changed or duplicated cell in streaming save");
		}
		DOCUMENT::Validate(cell.Objects);
		(void)ReadSceneObjectDescriptors(cell.Objects);
		restored.emplace(key, std::move(cell.Objects));
	}
	streaming->clear(scene);
	runtime.snapshots = std::move(restored);
}

void SceneStreaming::update(Scene& scene) {
	auto& runtime = *mImpl;
	const auto& grid = runtime.grid;
	auto& profile = runtime.profile;
	if (runtime.unloading) {
		advanceUnload(scene);
		return;
	}
	auto& centers = runtime.centers;
	centers.clear();
	for (auto& [id, handle] : runtime.sources) {
		const ECS::TransformComponent* source = nullptr;
		if (id) {
			auto object = handle.lock();
			if (!object || !scene.getObjectIndex(*object) || object->getIDInt() != id) {
				object = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
				handle = object;
			}
			if (object && !owns(*object)) {
				source = object->tryGetTransform();
			}
		}
		else if (auto camera = scene.findMainCamera()) {
			if (!owns(camera->obj.get())) {
				source = camera->obj->tryGetTransform();
			}
		}
		if (!source) {
			continue;
		}
		try {
			const auto position = WorldPosition::fromScene(source->getWorldPosition(), grid);
			centers.emplace_back(position.cellX, position.cellZ);
		} catch (const std::out_of_range&) {
			continue;
		} catch (const std::invalid_argument&) {
			continue;
		}
	}
	if (centers.empty()) {
		cancelPending();
		return;
	}
	if (runtime.settled == centers) {
		return;
	}
	runtime.settled.clear();
	const auto outside = [&](Key key, int radius) {
		return std::ranges::none_of(centers, [&](Key center) {
			return std::abs(std::int64_t(center.first) - key.first) <= radius && std::abs(std::int64_t(center.second) - key.second) <= radius;
		});
	};
	if (runtime.pending && outside(runtime.pending->key, grid.LoadRadius)) {
		cancelPending();
	}
	std::erase_if(runtime.failed, [&](Key key) { return outside(key, grid.LoadRadius); });

	for (auto it = runtime.loaded.begin(); it != runtime.loaded.end(); ++it) {
		if (!outside(it->first, grid.UnloadRadius)) {
			continue;
		}
		if (grid.KeepState) {
			try {
				measure(grid.Profile, profile.LastSnapshotMs, profile.PeakSnapshotMs,
					[&] { runtime.snapshots.insert_or_assign(it->first, runtime.snapshot(scene, it->second)); });
			} catch (const std::exception& error) {
				// Retain a cell with unsavable references instead of silently discarding changes.
				if (runtime.unsaved.insert(it->first).second) {
					reportError(it->first, runtime.prefab(it->first), error);
				}
				continue;
			}
		}
		runtime.unsaved.erase(it->first);
		runtime.unloading = it->first;
		runtime.retiring = std::move(it->second);
		runtime.loaded.erase(it);
		advanceUnload(scene);
		return;
	}

	if (auto pending = runtime.pending) {
		if (!pending->task.done()) {
			return;
		}
		try {
			pending->task.rethrowIfFailed();
			if (pending->state->status == SceneLoadStatus::Failed) {
				throw std::runtime_error(pending->state->error);
			}
			if (pending->state->status != SceneLoadStatus::Completed) {
				cancelPending();
				return;
			}
			measure(grid.Profile, profile.LastActivationMs, profile.PeakActivationMs, [&] { runtime.advance(scene); });
			if (pending->phase == Phase::Complete) {
				if (grid.Profile) {
					++profile.ActivatedCells;
				}
				runtime.loaded.emplace(pending->key, std::move(pending->created));
				runtime.snapshots.erase(pending->key);
				runtime.pending.reset();
			}
		} catch (const std::exception& error) {
			cancelPending();
			runtime.failed.insert(pending->key);
			reportError(pending->key, pending->state->path, error);
		}
		return;
	}

	std::optional<Key> nearest;
	int best = std::numeric_limits<int>::max();
	for (const auto& center : centers) {
		const std::int64_t x = center.first;
		const std::int64_t z = center.second;
		for (int dx = -grid.LoadRadius; dx <= grid.LoadRadius; ++dx) {
			for (int dz = -grid.LoadRadius; dz <= grid.LoadRadius; ++dz) {
				const int distance = dx * dx + dz * dz;
				if (distance >= best || !std::in_range<int>(x + dx) || !std::in_range<int>(z + dz)) {
					continue;
				}
				const Key key { static_cast<int>(x + dx), static_cast<int>(z + dz) };
				if ((grid.Terrain.Enabled || runtime.index.contains(key)) && !runtime.loaded.contains(key) && !runtime.failed.contains(key)) {
					nearest = key;
					best = distance;
				}
			}
		}
	}
	if (nearest) {
		auto pending = std::make_shared<Pending>();
		pending->key = *nearest;
		pending->state->path = runtime.prefab(*nearest);
		const auto saved = runtime.snapshots.find(pending->key);
		if (grid.Terrain.Enabled && saved == runtime.snapshots.end()) {
			pending->terrain = terrainSettings(grid, *nearest);
		}
		const auto displacement = WorldPosition { nearest->first, nearest->second, {} }.inScene(grid);
		pending->task = scene.coroutines().start(
			prepareCell(pending, displacement, saved == runtime.snapshots.end() ? Json {} : saved->second), "Streaming: " + pending->state->path);
		runtime.pending = std::move(pending);
	}
	else if (runtime.unsaved.empty()) {
		runtime.settled = centers;
	}
}
}
