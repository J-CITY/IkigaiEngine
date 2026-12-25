#include "sceneManager.h"
#include "prefabVariant.h"
#include "resourceModule/jsonInheritance.h"
#include "sceneLoadingContext.h"
#include "sceneObjectDescriptor.h"
#include "sceneStreaming.h"

#include "coreModule/ecs/components/surfaceComponent.h"
#include <coreModule/ecs/object.h>
#if USE_PHYSICS_3D
#include "destructionModule/destructionRuntimeSettings.h"
#include "utilsModule/serialization/typedDescriptor.h"
#endif

#include "resourceModule/fileSystem/fileSystem.h"
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/serviceManager.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <unordered_set>

using namespace IKIGAI;
using namespace IKIGAI::SCENE_SYSTEM;

SceneManager::SceneManager(
	const std::string& p_sceneRootFolder, PhysicsFactories physics, bool profileLoading, SceneSimulationFactory simulationFactory)
	: mPhysicsFactories(std::move(physics))
	, mProfileLoading(profileLoading)
	, mSimulationFactory(simulationFactory)
	, m_sceneRootFolder(p_sceneRootFolder) {
	loadEmptyScene();
}

SceneManager::~SceneManager() {
	shutdownLoading();
	stopPlay();
	unloadCurrentScene();
}

std::unique_ptr<SceneSimulation> SceneManager::makeSimulation([[maybe_unused]] const nlohmann::json* document) const {
	auto simulation = mSimulationFactory ? mSimulationFactory(mPhysicsFactories) : nullptr;
#if USE_PHYSICS_3D
	if (simulation && document) {
		simulation->setDestructionSettings(
			DATA::readDescriptor<DESTRUCTION::RuntimeSettings>(document->value("Destruction", nlohmann::json::object())));
	}
#endif
	return simulation;
}

void SceneManager::enableEditing(std::function<void(ECS::World&)> configureWorld) {
	if (!configureWorld || isPlaying() || (m_currentScene && !m_currentScene->getObjects().empty())) {
		throw std::logic_error("Enable editing before loading the first scene");
	}
	mConfigurePlayWorld = std::move(configureWorld);
	if (m_currentScene) {
		m_currentScene->mAuthoring = true;
	}
}

void SceneManager::startPlay() {
	if (!isAuthoring() || !m_currentScene || isEditingLocked() || mQueuedLoad
		|| (m_currentScene->mStreaming && m_currentScene->mStreaming->loading())) {
		throw std::logic_error("Wait for scene and streaming operations before playing");
	}
	// Prepare descriptors before publishing the play world. No scene file is written or re-read.
	const auto document = serializeScene();
	DOCUMENT::Expanded expanded;
	expanded.objects = m_currentScene->serializeObjects(false);
	expanded.instances = m_currentScene->prefabInstances;
	const auto descriptors = ReadSceneObjectDescriptors(expanded.objects);
	auto streaming = SceneStreaming::read(document, expanded.objects);
	auto world = std::make_unique<ECS::World>(ECS::ArchetypeLayout::PerColumn, mLoadingSceneBatchExecutor);
	auto scene = std::make_unique<Scene>(world.get(), makeSimulation(&document));
	scene->mStreaming = std::move(streaming);
	scene->renderPipelineAsset = m_currentScene->renderPipelineAsset;
	mAuthoringPath = m_currentSceneSourcePath;
	m_currentScene->mWorld = &m_currentScene->getWorld();
	mAuthoringScene = std::move(m_currentScene);
	mPlayPaused = false;
	mPlayStepRequested = false;
	mPlayWorld = std::move(world);
	m_currentScene = std::move(scene);
	try {
		RESOURCES::ServiceManager::Set(mPlayWorld.get());
		mConfigurePlayWorld(*mPlayWorld);
		m_currentScene->appendDocument(expanded, descriptors);
		// appendDocument has already activated each object. Run the scene phase only once.
		m_currentScene->isExecute = true;
		m_currentScene->isSceneReady = true;
		if (m_currentScene->simulation()) {
			m_currentScene->runScheduledPhase(ECS::SystemPhase::SceneStart);
		}
		sceneLoadEvent.run();
	} catch (...) {
		stopPlay();
		throw;
	}
}

void SceneManager::stopPlay() {
	if (!isPlaying()) {
		return;
	}
	if (isEditingLocked() && mTransitionState != SceneTransitionState::Failed) {
		throw std::logic_error("Wait for scene operations before stopping");
	}
	// A queued load belongs to the disposable play world, including the frame
	// between completion of a cancelled transition and startQueuedLoad().
	if (mQueuedLoad) {
		mQueuedLoad->cancel();
		mQueuedLoad->status = SceneLoadStatus::Cancelled;
		mQueuedLoad->phase = "Cancelled";
		mQueuedLoad.reset();
	}
	mTransitionState = SceneTransitionState::Idle;
	mPlayPaused = false;
	mPlayStepRequested = false;
	m_currentScene.reset();
	m_currentScene = std::move(mAuthoringScene);
	m_currentSceneSourcePath = std::move(mAuthoringPath);
	RESOURCES::ServiceManager::Set(&m_currentScene->getWorld());
	mPlayWorld.reset();
	sceneUnloadEvent.run();
	sceneLoadEvent.run();
	surrentSceneSourcePathChangedEvent.run(m_currentSceneSourcePath);
}

void SceneManager::setPlayPaused(bool paused) {
	if (isPlaying() && !isEditingLocked() && mPlayPaused != paused) {
		mPlayPaused = paused;
		mPlayStepRequested = false;
	}
}

bool SceneManager::isPlayPaused() const {
	return isPlaying() && mPlayPaused;
}

void SceneManager::requestPlayStep() {
	if (isPlayPaused() && !isEditingLocked()) {
		mPlayStepRequested = true;
	}
}

bool SceneManager::consumePlayStep() {
	return std::exchange(mPlayStepRequested, false) && isPlayPaused() && !isEditingLocked();
}

void SceneManager::update() {
	startQueuedLoad();
	if (m_currentScene && m_currentScene->mStreaming && !isEditingLocked() && !mQueuedLoad) {
		m_currentScene->mStreaming->update(*m_currentScene);
	}
	if (m_delayedLoadCall) {
#ifdef __EMSCRIPTEN__
		std::cout << "[web] SceneManager delayed load" << std::endl;
		std::cout.flush();
#endif
		m_delayedLoadCall();
		m_delayedLoadCall = 0;
#ifdef __EMSCRIPTEN__
		std::cout << "[web] SceneManager delayed load done" << std::endl;
		std::cout.flush();
#endif
	}
}

void SceneManager::loadEmptyScene() {
	unloadCurrentScene();
	m_currentSceneSourcePath.clear();

	m_currentScene = std::make_unique<Scene>(nullptr, makeSimulation());
	m_currentScene->mAuthoring = isAuthoring();

	sceneLoadEvent.run();

	m_currentScene->postLoad();
}

void SceneManager::loadDefaultScene() {
	unloadCurrentScene();

	m_currentScene = std::make_unique<Scene>(nullptr, makeSimulation());
	m_currentScene->mAuthoring = isAuthoring();

	sceneLoadEvent.run();

	if (auto* simulation = m_currentScene->simulation()) {
		simulation->populateDefaultScene(*m_currentScene);
	}

	m_currentScene->postLoad();
}

void SceneManager::loadFromFile(const std::string& sceneFilePath) {
	if (isPrefabLoading() || (mTransitionTask && !mTransitionTask.done())) {
		throw std::logic_error("A scene operation is already running");
	}
	auto& fs = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
	auto read = [&](const std::string& path) {
		auto file = fs.getFile(path);
		if (!file || !file->isValid()) {
			throw std::runtime_error("Scene or prefab file not found: " + path);
		}
		return nlohmann::json::parse(file->readStr());
	};
	const auto document = read(sceneFilePath);
	const auto pipeline = DOCUMENT::ReadRenderPipeline(document);
	auto simulation = makeSimulation(&document);
	auto expanded = DOCUMENT::Expand(document, DOCUMENT::ReadPrefabAsset);
	auto streaming = SceneStreaming::read(document, expanded.objects);
	const auto descriptors = ReadSceneObjectDescriptors(expanded.objects);
	mTransitionState = SceneTransitionState::Idle;
	unloadCurrentScene();
	m_currentScene = std::make_unique<Scene>(nullptr, std::move(simulation));
	m_currentScene->mAuthoring = isAuthoring();
	m_currentScene->renderPipelineAsset = pipeline;
	m_currentScene->mStreaming = std::move(streaming);
	m_currentScene->appendDocument(expanded, descriptors);
	m_currentScene->isSceneReady = true;
	m_currentSceneSourcePath = sceneFilePath;
	sceneLoadEvent.run();
}

void SceneManager::saveToFile() {
	saveToFile(m_currentSceneSourcePath);
}

nlohmann::json SceneManager::serializeScene() const {
	if (!m_currentScene) {
		throw std::runtime_error("No current scene");
	}
	for (const auto& object : m_currentScene->getObjects()) {
		const auto surface = object->getComponent<ECS::SurfaceComponent>();
		if (!surface || surface->isReady()) {
			continue;
		}
		const auto name = "Surface '" + object->getName() + "': ";
		if (surface->isPainting()) {
			throw std::runtime_error(name + "finish or cancel the brush stroke first.");
		}
		if (!surface->updateError().empty()) {
			throw std::runtime_error(name + surface->updateError() + ". Open Surface Brushes to retry or restore the published terrain.");
		}
		throw std::runtime_error(name + "wait for the terrain update to finish.");
	}
	auto objects = m_currentScene->serializeObjects(false);
	const auto& instances = m_currentScene->prefabInstances;
	std::vector<DOCUMENT::Instance> retained;
	if (mSceneSaveFilter) {
		mSceneSaveFilter(*m_currentScene, objects);
		std::unordered_set<int> ids;
		for (const auto& object : objects) {
			ids.insert(DOCUMENT::Id(object.at("Id")));
		}
		for (const auto& instance : instances) {
			if (ids.contains(DOCUMENT::Id(instance.entry.at("Id")))) {
				retained.push_back(instance);
			}
		}
	}
	auto document = DOCUMENT::Compact(objects, mSceneSaveFilter ? retained : instances);
	DOCUMENT::WriteRenderPipeline(document, m_currentScene->renderPipelineAsset);
	if (m_currentScene->mStreaming) {
		m_currentScene->mStreaming->write(document);
	}
#if USE_PHYSICS_3D
	if (const auto* simulation = m_currentScene->simulation()) {
		document["Destruction"] = serde::serialize<nlohmann::json>(simulation->getDestructionSettings());
	}
#endif
	return document;
}

void SceneManager::saveToFile(const std::string& sceneFilePath) {
	if (isPlaying() || isEditingLocked()) {
		throw std::logic_error("Stop playback and wait for scene operations before saving");
	}
	RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().writeTextAtomic(sceneFilePath, serializeScene().dump(2));
}

void SceneManager::createPrefab(int rootId, const std::string& path) {
	if (isEditingLocked() || !m_currentScene) {
		throw std::logic_error("Scene is not ready for prefab export");
	}
	auto& scene = *m_currentScene;
	const auto normalized = DOCUMENT::Path(path);
	auto& fs = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
	if (fs.isFileExist(normalized)) {
		throw std::runtime_error("Prefab already exists: " + normalized);
	}
	auto root = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(rootId)));
	if (!root) {
		throw std::runtime_error("Prefab root not found");
	}
	std::set<int> members;
	std::vector<std::shared_ptr<ECS::Object>> stack { root };
	while (!stack.empty()) {
		auto object = stack.back();
		stack.pop_back();
		if (scene.streaming() && scene.streaming()->owns(*object)) {
			throw std::runtime_error("Cannot export streamed objects with a persistent prefab");
		}
		if (!members.insert(object->getIDInt()).second) {
			throw std::runtime_error("Scene hierarchy cycle");
		}
		for (auto child : object->getChildren()) {
			stack.push_back(child);
		}
	}
	std::vector<DOCUMENT::Instance> nested;
	std::vector<DOCUMENT::Instance> replacement;
	replacement.reserve(scene.prefabInstances.size() + 1);
	for (const auto& instance : scene.prefabInstances) {
		const auto owned = DOCUMENT::OwnedIds(instance.entry);
		if (!std::any_of(owned.begin(), owned.end(), [&](int id) { return members.contains(id); })) {
			replacement.push_back(instance);
			continue;
		}
		if (!std::all_of(owned.begin(), owned.end(), [&](int id) { return members.contains(id); })) {
			throw std::runtime_error("Select the whole prefab instance before exporting");
		}
		nested.push_back(instance);
	}
	const auto sceneObjects = scene.serializeObjects();
	auto compact = DOCUMENT::Compact(sceneObjects, nested);
	auto objects = nlohmann::json::array();
	for (auto& value : compact.at("Objects")) {
		if (members.contains(DOCUMENT::Id(value.at("Id")))) {
			objects.push_back(std::move(value));
		}
	}
	DOCUMENT::IdMap ids;
	// Existing nested v2 instances keep their nested ID maps and override layers.
	const bool variant = objects.size() == 1 && DOCUMENT::IsPrefabRef(objects.front()) && !objects.front().contains("NestedInstances");
	nlohmann::json asset;
	nlohmann::json preview;
	if (variant) {
		const auto& reference = objects.front();
		const auto parentPath = reference.at("Prefab").get<std::string>();
		const auto parent = DOCUMENT::ReadPrefabAsset(parentPath);
		asset = DOCUMENT::MakeVariant(parent, reference);
		preview = UTILS::JsonDetail::ApplyInheritedJson(parent, asset.at("##patch"), parentPath);
		ids = DOCUMENT::ReadMap(reference);
	}
	else {
		asset = DOCUMENT::MakePrefab(objects, rootId, ids);
	}
	nlohmann::json entry { { "Id", rootId }, { "ParentId", root->getParentId() }, { "Prefab", normalized }, { "IdMap", DOCUMENT::WriteMap(ids) } };
	const auto readPrefab = [&](const std::string& path) -> nlohmann::json {
		if (path == normalized) {
			return variant ? preview : asset;
		}
		return DOCUMENT::ReadPrefabAsset(path);
	};
	DOCUMENT::Resolver resolver(nlohmann::json::array({ entry }));
	auto expanded = resolver.Expand(std::move(entry), readPrefab);
	DOCUMENT::Compact(sceneObjects, expanded.instances);
	replacement.push_back(std::move(expanded.instances.front()));
	fs.writeTextAtomic(normalized, asset.dump(2)).get();
	scene.prefabInstances.swap(replacement);
}

void SceneManager::unloadCurrentScene() {
	if (isPrefabLoading() || (mTransitionTask && !mTransitionTask.done())) {
		throw std::logic_error("Cancel the active scene operation before synchronous unload");
	}
	if (m_currentScene) {
		m_currentScene.reset();
		sceneUnloadEvent.run();
	}
}

bool SceneManager::hasCurrentScene() const {
	return m_currentScene != nullptr;
}

Scene& SceneManager::getCurrentScene() {
	return *m_currentScene;
}

std::string SceneManager::getCurrentSceneSourcePath() const {
	return m_currentSceneSourcePath;
}

void SceneManager::setCurrentSceneSourcePath(const std::string& name) {
	m_currentSceneSourcePath = RESOURCES::FileSystem::normalizePath(name.ends_with(".json") ? name : "/scenes/" + name + ".json");
	surrentSceneSourcePathChangedEvent.run(m_currentSceneSourcePath);
}
