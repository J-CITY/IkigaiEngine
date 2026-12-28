#include "core.h"
#include "contentRoot.h"
#include "editorFrontend.h"
#include "environmentModule/environmentQuality.h"
#include "reflectionModule/reflection_macros.h"
#include "utilsModule/time/loadTimer.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/ragdollComponent.h"
#include "resourceModule/destructibleManager.h"
#include "resourceModule/ragdollManager.h"
#endif
#if USE_PHYSICS_2D
#include "coreModule/ecs/components/cloth2dComponent.h"
#include "coreModule/ecs/components/forceField2dComponent.h"
#endif
#include "cameraUiBindings.h"
#include "captureModule/screenshot.h"
#include "coreModule/ecs/componentCatalog.h"
#include "coreModule/ecs/components/particleSystemComponent.h"
#include "coreModule/scripting/scriptEvents.h"
#include "coroutineModule/scheduler.h"
#include "imguiViewsModule/viewHost.h"
#include "resourceModule/particleManager.h"
#include "scriptModule/scriptVfsPath.h"
#include "utilsModule/assertion.h"
#include "utilsModule/log/loggerDefine.h"

#include "resourceModule/fileWatcher.h"
#include "resourceModule/serviceManager.h"
#include "windowModule/window/window.h"
#include "windowModule/windowManager.h"
#include <filesystem>
#include <iostream>
#include <resourceModule/jsonLoader.h>
#include <stdexcept>
#include <utility>
#include <utilsModule/log/logger.h>
#include <vector>

#include "../config.h"
#include "../ecs/systems/audioSystem.h"
#include "../ecs/systems/directionalSpriteAnimationSystem.h"
#include "../ecs/systems/inputSystem.h"
#include "../ecs/systems/propertyAnimationSystem.h"
#include "../ecs/systems/scriptSystem.h"
#include "coreModule/ecs/sceneSimulationHost.h"
#include "coreModule/ecs/systemBatchExecutor.h"
#include "coreModule/gui/components/vectorComponents.h"
#include "guiModule/guiAnimationSystem.h"
#include "guiModule/guiBindingSystem.h"
#include "guiModule/guiFieldSystem.h"
#include "guiModule/guiInputSystem.h"
#include "guiModule/guiLayoutSystem.h"
#include "guiModule/guiWidgetSystem.h"
#include "inputActionStorage.h"
#include "networkModule/networkRuntime.h"
#include "renderModule/backends/interface/textureAssetSource.h"
#include "resourceModule/audioSourceManager.h"
#include "resourceModule/contentPacks.h"
#include "resourceModule/contentService.h"
#include "resourceModule/fileSystem/storage.h"
#include "resourceModule/fontManager.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/modelManager.h"
#include "resourceModule/playerProfile.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/shaderManager.h"
#include "resourceModule/textureManager.h"
#include "sceneResourcePreparation.h"
#include "windowModule/haptics/hapticSystem.h"
#include "windowModule/inputManager/inputActions.h"
#include "windowModule/inputManager/inputManager.h"
#include <audioModule/audioEvents.h>
#include <audioModule/audioManager.h>

#include <renderModule/backends/interface/driverInterface.h>
#include <renderModule/gameRendererInterface.h>
#include <resourceModule/fileSystem/fileSystem.h>
#include <sceneModule/sceneDocument.h>
#include <sceneModule/sceneManager.h>
#include <taskModule/taskSystem.h>

#include "coreModule/ecs/components/batchComponent.h"
#include "coreModule/ecs/components/renderTargetComponent.h"
#include "ecsModule/world.h"
#include "renderModule/backends/driverFactory.h"
#if USE_IMGUI
#include "imgui.h"
#include "renderModule/backends/imgui/imguiBackend.h"
#endif
#include "renderModule/gameRenderer.h"
#include "renderModule/render.h"
#if USE_AI
#include "aiModule/navigation/pathQuery.h"
#include "resourceModule/behaviorTreeManager.h"
#include "resourceModule/blackboardManager.h"
#endif
#include "resourceModule/skeletonAnimationManager.h"
#include "resourceModule/skeletonBlendspaceManager.h"
#include "resourceModule/skeletonManager.h"
#include "resourceModule/skeletonStateGraphManager.h"
#if USE_LUA
#include "coreModule/scripting/scriptInterpreter.h"
#endif
#include "resourceModule/virtualMeshLoader.h"
#include <coreModule/ecs/components/scriptComponent.h>
#include <renderModule/gameRenderer.h>

#if defined(__APPLE__) && defined(USE_SDL) && defined(VULKAN_BACKEND)
#include "renderModule/backends/vk/vulkanLoader.h"
#include <SDL3/SDL_hints.h>
#endif
#ifdef OCULUS
#include <android_native_app_glue.h>
#endif
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

using namespace IKIGAI;
using namespace IKIGAI::CORE;

#if USE_IMGUI
void Core::ImGuiBackendDeleter::operator()(IMGUI::IImGuiBackend* backend) const {
	if (eventListener.valid()) {
		window->sdlEvent.removeListener(eventListener);
	}
	if (IMGUI::Get() == backend) {
		IMGUI::SetActive(nullptr);
	}
	backend->shutdown();
	delete backend;
}
#endif

Core::Core(const PlatformStartup& platform, const std::string& initialScene)
	: nativeInstance(platform.nativeInstance)
	, androidApp(platform.android) {
	UTILS::RegisterGeneratedReflection();
	UTILS::LoadTimer coreTiming("core", Config::PROFILE_LOADING);
	InitContentRoot();
	if (!Config::ROOT.empty()) {
		std::cout << "Content root: " << Config::ROOT << "\n";
	}
	std::cout << "Create Core\n";
	mLogger = std::make_unique<UTILS::LOGG::Logger>();
	UTILS::LOGG::Manager::AddOutput(std::make_shared<UTILS::LOGG::OutputConsole>());
	RESOURCES::ServiceManager::Set<UTILS::LOGG::Logger>(mLogger.get());

	fileSystem = std::make_unique<RESOURCES::FileSystem>();
	RESOURCES::ServiceManager::Set<RESOURCES::FileSystem>(fileSystem.get());
	static const AUDIO::ClipByteSource audioClips {
		[] { return RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().generation(); },
		RESOURCES::FileSystem::normalizePath,
		[](const std::string& path) {
			auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getFile(path);
			return file && file->isValid() ? file->read() : std::vector<std::uint8_t> {};
		},
		[](const std::string& path) -> std::optional<AUDIO::ClipRange> {
			try {
				auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().openRange(path);
				return AUDIO::ClipRange { file->size(), [file](std::uint64_t offset, std::size_t size) { return file->read(offset, size); } };
			} catch (const RESOURCES::RangeFileError& error) {
				if (error.code() == RESOURCES::RangeFileErrorCode::UnsupportedBacking) {
					return std::nullopt;
				}
				throw;
			}
		},
	};
	UTILS::ServiceManager::Set(&audioClips);
	static const RENDER::TextureAssetSource textureAssets { RESOURCES::TextureLoader::ReadImage, RESOURCES::TextureLoader::ReadAtlas };
	UTILS::ServiceManager::Set(&textureAssets);
#ifdef USE_FILE_WATCHER
	RESOURCES::FileWatcher::getInstance()->start();
#endif
	const auto mountLooseAssets = [&] {
		if (Config::ROOT.empty()) {
			std::cerr << "Content root not found (expected assets/engine/ near cwd or executable). "
					  << "Run: python3 utils/sync_assets.py ensure. "
					  << "For Xcode, set scheme Working Directory to mac/build_xcode (with assets symlink).\n";
		}
		if (platform.game.mountContent) {
			RESOURCES::MountEngineAssets(*fileSystem, Config::ROOT, androidApp);
		}
		else {
			RESOURCES::MountLooseAssets(*fileSystem, Config::ROOT, androidApp);
		}
	};
	auto storageRoot = Config::STORAGE_ROOT.empty()
#if defined(OCULUS) && !defined(USE_SDL)
		? std::filesystem::path(androidApp->activity->internalDataPath)
#else
		? RESOURCES::STORAGE::AppDataPath(Config::ORGANIZATION, Config::APPLICATION)
#endif
		: std::filesystem::u8path(Config::STORAGE_ROOT);
	std::shared_ptr<RESOURCES::STORAGE::UserStorage> userStorage;
#ifdef USE_SDL
	if (Config::STORAGE_ROOT.empty()) {
		userStorage = std::make_shared<RESOURCES::STORAGE::UserStorage>(Config::ORGANIZATION, Config::APPLICATION);
	}
	else
#endif
		userStorage = std::make_shared<RESOURCES::STORAGE::UserStorage>(storageRoot);
	playerProfiles = std::make_unique<RESOURCES::PlayerProfileService>(*fileSystem, std::move(userStorage));
	const auto profiles = playerProfiles->list();
	if (std::find(profiles.begin(), profiles.end(), Config::PROFILE_ID) == profiles.end()) {
		playerProfiles->create(Config::PROFILE_ID);
	}
	playerProfiles->select(Config::PROFILE_ID);
	RESOURCES::ServiceManager::Set<RESOURCES::PlayerProfileService>(playerProfiles.get());
	network = std::make_shared<NETWORK::NetworkRuntime>();
	RESOURCES::ServiceManager::Set<NETWORK::NetworkRuntime>(network.get());
	std::string contentPlatform = "linux";
#if defined(__EMSCRIPTEN__)
	contentPlatform = "web";
#elif defined(__ANDROID__)
	contentPlatform = "android";
#elif defined(_WIN32)
	contentPlatform = "windows";
#elif defined(__APPLE__) && TARGET_OS_IPHONE
	contentPlatform = "ios";
#elif defined(__APPLE__)
	contentPlatform = "macos";
#endif
	content = std::make_unique<RESOURCES::ContentService>(*fileSystem, storageRoot / "content", contentPlatform);
	if (!Config::CONTENT_RELEASE.empty()) {
		content->stageLocal(std::filesystem::u8path(Config::CONTENT_RELEASE));
		content->activate(nlohmann::json::parse(RESOURCES::STORAGE::Read(std::filesystem::u8path(Config::CONTENT_RELEASE))));
	}
	else if (!content->restore()) {
		mountLooseAssets();
	}
	if (platform.game.mountContent) {
		platform.game.mountContent(*fileSystem);
	}
	RESOURCES::ServiceManager::Set<RESOURCES::ContentService>(content.get());

	RESOURCES::ModelLoader::SetAssetPaths(Config::USER_ASSETS_PATH, Config::ENGINE_ASSETS_PATH);
	RESOURCES::TextureLoader::SetAssetPaths(Config::USER_ASSETS_PATH, Config::ENGINE_ASSETS_PATH);
	RESOURCES::ShaderLoader::SetAssetPaths(Config::USER_ASSETS_PATH, Config::ENGINE_ASSETS_PATH);
	RESOURCES::MaterialLoader::SetAssetPaths(Config::USER_ASSETS_PATH, Config::ENGINE_ASSETS_PATH);

	auto renderSettings = IKIGAI::UTILS::FromJson<RENDER::RenderSettings>("/Configs/render.json");
	if (renderSettings.isErr()) {
		LOG_ERROR << renderSettings.unwrapErr().text;
		RENDER::DriverInterface::settings = {};
	}
	else {
		RENDER::DriverInterface::settings = renderSettings.unwrap();
	}
	auto& graphics = RENDER::DriverInterface::settings;
	const RENDER::GraphicsProfile* selected = nullptr;
	auto tier = ENVIRONMENT::QualityTier::Custom;
	switch (graphics.qualityProfile) {
	case RENDER::GraphicsQuality::Custom:
		break;
	case RENDER::GraphicsQuality::Low:
		selected = &graphics.lowProfile;
		tier = ENVIRONMENT::QualityTier::Low;
		break;
	case RENDER::GraphicsQuality::Medium:
		selected = &graphics.mediumProfile;
		tier = ENVIRONMENT::QualityTier::Medium;
		break;
	case RENDER::GraphicsQuality::High:
		selected = &graphics.highProfile;
		tier = ENVIRONMENT::QualityTier::High;
		break;
	}
	for (const auto* profile : { &graphics.lowProfile, &graphics.mediumProfile, &graphics.highProfile }) {
		if (!(profile->scale >= .25f && profile->scale <= 1.f)) {
			throw std::invalid_argument("Graphics profile scale must be in [0.25, 1]");
		}
	}
	if (selected) {
		if (!selected->pipeline.empty()) {
			if (!fileSystem->isFileExist(selected->pipeline)) {
				throw std::invalid_argument("Missing profile pipeline: " + selected->pipeline);
			}
			graphics.pipeline = selected->pipeline;
		}
		graphics.upscaler.resolution.scale = selected->scale;
		graphics.upscaler.resolution.dynamic = false;
		graphics.foveation = selected->foveation;
	}
	ENVIRONMENT::setQualityCeiling(tier);
	graphics.defaultPipeline = graphics.pipeline;
	// Resolve scene execution requirements before the driver allocates frame slots.
	// ResolveRenderBackend applies the explicit CLI pipeline override afterwards.
	if (!initialScene.empty()) {
		auto sceneFile = fileSystem->getFile(initialScene);
		if (!sceneFile || !sceneFile->isValid()) {
			throw std::runtime_error("Initial scene file not found: " + initialScene);
		}
		const auto scenePipeline = SCENE_SYSTEM::DOCUMENT::ReadRenderPipeline(nlohmann::json::parse(sceneFile->readStr()));
		if (!scenePipeline.empty()) {
			RENDER::DriverInterface::settings.pipeline = scenePipeline;
		}
	}
	const auto configuredBackend = RENDER::DriverInterface::settings.backend;
	RENDER::ResolveRenderBackend(RENDER::DriverInterface::settings);
	std::cout << "Render executor " << magic_enum::enum_name(graphics.execution) << ", frames in flight " << graphics.framesInFlight << '\n';
	std::cout << "Graphics profile " << magic_enum::enum_name(graphics.qualityProfile) << ", pipeline " << graphics.pipeline << ", requested scale "
			  << graphics.upscaler.resolution.scale << '\n';
	if (configuredBackend != RENDER::DriverInterface::settings.backend) {
		std::cout << "Render backend: " << RENDER::BackendToString(RENDER::DriverInterface::settings.backend)
				  << " (asset config: " << RENDER::BackendToString(configuredBackend) << ")\n";
	}
	else {
		std::cout << "Render backend: " << RENDER::BackendToString(configuredBackend) << "\n";
	}

	WINDOW::WindowSettings windowSettings;
	if (fileSystem->isFileExist("/Configs/window.json")) {
		auto configured = UTILS::FromJson<WINDOW::WindowSettings>("/Configs/window.json");
		if (configured.isErr()) {
			throw std::runtime_error("Window configuration: " + configured.unwrapErr().text);
		}
		windowSettings = configured.unwrap();
	}
	if (Config::WINDOW_WIDTH) {
		windowSettings.size.x = static_cast<unsigned>(*Config::WINDOW_WIDTH);
	}
	if (Config::WINDOW_HEIGHT) {
		windowSettings.size.y = static_cast<unsigned>(*Config::WINDOW_HEIGHT);
	}
	if (Config::WINDOW_FULLSCREEN) {
		windowSettings.isFullscreen = *Config::WINDOW_FULLSCREEN;
	}
	if (Config::WINDOW_TITLE) {
		windowSettings.title = *Config::WINDOW_TITLE;
	}
	if (!windowSettings.size.x || !windowSettings.size.y || windowSettings.size.x > 16384 || windowSettings.size.y > 16384
		|| windowSettings.refreshRate <= 0) {
		throw std::runtime_error("Invalid window dimensions or refresh rate");
	}
	using Backend = RENDER::RenderSettings::Backend;
	switch (RENDER::DriverInterface::settings.backend) {
	case Backend::OPENGL:
		windowSettings.surfaceKind = WINDOW::WindowSurfaceKind::OpenGL;
		break;
	case Backend::VULKAN:
		windowSettings.surfaceKind = WINDOW::WindowSurfaceKind::Vulkan;
#if defined(__APPLE__) && defined(USE_SDL) && defined(VULKAN_BACKEND)
		if (const char* loader = RENDER::FindVulkanLoaderPath()) {
			SDL_SetHint(SDL_HINT_VULKAN_LIBRARY, loader);
		}
#endif
		break;
	case Backend::DIRECTX12:
		windowSettings.surfaceKind = WINDOW::WindowSurfaceKind::Native;
		break;
	case Backend::METAL:
		windowSettings.surfaceKind = WINDOW::WindowSurfaceKind::Metal;
		break;
	}

	windowManager = std::make_unique<WINDOW::WindowManager>();
#ifdef OCULUS
	windowManager->setAndroidApp(platform.android);
	windowSettings.passthrough = graphics.passthrough;
	switch (graphics.foveation) {
	case RENDER::FixedFoveation::Off:
		break;
	case RENDER::FixedFoveation::Low:
		windowSettings.foveation = XR_FOVEATION_LEVEL_LOW_FB;
		break;
	case RENDER::FixedFoveation::Medium:
		windowSettings.foveation = XR_FOVEATION_LEVEL_MEDIUM_FB;
		break;
	case RENDER::FixedFoveation::High:
		windowSettings.foveation = XR_FOVEATION_LEVEL_HIGH_FB;
		break;
	}
#endif
	window = windowManager->createMainWindow(windowSettings);

	std::cout << "Create Window\n";

	modelManager = std::make_unique<RESOURCES::ModelLoader>(Config::PROFILE_LOADING);
	textureManager = std::make_unique<RESOURCES::TextureLoader>();
	particleManager = std::make_unique<RESOURCES::ParticleLoader>();
	shaderManager = std::make_unique<RESOURCES::ShaderLoader>();
	materialManager = std::make_unique<RESOURCES::MaterialLoader>();
	sceneManager = std::make_unique<SCENE_SYSTEM::SceneManager>(
		Config::ENGINE_ASSETS_PATH, SCENE_SYSTEM::PhysicsFactories {}, Config::PROFILE_LOADING, ECS::CreateSceneSimulation);
	inputManager = std::make_unique<INPUT_SYSTEM::InputManager>(*window);
	haptics = std::make_unique<HAPTICS::HapticSystem>(*window);
	inputActions = std::make_unique<INPUT_SYSTEM::InputActions>(*inputManager);
	inputActions->hapticRequested.add(
		[system = haptics.get()](HAPTICS::HapticTarget target, HAPTICS::HapticPulse pulse) { system->play(target, pulse); });
	inputActions->hapticPatternRequested.add(
		[system = haptics.get()](HAPTICS::HapticTarget target, const HAPTICS::HapticPattern& pattern) { system->play(target, pattern); });
	LoadInputActions(*inputActions);
	LoadInputBindingOverrides(*inputActions);
	RESOURCES::ServiceManager::Set<WINDOW::Window>(window.get());

	{
		UTILS::LoadTimer timing("driver", Config::PROFILE_LOADING);
		driver = RENDER::CreateRenderDriver(RENDER::DriverInterface::settings.backend, *window);
	}
	if (!driver) {
		throw std::runtime_error("Failed to create render driver");
	}
#ifdef USE_SDL
	window->beforeModeChangeEvent.add([] {
		if (auto* activeDriver = RENDER::DriverInterface::Get()) {
			activeDriver->prepareWindowModeChange();
		}
	});
#endif

	std::unique_ptr<RENDER::RenderExecutorInterface> executor;
	const auto execution = RENDER::DriverInterface::settings.execution;
	if (execution != RENDER::RenderSettings::Execution::IMMEDIATE) {
		executor = std::make_unique<RENDER::BufferedExecutor>();
	}
	else {
		executor = std::make_unique<RENDER::ImmediateExecutor>();
	}
	render = std::make_unique<RENDER::Renderer>(
		driver.get(), std::move(executor), execution == RENDER::RenderSettings::Execution::THREADED || RENDER::DriverInterface::settings.pipelined());

	std::cout << "Create driver\n";

	audioManager = std::make_unique<AUDIO::AudioManager>();
	audioSourceLoader = std::make_unique<RESOURCES::AudioSourceLoader>();
	taskManger = std::make_shared<TASK::TaskSystem>();
	coroutineScheduler = std::make_unique<COROUTINE::Scheduler>();
	coroutineScheduler->setErrorHandler([](const COROUTINE::TaskHandle& task) {
		try {
			task.rethrowIfFailed();
		} catch (const std::exception& error) {
			LOG_ERROR << "Coroutine '" << task.name() << "' failed: " << error.what();
		} catch (...) {
			LOG_ERROR << "Coroutine '" << task.name() << "' failed with an unknown exception";
		}
	});
	RESOURCES::ServiceManager::Set<COROUTINE::Scheduler>(coroutineScheduler.get());
	eventBroadcaster = std::make_unique<EVENT::EventBroadcaster>();
	const auto batchExecutor = ECS::makeTaskSystemBatchExecutor(taskManger);
	world = std::make_unique<ECS::World>(ECS::ArchetypeLayout::PerColumn, batchExecutor);
	sceneManager->setLoadingSceneBatchExecutor(batchExecutor);
	sceneManager->sceneUnloadEvent.add([] { AUDIO::AudioEvents::instance().clear(); });

#ifndef __EMSCRIPTEN__
	IKIGAI_VERIFY(taskManger->setup(), "Core startup failed to start task executors");
	IKIGAI_VERIFY(taskManger->initialize(), "Core startup failed to initialize task executors");
#endif

	RESOURCES::ServiceManager::Set<ECS::World>(world.get());

	auto sysMgr = world->getSystemManager();
	{
		ECS::ComponentCatalog::instance().applyStorage(*world);
#if USE_PHYSICS_3D
		ECS::CharacterSystem::registerProperties();
#endif
		ECS::RegisterSceneComponentReflection();
	}
	const auto registerWorldSystems = [](ECS::SystemManager* sysMgr) {
#if USE_LUA
		sysMgr->registerSystem<ECS::ScriptSystem>();
#endif
		sysMgr->registerSystem<ECS::GuiBindingSystem>();
		sysMgr->registerSystem<ECS::GuiLayoutSystem>();
		sysMgr->registerSystem<ECS::GuiInputSystem>();
		sysMgr->registerSystem<ECS::GuiWidgetSystem>();
		sysMgr->registerSystem<ECS::GuiFieldSystem>();
		sysMgr->registerSystem<ECS::GuiAnimationSystem>();
		sysMgr->registerSystem<ECS::DirectionalSpriteAnimationSystem>();
		sysMgr->registerSystem<ECS::PropertyAnimationSystem>();
		sysMgr->registerSystem<ECS::InputSystem>();
		ECS::registerAudioSystems(*sysMgr);
	};
	registerWorldSystems(sysMgr);
	if (platform.createEditor) {
		sceneManager->enableEditing([registerWorldSystems, gameSystems = platform.game.registerSystems](ECS::World& playWorld) {
			ECS::ComponentCatalog::instance().applyStorage(playWorld);
			registerWorldSystems(playWorld.getSystemManager());
			if (gameSystems) {
				gameSystems(*playWorld.getSystemManager());
			}
		});
	}

	RESOURCES::ServiceManager::Set<RESOURCES::ModelLoader>(modelManager.get());
	RESOURCES::ServiceManager::Set<RESOURCES::TextureLoader>(textureManager.get());
	RESOURCES::ServiceManager::Set<RESOURCES::ParticleLoader>(particleManager.get());
	RESOURCES::ServiceManager::Set<RESOURCES::ShaderLoader>(shaderManager.get());
	RESOURCES::ServiceManager::Set<RESOURCES::MaterialLoader>(materialManager.get());
	RESOURCES::ServiceManager::Set<INPUT_SYSTEM::InputManager>(inputManager.get());
	RESOURCES::ServiceManager::Set<HAPTICS::HapticSystem>(haptics.get());
	RESOURCES::ServiceManager::Set<INPUT_SYSTEM::InputActions>(inputActions.get());
	RESOURCES::ServiceManager::Set<SCENE_SYSTEM::SceneManager>(sceneManager.get());
	RESOURCES::ServiceManager::Set<AUDIO::AudioManager>(audioManager.get());
	RESOURCES::ServiceManager::Set<RESOURCES::AudioSourceLoader>(audioSourceLoader.get());
#ifndef __EMSCRIPTEN__
	RESOURCES::ServiceManager::Set<TASK::TaskSystem>(taskManger.get());
#endif
	RESOURCES::ServiceManager::Set<EVENT::EventBroadcaster>(eventBroadcaster.get());
	RESOURCES::ServiceManager::Set<RENDER::Renderer>(render.get());
	fontManager = std::make_unique<RESOURCES::FontLoader>();
	RESOURCES::ServiceManager::Set<RESOURCES::FontLoader>(fontManager.get());

	skeletonLoader = std::make_unique<RESOURCES::SkeletonLoader>();
	skeletalStateGraphLoader = std::make_unique<RESOURCES::SkeletonStateGraphLoader>();
#if USE_AI
	behaviorTreeLoader = std::make_unique<RESOURCES::BehaviorTreeLoader>();
	blackboardLoader = std::make_unique<RESOURCES::BlackboardLoader>();
#endif
#if USE_PHYSICS_3D
	ragdollLoader = std::make_unique<RESOURCES::RagdollLoader>();
	RESOURCES::ServiceManager::Set<RESOURCES::RagdollLoader>(ragdollLoader.get());
	destructibleLoader = std::make_unique<RESOURCES::DestructibleLoader>();
	RESOURCES::ServiceManager::Set<RESOURCES::DestructibleLoader>(destructibleLoader.get());
#endif
	skeletonBlendspaceLoader = std::make_unique<RESOURCES::SkeletonBlendspaceLoader>();
	skeletonAnimationLoader = std::make_unique<RESOURCES::SkeletonAnimationLoader>();
	virtualMeshLoader = std::make_unique<VG::VirtualMeshLoader>();
	RESOURCES::ServiceManager::Set<VG::VirtualMeshLoader>(virtualMeshLoader.get());

	RESOURCES::ServiceManager::Set<RESOURCES::SkeletonLoader>(skeletonLoader.get());
	RESOURCES::ServiceManager::Set<RESOURCES::SkeletonStateGraphLoader>(skeletalStateGraphLoader.get());
#if USE_AI
	RESOURCES::ServiceManager::Set<RESOURCES::BehaviorTreeLoader>(behaviorTreeLoader.get());
	RESOURCES::ServiceManager::Set<RESOURCES::BlackboardLoader>(blackboardLoader.get());
	AI::registerDefaultPathQuery();
#endif
	RESOURCES::ServiceManager::Set<RESOURCES::SkeletonBlendspaceLoader>(skeletonBlendspaceLoader.get());
	RESOURCES::ServiceManager::Set<RESOURCES::SkeletonAnimationLoader>(skeletonAnimationLoader.get());
	ConfigureSceneResourcePreparation(*sceneManager);

#if USE_LUA
	// If startup throws, close Lua before the Core members it depends on unwind.
	auto startupInterpreter = std::make_unique<SCRIPTING::ScriptInterpreter>(Config::ROOT + Config::USER_ASSETS_PATH + "scripts/");
#endif
	{
		UTILS::LoadTimer timing("renderer", Config::PROFILE_LOADING);
		auto sceneInput = [manager = sceneManager.get()]() -> RENDER::RenderSceneInput {
			if (manager->isTransitioning() || !manager->hasCurrentScene()) {
				return { manager->getPresentedScene(), true, {} };
			}
			return { &manager->getCurrentScene(), false, manager->getCurrentSceneSourcePath() };
		};
		auto gameRenderer = std::make_unique<RENDER::GameRenderer>(*render, *window, std::move(sceneInput), Config::PROFILE_LOADING);
		RESOURCES::ServiceManager::Set<RENDER::PrimitiveRender>(&gameRenderer->primitives());
		renderer = std::move(gameRenderer);
	}
	IKIGAI_VERIFY(renderer, "Core startup requires an active game renderer");

	std::cout << "Create render\n";
#if USE_IMGUI
	imguiBackend.reset(IMGUI::CreateImGuiBackend(RENDER::DriverInterface::settings.backend).release());
	if (imguiBackend && imguiBackend->init(*window, *driver) && ImGui::GetCurrentContext()) {
		IMGUI::SetActive(imguiBackend.get());
		auto& deleter = imguiBackend.get_deleter();
		deleter.window = window.get();
		deleter.eventListener = window->sdlEvent.add([backend = imguiBackend.get()](const SDL_Event& event) { backend->processEvent(&event); });
		// The editor replaces this provider with its viewport-specific focus rules.
		inputManager->setUiCaptureProvider([] {
			if (!ImGui::GetCurrentContext()) {
				return INPUT_SYSTEM::InputManager::UiCapture {};
			}
			const auto& io = ImGui::GetIO();
			return INPUT_SYSTEM::InputManager::UiCapture { io.WantCaptureKeyboard, io.WantCaptureMouse };
		});
	}
	else {
		imguiBackend.reset();
		LOG_ERROR << "ImGui initialization failed. Editor and debug windows are unavailable.";
	}
#endif

	RESOURCES::ServiceManager::Set<RENDER::GameRendererInterface>(static_cast<RENDER::GameRendererInterface*>(renderer.get()));
#if USE_IMGUI && defined(USE_EDITOR)
	if (imguiBackend && platform.createEditor) {
		editorFrontend = platform.createEditor();
	}
#endif
#if USE_JSON_VIEWS && USE_IMGUI
	if (imguiBackend) {
		UI::ViewHost::ScanExecutor scanViews {};
#if defined(USE_FILE_WATCHER) && !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
		// Core joins the task system before destroying the VFS or the view host.
		scanViews = [tasks = taskManger](std::function<void()> work) { return tasks->dispatch("UI::ScanViews", std::move(work)).accepted(); };
#endif
		// Direct scripts declare their scope by directory, before any VM code is evaluated.
		std::vector<std::string> scriptFolders;
#if USE_LUA || USE_IKIGAI_SCRIPT
		if (editorFrontend) {
			scriptFolders.emplace_back(std::string(SCRIPTING::WindowScriptRoot) + "editor");
		}
#if USE_CHEATS
		scriptFolders.emplace_back(std::string(SCRIPTING::WindowScriptRoot) + "cheats");
#endif
		if (!scriptFolders.empty()) {
			scriptFolders.emplace_back(std::string(SCRIPTING::WindowScriptRoot) + "shared");
		}
#endif
		viewHost = std::make_unique<UI::ViewHost>(
			[&files = *fileSystem, scriptFolders = std::move(scriptFolders)] {
				std::vector<std::string> paths;
				for (auto& entry : files.listLiveDirectory("/ui/windows")) {
					if (!entry.isDirectory && entry.path.ends_with(".json")) {
						paths.push_back(std::move(entry.path));
					}
				}
				for (const auto& folder : scriptFolders) {
					for (auto& entry : files.listLiveDirectory(folder)) {
						if (!entry.isDirectory && UI::ViewStore::isWindowScript(entry.path)) {
							paths.push_back(std::move(entry.path));
						}
					}
				}
				return paths;
			},
			[&files = *fileSystem](const std::string& path) {
				auto file = files.getLiveFile(path);
				if (!file || !file->isValid()) {
					throw std::runtime_error("Cannot read " + path);
				}
				return file->readStr();
			},
			std::move(scanViews));
		viewHost->store.editorAvailable = static_cast<bool>(editorFrontend);
		if (editorFrontend) {
			editorFrontend->registerViews(*viewHost);
			// Restrict the frontend's registrations before installing shared game APIs.
			for (const auto& [name, factory] : viewHost->store.factories) {
				viewHost->store.nativeScopes[name] = UI::ViewScope::Editor;
			}
			for (auto& [name, widget] : viewHost->store.customWidgets) {
				widget.scope = UI::ViewScope::Editor;
			}
		}
		RegisterCameraUiBindings(viewHost->store, *sceneManager, platform.cameraEditing);
#if USE_LUA || USE_IKIGAI_SCRIPT
		SCRIPTING::RegisterScriptUiBindings(viewHost->store, *sceneManager);
#endif
	}
#endif

	sceneManager->getCurrentScene().init();
	std::cout << "Init Core";
#if USE_LUA
	scriptInterpreter = std::move(startupInterpreter);
#endif
	if (platform.game.registerSystems) {
		platform.game.registerSystems(*sysMgr);
	}
}

Core::~Core() {
	if (editorFrontend) {
		editorFrontend->beginShutdown();
	}
	AUDIO::AudioEvents::instance().clear();
#ifdef USE_FILE_WATCHER
	RESOURCES::FileWatcher::getInstance()->stop();
#endif
	RESOURCES::ServiceManager::Remove<RESOURCES::ContentService>();
	RESOURCES::ServiceManager::Remove<NETWORK::NetworkRuntime>();
	network->stop();
	RESOURCES::ServiceManager::Remove<RESOURCES::PlayerProfileService>();
	// Coroutine locals may reference scenes, ECS, loaders and GPU resources.
	if (sceneManager) {
		sceneManager->shutdownLoading();
		sceneManager->stopPlay();
	}
	if (coroutineScheduler) {
		coroutineScheduler->shutdown();
	}
	// Workers may still own loader callbacks and scene preparation data. Join
	// them before render shutdown or destruction of the services they access.
	if (taskManger) {
		taskManger->terminate();
	}
	RESOURCES::ServiceManager::Remove<TASK::TaskSystem>();
	RESOURCES::ServiceManager::Remove<COROUTINE::Scheduler>();
	if (driver) {
		driver->screenshotReadback().reset();
	}
	CAPTURE::ScreenshotService::Get().wait();
	if (render) {
		render->shutdown();
	}
	// FG owns presentation workers. Stop them while the window, UI and all
	// tagged scene resources still exist, before ImGui destroys platform windows.
	if (driver) {
		driver->stopPresentation();
	}
#if USE_JSON_VIEWS && USE_IMGUI
	viewHost.reset();
#endif
#if USE_IMGUI
	inputManager->setUiCaptureProvider(nullptr);
	imguiBackend.reset();
#endif
	// GPU resources and their loader callbacks must be released while both
	// resource managers and the active backend still exist.
	editorFrontend.reset();
#if USE_LUA
	// Drop subscriptions and detach component tables before destroying their scene and ECS.
	scriptInterpreter.reset();
#endif
	if (sceneManager) {
		sceneManager->unloadCurrentScene();
	}
	world.reset();
	RESOURCES::ServiceManager::Remove<HAPTICS::HapticSystem>();
	RESOURCES::ServiceManager::Remove<RENDER::PrimitiveRender>();
	renderer.reset();
	// Font subscriptions consult the VFS during removal; release the loader
	// explicitly before fileSystem's member destructor runs.
	fontManager.reset();
	RESOURCES::ServiceManager::Remove<RESOURCES::FontLoader>();
	RESOURCES::ServiceManager::Remove<RENDER::Renderer>();
	RENDER::DriverInterface::SetActive(nullptr);
}
