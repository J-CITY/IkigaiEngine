#include "app.h"
#ifdef OCULUS
#include "guiModule/guiInputSystem.h"
#ifdef VULKAN_BACKEND
#include "renderModule/backends/vk/driverVk.h"
#else
#include "renderModule/backends/gl/frameBufferGl.h"
#endif
#endif
#include "captureModule/screenshot.h"
#include "cheatModule/cheatRender.h"
#include "coreModule/config.h"
#include "coreModule/ecs/componentTypes.h"
#include "coreModule/ecs/systems/surfaceSystem.h"
#include "coreModule/testHooks.h"
#include "coroutineModule/scheduler.h"
#include "ecsModule/world.h"
#include "editorFrontend.h"
#include "imguiViewsModule/viewHost.h"
#include "networkModule/networkRuntime.h"
#include "profilerModule/profiler.h"
#include "profilerModule/profilerSpy.h"
#include "renderModule/gameRendererInterface.h"
#include "renderModule/render.h"
#include "resourceModule/fileWatcher.h"
#include "resourceModule/parser/assimpParser.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/sceneManager.h"
#include "taskModule/task.h"
#include "traceModule/trace.h"
#include "utilsModule/time/time.h"
#include "windowModule/haptics/hapticSystem.h"
#include "windowModule/inputManager/inputActions.h"
#include "windowModule/inputManager/inputManager.h"
#include "windowModule/window/window.h"
#include <cmath>
#include <functional>
#include <iostream>
#include <new>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#include "renderModule/backends/driverFactory.h"
#if defined(USE_SDL) && defined(OPENGL_BACKEND)
#include "renderModule/backends/gl/driverGl.h"
#endif
#if USE_IMGUI
#include "renderModule/backends/imgui/imguiBackend.h"
#endif
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/gameRenderer.h"
#ifdef USE_SDL
#include <SDL3/SDL.h>
#endif

using namespace IKIGAI::CORE;

namespace {
#if USE_PROFILER
struct FrameEnd {
	~FrameEnd() {
		IKIGAI::PROFILER::Profiler::EndFrame();
	}
};

const IKIGAI::TASK::TaskTraceHooks taskTrace { &IKIGAI::PROFILER::Profiler::CurrentFrameId,
	[](std::uint64_t frameId, const char* name, IKIGAI::TASK::TaskTraceHooks::Kind kind, void* data, void (*invoke)(void*)) {
		// Even a task submitted outside recording must suppress nested zones if it runs later.
		IKIGAI::PROFILER::ProfilerTaskScope taskScope(frameId);
		if (!frameId) {
			invoke(data);
			return;
		}
		const auto zoneKind = kind == IKIGAI::TASK::TaskTraceHooks::Kind::Wait ? IKIGAI::PROFILER::ZoneKind::Wait : IKIGAI::PROFILER::ZoneKind::Work;
		std::optional<IKIGAI::PROFILER::ProfilerSpy> zone;
		try {
			zone.emplace(name, zoneKind);
		} catch (const std::bad_alloc&) {
			// A profiling allocation must not prevent the task from running.
		}
		invoke(data);
	} };
#endif

#ifdef __EMSCRIPTEN__
void emscriptenMainLoop(IKIGAI::CORE::App* application) {
	try {
		application->runMainLoop();
	} catch (const std::exception& e) {
		std::cout << "[web] EXCEPTION in main loop: " << e.what() << std::endl;
		std::cout.flush();
	} catch (...) {
		std::cout << "[web] UNKNOWN EXCEPTION in main loop" << std::endl;
		std::cout.flush();
	}
}
#endif
} // namespace

struct App::RenderTransformStaging {
	struct Sample {
		ECS::Transform* Target = nullptr;
		MATH::Matrix4f World {};
	};

	void prepare(SCENE_SYSTEM::Scene& scene) {
		IKIGAI_PROFILE_SCOPE("Prepare Render Transform History");
		auto& components = scene.getWorld().getComponentManager()->getComponentsArray<ECS::TransformComponent>();
		mSamples.clear();
		mSamples.reserve(static_cast<size_t>(components.getSize()));
		for (auto& component : components) {
			auto& transform = component.getTransform();
			mSamples.push_back({ &transform, transform.getWorldMatrix() });
		}
	}

	void commit() {
		for (const auto& sample : mSamples) {
			sample.Target->setPrevWorldMatrix(sample.World);
		}
		mSamples.clear();
	}

	std::vector<Sample> mSamples;
};

App::App(const PlatformStartup& platform, const std::string& initialScene)
	: core(platform, initialScene)
	, mGame(platform.game) {
#if USE_CHEATS
	if (core.imguiBackend && core.inputManager) {
		UI::ViewHost* views = nullptr;
#if USE_JSON_VIEWS
		views = core.viewHost.get();
#endif
		mCheats = std::make_unique<CHEATS::CheatRender>(*core.sceneManager, *core.inputManager, views);
	}
#endif
	const bool supportsOverlap = core.render->supportsCpuReplayOverlap();
	if (Config::RENDER_CPU_OVERLAP.value_or(supportsOverlap)) {
		if (!supportsOverlap) {
			throw std::invalid_argument("--render-cpu-overlap requires pipelined Vulkan or DirectX 12");
		}
		mRenderTransformStaging = std::make_unique<RenderTransformStaging>();
	}
	PROFILER::TRACE::setThreadName("Main");
#if USE_PROFILER
	TASK::setTaskTraceHooks(&taskTrace);
#endif
}

App::~App() {
#if USE_PROFILER
	TASK::setTaskTraceHooks(nullptr);
#endif
}

void App::run() {
#ifdef __EMSCRIPTEN__
	std::cout << "[web] App::run, starting main loop" << std::endl;
	std::cout.flush();
	emscripten_set_main_loop_arg((em_arg_callback_func)::emscriptenMainLoop, this, 0, 1);
#else
	while (runMainLoop()) { }
#endif
}

bool App::runMainLoop() {
	if (!isRunning()) {
		return false;
	}
#if USE_PROFILER
	static std::uint64_t nextFrameId = 0;
	PROFILER::Profiler::BeginFrame(++nextFrameId);
	const FrameEnd frameEnd;
#endif
	IKIGAI_PROFILE_SCOPE("App Frame");
	core.network->poll();

	if (mToggleEditorViewportMode) {
		mEditorViewportMode = !mEditorViewportMode;
		mToggleEditorViewportMode = false;
	}
	auto& timer = TIME::Timer::GetInstance();
	timer.update();
	const auto frameDt = timer.getDeltaTime();
	static bool init = false;
	if (!init) {
		init = true;
	}

	core.window->pollEvent();
#if defined(USE_SDL) && defined(USE_EDITOR) && !defined(OCULUS) && !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
	if (core.window->isClosed() && core.editorFrontend && core.editorFrontend->deferClose()) {
		core.window->setCloseRequested(false);
	}
#endif
	core.haptics->update(timer.getDeltaTimeUnscaled());
#ifdef USE_EDITOR
	if (core.editorFrontend && core.inputManager && core.inputManager->wasKeyPressedThisFrame(INPUT_SYSTEM::EKey::KEY_F10)) {
		mToggleEditorViewportMode = true;
	}
#endif
	CAPTURE::ScreenshotService::Get().status();
#if defined(USE_SDL) || defined(OCULUS)
	if (core.inputManager && core.inputManager->wasKeyPressedThisFrame(INPUT_SYSTEM::EKey::KEY_F12)) {
		CAPTURE::ScreenshotService::Get().request();
	}
#endif

	{
		IKIGAI_PROFILE_SCOPE("Coroutine Scheduler");
		PROFILER::ProfilerSpy coroutineProfile("CoroutineScheduler::tick");
		mPlayPausedAtFrameStart = core.sceneManager->isPlayPaused();
		mPlayStepThisFrame = core.sceneManager->consumePlayStep();
		auto gameDt = frameDt;
		if (mPlayPausedAtFrameStart) {
			gameDt = mPlayStepThisFrame ? timer.getFixedDeltaTime() : std::chrono::duration<double>::zero();
		}
		core.coroutineScheduler->tick(gameDt, timer.getDeltaTimeUnscaled());
	}
	core.render->pollPresent();
	preUpdate(frameDt);

	update(frameDt);

	postUpdate(frameDt);
	IKIGAI_PROFILE_FRAME();

	return true;
}

bool App::isRunning() const {
	return !core.window->isClosed();
}

void App::preUpdate(std::chrono::duration<double> dt) {
	IKIGAI_PROFILE_SCOPE("App Pre-Update");
	PROFILER::ProfilerSpy zone("App Pre-Update");
#ifdef OCULUS
	core.window->preUpdate();
#elif USE_IMGUI
	if (core.imguiBackend) {
		core.imguiBackend->newFrame();
	}
#endif
	if (core.editorFrontend) {
		// Edit skips simulation. Publish completed terrain and foliage before editor views read the scene.
		auto& manager = *core.sceneManager;
		if (manager.isAuthoring() && manager.hasCurrentScene() && !manager.isEditingLocked()) {
			ECS::SurfaceSystem::beginFrame(manager.getCurrentScene());
		}
		core.editorFrontend->beginFrame(mEditorViewportMode);
	}
#if USE_JSON_VIEWS && USE_IMGUI
	if (core.viewHost && !core.sceneManager->isEditingLocked()) {
		const bool defaults = !core.sceneManager->isPlaying() && (core.editorFrontend || (mGame.showDefaultViews && !mGame.update));
		if (defaults || USE_CHEATS) {
			core.viewHost->draw(defaults ? UI::ViewHost::Mode::Default : UI::ViewHost::Mode::Runtime);
		}
	}
#endif
#if USE_CHEATS
	if (mCheats) {
		mCheats->draw();
	}
#endif
	if (mGame.update && !core.sceneManager->isPlaying() && !core.sceneManager->isAuthoring() && core.sceneManager->hasCurrentScene()
		&& !core.sceneManager->isEditingLocked()) {
		mGame.update(core.sceneManager->getCurrentScene(), dt.count());
	}
	if (core.editorFrontend) {
		EditorFrame frame { mEditorViewportMode, mEditorViewportMode ? core.renderer->getEditorViewportTexture() : nullptr };
#if USE_CHEATS
		frame.cheats = mCheats.get();
#endif
		const auto result = core.editorFrontend->draw(frame);
		if (mEditorViewportMode && result.viewportSize.x > 0 && result.viewportSize.y > 0) {
			mEditorViewportSize = result.viewportSize;
		}
		mToggleEditorViewportMode |= result.toggleMode;
#if defined(USE_SDL) && defined(USE_EDITOR) && !defined(OCULUS) && !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
		if (result.confirmClose) {
			core.window->setCloseRequested(true);
		}
#endif
	}
}

void App::update(std::chrono::duration<double> dt) {
	IKIGAI_PROFILE_SCOPE("App Update");
	PROFILER::ProfilerSpy zone("App Update");
	auto* frameDriver = RENDER::DriverInterface::Get();
	if (frameDriver) {
		frameDriver->latencyFrameBegin();
	}

#ifdef USE_FILE_WATCHER
	static std::chrono::duration<double> fwwait = std::chrono::milliseconds(0);
	fwwait += TIME::Timer::GetInstance().getDeltaTimeUnscaled();
	if (fwwait > std::chrono::milliseconds(RESOURCES::FileWatcher::DELAY_UPDATE)) {
		fwwait = std::chrono::milliseconds(0);
		RESOURCES::FileWatcher::getInstance()->requestUpdate();
	}
	if (!core.sceneManager->isEditingLocked() && !core.sceneManager->isPreparingLoadingScene()) {
		RESOURCES::FileWatcher::getInstance()->applyUpdate();
	}
#endif

#ifdef USE_EDITOR
	// Resolve watcher events first, then publish shader edits before recording any draws for this frame.
	if (core.editorFrontend) {
		core.editorFrontend->applyShaderEdits(*core.render, *core.renderer);
	}
#endif
	const bool paused = core.sceneManager->isPlayPaused();
	const bool step = std::exchange(mPlayStepThisFrame, false) && core.sceneManager->isPlaying();
	const auto simulationAvailable
		= [this] { return !core.sceneManager->isAuthoring() && !core.sceneManager->isEditingLocked() && core.sceneManager->hasCurrentScene(); };
	const bool simulationRequested = (!paused && !mPlayPausedAtFrameStart) || step;
	const auto fixedDt = TIME::Timer::GetInstance().getFixedDeltaTime();
	// A manual step consumes exactly one simulation tick. A resumed frame cannot
	// inherit time spent paused, including the previous fractional remainder.
	if (paused || mPlayPausedAtFrameStart) {
		m_fixedTimeAccumulator = std::chrono::duration<double>::zero();
		dt = step ? fixedDt : std::chrono::duration<double>::zero();
	}
	if (simulationRequested && simulationAvailable() && core.sceneManager->isPlaying() && mGame.update) {
		PROFILER::ProfilerSpy gameZone("Game Update");
		mGame.update(core.sceneManager->getCurrentScene(), dt.count());
	}
	const bool simulate = simulationRequested && simulationAvailable();
	if (simulate) {
		m_fixedTimeAccumulator += dt;
	}
	else {
		m_fixedTimeAccumulator = std::chrono::duration<double>::zero();
	}
	constexpr int kMaxFixedStepsPerFrame = 8;
	int fixedSteps = 0;
	if (simulate) {
		core.sceneManager->getCurrentScene().beginSimulationFrame();
	}
	while (m_fixedTimeAccumulator >= fixedDt && fixedSteps < kMaxFixedStepsPerFrame) {
		m_fixedTimeAccumulator -= fixedDt;
		++fixedSteps;

		if (core.sceneManager->hasCurrentScene()) {
			PROFILER::ProfilerSpy fixedZone("Simulation Fixed Step");
			core.sceneManager->getCurrentScene().simulateFixedStep(fixedDt);
		}
	}
	if (m_fixedTimeAccumulator >= fixedDt) {
		// Drop excess whole steps under overload, but preserve the fractional remainder.
		m_fixedTimeAccumulator = std::chrono::duration<double>(std::fmod(m_fixedTimeAccumulator.count(), fixedDt.count()));
	}

#if defined(USE_SDL) || defined(OCULUS)
	if (simulate && RESOURCES::ServiceManager::Check<INPUT_SYSTEM::InputManager>() && RESOURCES::ServiceManager::Check<INPUT_SYSTEM::InputActions>()
		&& RESOURCES::ServiceManager::Check<ECS::World>()) {
		auto& input = RESOURCES::ServiceManager::Get<INPUT_SYSTEM::InputManager>();
		input.beginInputFrame(dt);
		auto& actions = RESOURCES::ServiceManager::Get<INPUT_SYSTEM::InputActions>();
		std::vector<std::reference_wrapper<const std::string>> activeMapNames;
		auto* components = RESOURCES::ServiceManager::Get<ECS::World>().getComponentManager();
		if (components && (!mEditorViewportMode || !input.getUiCapture().keyboard)) {
			for (const auto& component : components->getComponentsArray<ECS::InputComponent>()) {
				if (component.getActive() && !component.getMapName().empty()) {
					activeMapNames.emplace_back(component.getMapName());
				}
			}
		}
#ifdef OCULUS
		ECS::GuiInputSystem::prepareControllers(core.sceneManager->getCurrentScene(), input);
#endif
		actions.prepareMaps(activeMapNames);
		actions.resolve(dt);
	}
#endif

	bool presentationAllowed = true;
	bool historyCommitted = false;
	if (simulate) {
		PROFILER::ProfilerSpy simulationZone("Simulation");
		const float interpolationAlpha = step ? 1.f : static_cast<float>(m_fixedTimeAccumulator.count() / fixedDt.count());
		core.sceneManager->getCurrentScene().simulateFrame(dt, interpolationAlpha);
	}
	else if (core.sceneManager->isTransitioning()) {
		core.sceneManager->updateLoadingScene(TIME::Timer::GetInstance().getDeltaTimeUnscaled());
	}
#ifndef OCULUS

	if (frameDriver) {
		frameDriver->latencySimulationEnd();
		frameDriver->latencySubmitBegin();
	}
#if USE_IMGUI
	if (core.imguiBackend) {
		core.imguiBackend->endFrame();
	}
#endif
#ifdef USE_SDL
	presentationAllowed = !(SDL_GetWindowFlags(core.window->getSDLWindow()) & SDL_WINDOW_MINIMIZED);
	if (!presentationAllowed) {
		if (frameDriver && frameDriver->mFrameGeneration && frameDriver->mFrameGenerationStatus.Active) {
			frameDriver->mFrameGeneration->suspend();
			frameDriver->mFrameGeneration->waitForPresents();
			frameDriver->mFrameGenerationStatus = frameDriver->mFrameGeneration->status();
		}
		if (auto* game = dynamic_cast<RENDER::GameRenderer*>(core.renderer.get())) {
			game->resetTemporalHistory();
		}
	}
#endif

	if (presentationAllowed) {
		PROFILER::ProfilerSpy renderZone("Render");
		core.render->beginFrame();
		core.renderer->setPresentationMode(
			mEditorViewportMode ? RENDER::PresentationMode::EditorViewport : RENDER::PresentationMode::Window, mEditorViewportSize);
		if (core.editorFrontend) {
			core.editorFrontend->renderPreviews(*core.render);
		}
		{
			struct RestoreScene {
				EditorFrontend* editor;
				~RestoreScene() {
					if (editor) {
						editor->endScenePreview();
					}
				}
			} restore { core.editorFrontend.get() };
			core.renderer->renderScene();
		}
		if (mEditorViewportMode) {
			core.render->setFrameBuffer(nullptr);
			core.render->resetViewport();
			core.render->resetScissor();
			core.render->setClearColor(0.10f, 0.10f, 0.12f, 1.0f);
			core.render->clear(true, true, false);
		}
	}

#endif

#ifndef OCULUS
	if (presentationAllowed && RENDER::DriverInterface::settings.backend != RENDER::RenderSettings::Backend::OPENGL) {
#if defined(_WIN32) && defined(USE_SDL)
		if (TESTHOOK::focusPresentation) {
			TESTHOOK::focusPresentation(
				SDL_GetPointerProperty(SDL_GetWindowProperties(core.window->getSDLWindow()), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
		}
#endif
		if (mRenderTransformStaging && core.sceneManager->hasCurrentScene() && !core.sceneManager->isTransitioning()) {
			auto& scene = core.sceneManager->getCurrentScene();
			core.render->submitAsync([&] { mRenderTransformStaging->prepare(scene); });
			mRenderTransformStaging->commit();
			historyCommitted = true;
		}
		else {
			core.render->submitAsync();
		}
	}
#endif

#ifdef OCULUS
	core.render->beginFrame();
	core.window->update(
		[this](XrCompositionLayerProjectionView& layerView, render_target_t& rtarget, XrPosef& stagePose, uint32_t viewID) {
			PROFILER::ProfilerSpy renderZone("Render XR Eye");
#ifdef VULKAN_BACKEND
			auto& driver = static_cast<RENDER::DriverVk&>(*core.render->getDriver());
			driver.beginEye(rtarget);
#else
			RENDER::SetEyeFramebufferGl(rtarget.fbo_id);
#endif
			static_cast<RENDER::GameRenderer*>(core.renderer.get())->renderSceneOculus(layerView, rtarget, stagePose, viewID);
			core.render->flush();
#ifdef VULKAN_BACKEND
			driver.endEye();
#else
			RENDER::SetEyeFramebufferGl(0);
#endif
		},
		[this] { core.render->submitAsync(); });
	// Even skipped XR frames may contain uploads recorded while loading.
	if (core.render->hasActiveFrame()) {
		core.render->submitAsync();
	}
#endif

	if (!historyCommitted && presentationAllowed && core.sceneManager->hasCurrentScene() && !core.sceneManager->isTransitioning()) {
		core.sceneManager->getCurrentScene().commitRenderTransforms();
	}
	core.sceneManager->update();
}

void App::postUpdate(std::chrono::duration<double> dt) {
	IKIGAI_PROFILE_SCOPE("App Post-Update");
	PROFILER::ProfilerSpy zone("App Post-Update");
#if defined(USE_SDL) && defined(OPENGL_BACKEND)
	core.window->draw([this] {
#if USE_IMGUI
		if (core.imguiBackend) {
			core.imguiBackend->renderDrawData();
		}
#endif
		auto& readback = core.driver->screenshotReadback();
#ifndef USING_GLES
		if (!(SDL_GetWindowFlags(core.window->getSDLWindow()) & SDL_WINDOW_MINIMIZED)) {
			readback.capture(*core.driver, [this] { return RENDER::DriverGl::readBackbufferScreenshot(core.window->getPixelSize()); });
		}
#else
		if (CAPTURE::ScreenshotService::Get().pending()) {
			readback.fail("Window screenshots require desktop OpenGL");
		}
#endif
	});
#else
	core.window->draw();
#endif
#ifndef OCULUS
	if (RENDER::DriverInterface::settings.backend == RENDER::RenderSettings::Backend::OPENGL && core.render->hasActiveFrame()) {
		// Include the OpenGL overlay in the serial completion boundary.
		core.render->submit();
	}
#endif
	core.sceneManager->notifyPresented();

#if defined(USE_SDL) || defined(OCULUS)
	if (RESOURCES::ServiceManager::Check<INPUT_SYSTEM::InputManager>()) {
		RESOURCES::ServiceManager::Get<INPUT_SYSTEM::InputManager>().endFrame();
	}
#endif
}

IKIGAI::UTILS::Ref<Core> App::getCore() {
	return core;
}
