#include "coreModule/ecs/componentCatalog.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/jsonInheritance.h"
#include "resourceModule/jsonLoader.h"
#include "sceneLoadingContext.h"
#include "sceneObjectDescriptor.h"
#include "sceneStreaming.h"
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/serviceManager.h"
#include "utilsModule/time/loadTimer.h"
#include <iterator>
#include <unordered_map>
#include <unordered_set>

using namespace IKIGAI;
using namespace IKIGAI::SCENE_SYSTEM;
using namespace IKIGAI::COROUTINE;
using namespace IKIGAI::RESOURCES;

Task<PrefabCache> SCENE_SYSTEM::PreloadPrefabs(std::vector<std::string> pending, std::shared_ptr<ResourceLoadControl> control) {
	PrefabCache cache;
	auto& files = ServiceManager::Get<FileSystem>();
	while (!pending.empty()) {
		control->check();
		auto path = std::move(pending.back());
		pending.pop_back();
		if (cache.contains(path)) {
			continue;
		}
		try {
			// Resolve the parent chain asynchronously before discovering nested
			// references. A patch can add or remove a nested prefab.
			std::vector<std::pair<std::string, nlohmann::json>> patches;
			std::unordered_set<std::string> active;
			auto current = path;
			nlohmann::json asset;
			while (true) {
				if (!active.insert(current).second) {
					throw std::runtime_error("Cycle in ##parent at " + current);
				}
				if (active.size() > 64) {
					throw std::runtime_error("##parent inheritance exceeds 64 active files");
				}
				auto file = files.getFile(current, FileMode::READ);
				if (!file || !file->isValid()) {
					throw std::runtime_error("Prefab not found: " + current);
				}
				auto bytes = co_await file->readAllTask(control);
				control->check();
				asset = nlohmann::json::parse(bytes, nullptr, true, true);
				if (!asset.contains(UTILS::PARENT_KEY)) {
					break;
				}
				const auto parent = serde::deserialize<std::string>(asset.at(UTILS::PARENT_KEY));
				if (parent.empty()) {
					if (asset.contains(UTILS::PATCH_KEY)) {
						throw std::runtime_error("Patch requires a nonempty parent");
					}
					asset.erase(UTILS::PARENT_KEY);
					break;
				}
				current = FileSystem::normalizePath(parent);
				patches.emplace_back(current, std::move(asset.at(UTILS::PATCH_KEY)));
				co_await YieldIfBudgetExceeded();
				control->check();
			}
			for (auto it = patches.rbegin(); it != patches.rend(); ++it) {
				asset = UTILS::JsonDetail::ApplyInheritedJson(asset, it->second, it->first);
			}
			auto dependencies = DOCUMENT::PrefabPaths(asset.at("Objects"));
			pending.insert(pending.end(), std::make_move_iterator(dependencies.begin()), std::make_move_iterator(dependencies.end()));
			cache.emplace(std::move(path), std::move(asset));
		} catch (const std::exception& error) {
			throw std::runtime_error(path + ": " + error.what());
		}
		co_await YieldIfBudgetExceeded();
	}
	co_return cache;
}

namespace {
const ECS::ComponentCatalog::Record& ComponentRecord(const SceneComponentDescriptor& component) {
	return *ECS::ComponentCatalog::instance().findByType(component.type);
}
}

SceneLoadHandle SceneManager::loadFromFileAsync(std::string path) {
	auto state = std::make_shared<SceneLoadState>();
	state->path = std::move(path);
	if (mPrefabLoad && !mPrefabLoad->done()) {
		mPrefabLoad->cancel();
	}
	if (mActiveLoad && !mActiveLoad->done()) {
		mActiveLoad->cancel();
	}
	if (mQueuedLoad) {
		mQueuedLoad->cancel();
		mQueuedLoad->status = SceneLoadStatus::Cancelled;
	}
	mQueuedLoad = state;
	startQueuedLoad();
	return SceneLoadHandle(state);
}

void SceneManager::startQueuedLoad() {
	if (!mQueuedLoad || isPrefabLoading() || (mTransitionTask && !mTransitionTask.done())) {
		return;
	}
	mActiveLoad = std::exchange(mQueuedLoad, {});
	if (mActiveLoad->control->cancelled) {
		mActiveLoad->status = SceneLoadStatus::Cancelled;
		return;
	}
	mTransitionState = SceneTransitionState::ShowingLoadingScene;
	mLoadingFramePresented = false;
	mTransitionTask = ServiceManager::Get<Scheduler>().start(transition(mActiveLoad), "Scene: " + mActiveLoad->path);
}

Scene* SceneManager::getPresentedScene() const {
	if (isTransitioning()) {
		return mLoadingCache ? mLoadingCache->scene.get() : nullptr;
	}
	return m_currentScene.get();
}
void SceneManager::updateLoadingScene(std::chrono::duration<double> dt) {
	if (isTransitioning() && mLoadingCache) {
		mLoadingCache->scene->update(dt);
		mLoadingCache->scene->lateUpdate(dt);
	}
}

Task<> SceneManager::clearScene(Scene& scene) {
	scene.cancelTasks();
	scene.isSceneReady = false;
	// Break owning parent->child edges before popping objects, so destroying a
	// root does not recursively delete an entire hierarchy in a single step.
	for (auto& object : scene.getObjects()) {
		object->detachFromParent();
		co_await YieldIfBudgetExceeded();
	}
	while (!scene.getObjects().empty()) {
		scene.removeLastObject();
		co_await YieldIfBudgetExceeded();
	}
}

Task<> SceneManager::buildScene(LoadContext& context, std::shared_ptr<SceneLoadState> state, bool lightweight) {
	UTILS::LoadTimer timing("scene-build", mProfileLoading, state->path);
	state->phase = "Reading";
	auto file = ServiceManager::Get<FileSystem>().getFile(state->path, FileMode::READ);
	if (!file || !file->isValid()) {
		throw std::runtime_error("Scene file not found: " + state->path);
	}
	auto bytes = co_await file->readAllTask(state->control);
	state->control->check();
	auto json = nlohmann::json::parse(bytes);
	const auto pipeline = DOCUMENT::ReadRenderPipeline(json);
	auto simulation = makeSimulation(&json);
	const auto& entries = json.at("Objects");
	state->phase = "Reading prefab dependencies";
	const auto prefabCache = co_await PreloadPrefabs(DOCUMENT::PrefabPaths(entries), state->control);
	state->phase = "Expanding prefabs";
	DOCUMENT::Resolver resolver(entries);
	DOCUMENT::Expanded expanded;
	auto readPrefab = [&](const std::string& path) -> nlohmann::json { return prefabCache.at(path); };
	for (auto entry : entries) {
		state->control->check();
		auto part = resolver.Expand(std::move(entry), readPrefab);
		for (auto& object : part.objects) {
			expanded.objects.push_back(std::move(object));
			co_await YieldIfBudgetExceeded();
		}
		for (auto& instance : part.instances) {
			expanded.instances.push_back(std::move(instance));
		}
	}
	DOCUMENT::Validate(expanded.objects);
	auto streaming = SceneStreaming::read(json, expanded.objects);
	if (lightweight && streaming) {
		throw std::runtime_error("Loading screens cannot stream world cells");
	}
	state->phase = "Preparing descriptors";
	std::unordered_map<int, std::size_t> ids;
	for (auto& value : expanded.objects) {
		state->control->check();
		auto descriptor = ReadSceneObjectDescriptor(value);
		if (descriptor.Id <= 0 || !ids.emplace(descriptor.Id, context.descriptors.size()).second) {
			throw std::runtime_error("Invalid or duplicate entity ID in scene");
		}
		bool transform = false;
		for (const auto& component : descriptor.Components) {
			const auto& record = ComponentRecord(component);
			transform |= record.name == "TransformComponent";
			if (lightweight && !record.lightweight) {
				throw std::runtime_error("Loading scene supports only camera and lightweight GUI components");
			}
		}
		if (!transform) {
			throw std::runtime_error("Scene object has no TransformComponent");
		}
		context.descriptors.push_back(std::move(descriptor));
		co_await YieldIfBudgetExceeded();
	}
	// Iterative linear validation: no recursion on deep parent chains.
	std::vector<unsigned char> colors(context.descriptors.size());
	for (std::size_t start = 0; start < context.descriptors.size(); ++start) {
		std::vector<std::size_t> chain;
		auto index = start;
		while (colors[index] != 2) {
			if (colors[index] == 1) {
				throw std::runtime_error("Scene parent cycle");
			}
			colors[index] = 1;
			chain.push_back(index);
			const auto parent = context.descriptors[index].ParentId;
			if (parent <= 0) {
				break;
			}
			const auto it = ids.find(parent);
			if (it == ids.end()) {
				throw std::runtime_error("Scene references a missing parent");
			}
			index = it->second;
			co_await YieldIfBudgetExceeded();
		}
		for (auto item : chain) {
			colors[item] = 2;
		}
		state->control->check();
		co_await YieldIfBudgetExceeded();
	}
	state->phase = "Loading resources";
	state->progress = .1;
	for (std::size_t i = 0; i < context.descriptors.size(); ++i) {
		for (const auto& component : context.descriptors[i].Components) {
			state->control->check();
			const auto& record = ComponentRecord(component);
			if (record.prepare) {
				co_await record.prepare(*component.value, state, context.resources);
			}
		}
		state->progress = .1 + .4 * double(i + 1) / std::max<std::size_t>(1, context.descriptors.size());
		co_await YieldIfBudgetExceeded();
	}
	if (!lightweight) {
		mTransitionState = SceneTransitionState::Unloading;
		state->phase = "Unloading old scene";
		if (m_currentScene) {
			co_await clearScene(*m_currentScene);
			m_currentScene.reset();
			m_currentSceneSourcePath.clear();
			sceneUnloadEvent.run();
		}
		mTransitionState = SceneTransitionState::Loading;
	}
	state->control->check();
	state->phase = "Creating objects";
	context.scene = std::make_unique<Scene>(context.world.get(), std::move(simulation));
	context.scene->mAuthoring = !lightweight && isAuthoring();
	context.scene->renderPipelineAsset = pipeline;
	context.scene->mStreaming = std::move(streaming);
	for (const auto& descriptor : context.descriptors) {
		state->control->check();
		context.scene->createDeferredObject(descriptor);
		co_await YieldIfBudgetExceeded();
	}
	auto objects = context.scene->getObjects();
	for (std::size_t i = 0; i < context.descriptors.size(); ++i) {
		for (const auto& component : context.descriptors[i].Components) {
			state->control->check();
			AddSceneComponent(*objects[i], component);
			co_await YieldIfBudgetExceeded();
		}
		state->progress = .5 + .25 * double(i + 1) / std::max<std::size_t>(1, objects.size());
	}
	state->phase = "Resolving references";
	for (std::size_t i = 0; i < objects.size(); ++i) {
		state->control->check();
		if (auto parent = context.descriptors[i].ParentId; parent > 0) {
			objects[i]->setParent(objects[ids.at(parent)]);
		}
		co_await YieldIfBudgetExceeded();
	}
	state->phase = "Finalizing";
	for (const auto& object : objects) {
		state->control->check();
		context.scene->postLoadObject(*object);
		co_await YieldIfBudgetExceeded();
	}

	for (const auto& object : objects) {
		if (auto foliage = object->getComponent<ECS::FoliageComponent>()) {
			foliage->bind(*context.scene);
			co_await YieldIfBudgetExceeded();
		}
	}
	context.scene->prefabInstances = std::move(expanded.instances);
	for (std::size_t i = 0; i < objects.size(); ++i) {
		objects[i]->setPendingActive(context.descriptors[i].IsActive);
	}
	context.scene->isSceneReady = true;
	state->progress = .9;
}

Task<> SceneManager::transition(std::shared_ptr<SceneLoadState> state) {
	UTILS::LoadTimer timing("scene-transition", mProfileLoading, state->path);
	state->status = SceneLoadStatus::Running;
	bool cancelled = false;
	bool committed = false;
	try {
		while (!mLoadingFramePresented) {
			state->control->check();
			co_await NextFrame();
		}
		state->control->check();
		mTransitionState = SceneTransitionState::Preparing;
		mBuild = std::make_unique<LoadContext>();
		co_await buildScene(*mBuild, state, false);
		state->control->check();
		mTransitionState = SceneTransitionState::Activating;
		state->phase = "Activating";
		m_currentScene = std::move(mBuild->scene);
		committed = true;
		auto objects = m_currentScene->getObjects();
		for (std::size_t i = 0; i < objects.size(); ++i) {
			objects[i]->setPendingActive(mBuild->descriptors[i].IsActive);
			co_await YieldIfBudgetExceeded();
		}
		for (std::size_t i = 0; i < objects.size(); ++i) {
			state->control->check();
			objects[i]->activateLoaded();
			co_await YieldIfBudgetExceeded();
		}
		while (!mBuild->resources.empty()) {
			mBuild->resources.pop_back();
			co_await YieldIfBudgetExceeded();
		}
		while (!mBuild->descriptors.empty()) {
			mBuild->descriptors.pop_back();
			co_await YieldIfBudgetExceeded();
		}
		state->control->check();
		m_currentSceneSourcePath = state->path;
		mTransitionState = SceneTransitionState::HidingLoadingScene;
		if (mLoadingCache) {
			mLoadingCache->scene->cancelTasks();
		}
		co_await NextFrame();
		state->control->check();
	} catch (const ResourceLoadCancelled&) {
		cancelled = true;
	} catch (const std::exception& error) {
		state->error = error.what();
	} catch (...) {
		state->error = "Unknown scene loading error";
	}
	if (cancelled || !state->error.empty()) {
		mTransitionState = SceneTransitionState::CleaningUp;
		state->phase = "Cleaning up";
		if (mBuild && mBuild->scene) {
			co_await clearScene(*mBuild->scene);
		}
		if (committed && m_currentScene) {
			co_await clearScene(*m_currentScene);
			m_currentScene.reset();
			m_currentSceneSourcePath.clear();
		}
		if (mBuild) {
			while (!mBuild->resources.empty()) {
				mBuild->resources.pop_back();
				co_await YieldIfBudgetExceeded();
			}
			while (!mBuild->descriptors.empty()) {
				mBuild->descriptors.pop_back();
				co_await YieldIfBudgetExceeded();
			}
		}
		mBuild.reset();
		state->status = cancelled ? SceneLoadStatus::Cancelled : SceneLoadStatus::Failed;
		mTransitionState = m_currentScene ? SceneTransitionState::Idle : SceneTransitionState::Failed;
		if (m_currentScene && mLoadingCache) {
			mLoadingCache->scene->cancelTasks();
		}
		if (!state->error.empty()) {
			if (mProfileLoading) {
				IKIGAI_COUT("Scene loading failed: " << state->path << ": " << state->error);
			}
			else {
				LOG_ERROR << "Scene loading failed: " << state->path << ": " << state->error;
			}
		}
	}
	else {
		mBuild.reset();
		state->status = SceneLoadStatus::Completed;
		state->progress = 1.0;
		state->phase = "Completed";
		mTransitionState = SceneTransitionState::Idle;
		if (mProfileLoading) {
			IKIGAI_COUT("Scene loaded: " << state->path << "; objects=" << m_currentScene->getObjects().size());
		}
		sceneLoadEvent.run();
		surrentSceneSourcePathChangedEvent.run(m_currentSceneSourcePath);
	}
}

SceneLoadHandle SceneManager::prepareLoadingScene(std::string path) {
	if (mCacheTask && !mCacheTask.done()) {
		throw std::logic_error("Loading scene preparation is already running");
	}
	auto state = std::make_shared<SceneLoadState>();
	state->path = std::move(path);
	mCacheLoad = state;
	if (state->path.empty()) {
		mLoadingCache.reset();
		state->status = SceneLoadStatus::Completed;
		state->progress = 1;
		return SceneLoadHandle(state);
	}
	mCacheTask = ServiceManager::Get<Scheduler>().start(cacheLoadingScene(state), "Prepare loading scene");
	return SceneLoadHandle(state);
}

void SceneManager::setLoadingSceneBatchExecutor(ECS::SystemBatchExecutor executor) {
	mLoadingSceneBatchExecutor = std::move(executor);
}

Task<> SceneManager::cacheLoadingScene(std::shared_ptr<SceneLoadState> state) {
	state->status = SceneLoadStatus::Running;
	bool cancelled = false;
	try {
		mCacheBuild = std::make_unique<LoadContext>();
		mCacheBuild->world = std::make_unique<ECS::World>(ECS::ArchetypeLayout::PerColumn, mLoadingSceneBatchExecutor);
		ECS::ComponentCatalog::instance().applyStorage(*mCacheBuild->world);
		if (mLoadingSceneWarmup) {
			co_await mLoadingSceneWarmup(state, mCacheBuild->resources);
		}
		co_await buildScene(*mCacheBuild, state, true);
		for (std::size_t i = 0; i < mCacheBuild->descriptors.size(); ++i) {
			mCacheBuild->scene->getObjects()[i]->setPendingActive(mCacheBuild->descriptors[i].IsActive);
		}
		for (std::size_t i = 0; i < mCacheBuild->descriptors.size(); ++i) {
			state->control->check();
			mCacheBuild->scene->getObjects()[i]->activateLoaded();
			co_await YieldIfBudgetExceeded();
		}
	} catch (const ResourceLoadCancelled&) {
		cancelled = true;
	} catch (const std::exception& error) {
		state->error = error.what();
	} catch (...) {
		state->error = "Unknown loading scene preparation error";
	}
	if (cancelled || !state->error.empty()) {
		if (mCacheBuild && mCacheBuild->scene) {
			co_await clearScene(*mCacheBuild->scene);
		}
		mCacheBuild.reset();
		state->status = cancelled ? SceneLoadStatus::Cancelled : SceneLoadStatus::Failed;
	}
	else {
		auto cache = std::make_unique<LoadingSceneCache>();
		cache->world = std::move(mCacheBuild->world);
		cache->scene = std::move(mCacheBuild->scene);
		cache->resources = std::move(mCacheBuild->resources);
		mLoadingCache = std::move(cache);
		mCacheBuild.reset();
		state->status = SceneLoadStatus::Completed;
		state->progress = 1;
		state->phase = "Completed";
	}
}

void SceneManager::shutdownLoading() {
	if (mPrefabLoad && !mPrefabLoad->done()) {
		mPrefabLoad->cancel();
		mPrefabLoad->status = SceneLoadStatus::Cancelled;
	}
	mPrefabTask.cancel();
	if (mActiveLoad && !mActiveLoad->done()) {
		mActiveLoad->cancel();
		mActiveLoad->status = SceneLoadStatus::Cancelled;
	}
	if (mQueuedLoad) {
		mQueuedLoad->cancel();
		mQueuedLoad->status = SceneLoadStatus::Cancelled;
		mQueuedLoad.reset();
	}
	if (mCacheLoad && !mCacheLoad->done()) {
		mCacheLoad->cancel();
		mCacheLoad->status = SceneLoadStatus::Cancelled;
	}
	mTransitionTask.cancel();
	mCacheTask.cancel();
	mBuild.reset();
	mCacheBuild.reset();
	mLoadingCache.reset();
	mTransitionState = SceneTransitionState::Idle;
}

SceneLoadHandle SceneManager::instantiatePrefabAsync(std::string path, int parentId) {
	if (isEditingLocked() || !m_currentScene) {
		throw std::logic_error("Another scene operation is running");
	}
	auto state = std::make_shared<SceneLoadState>();
	state->path = DOCUMENT::Path(std::move(path));
	mPrefabLoad = state;
	mPrefabTask = ServiceManager::Get<Scheduler>().start(instantiatePrefab(state, parentId), "Instantiate: " + state->path);
	return SceneLoadHandle(state);
}

Task<> SceneManager::instantiatePrefab(std::shared_ptr<SceneLoadState> state, int parentId) {
	state->status = SceneLoadStatus::Running;
	std::vector<std::shared_ptr<void>> resources;
	auto* target = m_currentScene.get();
	std::size_t firstObject = 0, firstInstance = 0;
	bool creating = false;
	bool cancelled = false;
	try {
		// Manual placement validates all live references. A half-built cell may still refer to a future sibling.
		if (target->mStreaming) {
			target->mStreaming->cancelPending();
		}
		if (parentId > 0) {
			auto parent = target->findObjectByID(ECS::Entity(ECS::Entity::ID(parentId)));
			if (!parent) {
				throw std::runtime_error("Instance parent not found");
			}
			if (target->streaming() && target->streaming()->owns(*parent)) {
				throw std::runtime_error("A persistent prefab cannot be parented to a streamed object");
			}
			if (target->prefabFor(parentId)) {
				throw std::runtime_error("Unpack prefab before adding a child");
			}
		}
		state->phase = "Reading prefab dependencies";
		std::vector<std::string> paths { state->path };
		const auto prefabCache = co_await PreloadPrefabs(std::move(paths), state->control);
		state->control->check();
		auto entries = target->serializeObjects();
		int root = 0;
		do {
			root = static_cast<int>(ECS::Entity::create().getUniqueId());
		} while (root <= 0 || target->findObjectByID(ECS::Entity(ECS::Entity::ID(root))));
		nlohmann::json entry { { "Prefab", state->path }, { "Id", root }, { "ParentId", parentId } };
		entries.push_back(entry);
		auto readPrefab = [&](const std::string& path) -> nlohmann::json { return prefabCache.at(path); };
		DOCUMENT::Resolver resolver(entries);
		auto expanded = resolver.Expand(entry, readPrefab);
		auto combined = target->serializeObjects();
		for (auto object : expanded.objects) {
			combined.push_back(std::move(object));
		}
		DOCUMENT::Validate(combined);
		state->phase = "Loading prefab resources";
		std::vector<SceneObjectDescriptor> descriptors;
		for (auto value : expanded.objects) {
			state->control->check();
			auto descriptor = ReadSceneObjectDescriptor(value);
			for (const auto& component : descriptor.Components) {
				const auto& record = ComponentRecord(component);
				if (record.prepare) {
					co_await record.prepare(*component.value, state, resources);
				}
			}
			descriptors.push_back(std::move(descriptor));
			co_await YieldIfBudgetExceeded();
		}
		state->control->check();
		if (m_currentScene.get() != target) {
			throw std::runtime_error("Scene changed during prefab preparation");
		}
		state->phase = "Creating prefab objects";
		// Only the new inactive shells are visible to the world during the
		// budgeted commit; simulation and editor mutations are paused.
		auto latest = target->serializeObjects();
		for (auto value : expanded.objects) {
			latest.push_back(std::move(value));
		}
		DOCUMENT::Validate(latest);
		firstObject = target->getObjects().size();
		firstInstance = target->prefabInstances.size();
		creating = true;
		for (const auto& descriptor : descriptors) {
			state->control->check();
			target->createDeferredObject(descriptor);
			co_await YieldIfBudgetExceeded();
		}
		for (std::size_t i = 0; i < descriptors.size(); ++i) {
			auto object = target->getObjects()[firstObject + i];
			for (const auto& component : descriptors[i].Components) {
				state->control->check();
				AddSceneComponent(*object, component);
				co_await YieldIfBudgetExceeded();
			}
		}
		for (std::size_t i = 0; i < descriptors.size(); ++i) {
			state->control->check();
			auto object = target->getObjects()[firstObject + i];
			if (descriptors[i].ParentId > 0) {
				object->setParent(target->findObjectByID(ECS::Entity(ECS::Entity::ID(descriptors[i].ParentId))));
			}
			co_await YieldIfBudgetExceeded();
		}
		// Theme lookup may traverse a parent that appears later in the prefab.
		for (std::size_t i = 0; i < descriptors.size(); ++i) {
			state->control->check();
			target->postLoadObject(*target->getObjects()[firstObject + i]);
			co_await YieldIfBudgetExceeded();
		}
		state->control->check();
		for (std::size_t i = 0; i < descriptors.size(); ++i) {
			target->getObjects()[firstObject + i]->setPendingActive(descriptors[i].IsActive);
		}
		target->prefabInstances.push_back(std::move(expanded.instances.front()));
		for (std::size_t i = 0; i < descriptors.size(); ++i) {
			state->control->check();
			target->getObjects()[firstObject + i]->activateLoaded();
			co_await YieldIfBudgetExceeded();
		}
		state->resultRootId = root;
		state->control->check();
	} catch (const ResourceLoadCancelled&) {
		cancelled = true;
	} catch (const std::exception& e) {
		state->error = state->path + ": " + e.what();
	} catch (...) {
		state->error = "Unknown prefab loading error: " + state->path;
	}
	if (cancelled || !state->error.empty()) {
		state->phase = "Cleaning up prefab";
		if (creating && m_currentScene.get() == target) {
			while (target->getObjects().size() > firstObject) {
				target->removeLastObject();
				co_await YieldIfBudgetExceeded();
			}
			target->prefabInstances.resize(firstInstance);
		}
	}
	while (!resources.empty()) {
		resources.pop_back();
		co_await YieldIfBudgetExceeded();
	}
	state->status = cancelled ? SceneLoadStatus::Cancelled : !state->error.empty() ? SceneLoadStatus::Failed : SceneLoadStatus::Completed;
	state->phase = cancelled ? "Cancelled" : !state->error.empty() ? "Failed" : "Completed";
	if (state->status == SceneLoadStatus::Completed) {
		state->progress = 1.0;
	}
}
