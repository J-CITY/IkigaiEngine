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
#include "coreModule/config.h"
#include "coreModule/ecs/componentTypes.h"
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
#include "traceModule/trace.h"
#include "utilsModule/time/time.h"
#include "windowModule/haptics/hapticSystem.h"
#include "windowModule/inputManager/inputActions.h"
#include "windowModule/inputManager/inputManager.h"
#include "windowModule/window/window.h"
#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <vector>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#include "renderModule/backends/driverFactory.h"
#if defined(USE_SDL) && defined(OPENGL_BACKEND)
#include "renderModule/backends/gl/driverGl.h"
#endif
#if defined(USE_SDL) && !defined(OCULUS) && (defined(USE_EDITOR) || USE_CHEATS)
#include "renderModule/backends/imgui/imguiBackend.h"
#endif
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/gameRenderer.h"
#ifdef USE_SDL
#include <SDL3/SDL.h>
#endif

using namespace IKIGAI::CORE;

namespace {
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
	const bool supportsOverlap = core.render->supportsCpuReplayOverlap();
	if (Config::RENDER_CPU_OVERLAP.value_or(supportsOverlap)) {
		if (!supportsOverlap) {
			throw std::invalid_argument("--render-cpu-overlap requires pipelined Vulkan or DirectX 12");
		}
		mRenderTransformStaging = std::make_unique<RenderTransformStaging>();
	}
	PROFILER::TRACE::setThreadName("Main");
}

App::~App() = default;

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
	IKIGAI_PROFILE_SCOPE("App Frame");
	core.network->poll();

	if (!isRunning()) {
		return false;
	}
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
	core.haptics->update(timer.getDeltaTimeUnscaled());
#ifdef USE_EDITOR
	if (core.inputManager && core.inputManager->wasKeyPressedThisFrame(INPUT_SYSTEM::EKey::KEY_F10)) {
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
		auto coroutineProfile
			= IKIGAI::PROFILER::Profiler::IsEnabled() ? std::make_unique<IKIGAI::PROFILER::ProfilerSpy>("CoroutineScheduler::tick") : nullptr;
		core.coroutineScheduler->tick(frameDt, timer.getDeltaTimeUnscaled());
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
#ifdef OCULUS
	core.window->preUpdate();
#elif defined(USE_SDL) && (defined(USE_EDITOR) || USE_CHEATS)
	if (core.imguiBackend) {
		core.imguiBackend->newFrame();
	}
#endif
	if (core.editorFrontend) {
		core.editorFrontend->beginFrame(mEditorViewportMode);
	}
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (((mGame.showDefaultViews && !mGame.update) || core.editorFrontend) && core.viewHost && !core.sceneManager->isEditingLocked()) {
		core.viewHost->draw();
	}
#endif
	if (mGame.update && core.sceneManager->hasCurrentScene() && !core.sceneManager->isEditingLocked()) {
		mGame.update(core.sceneManager->getCurrentScene(), dt.count());
	}
	if (core.editorFrontend) {
		const EditorFrame frame { mEditorViewportMode, mEditorViewportMode ? core.renderer->getEditorViewportTexture() : nullptr };
		const auto result = core.editorFrontend->draw(frame);
		if (mEditorViewportMode && result.viewportSize.x > 0 && result.viewportSize.y > 0) {
			mEditorViewportSize = result.viewportSize;
		}
		mToggleEditorViewportMode |= result.toggleMode;
	}
}

void App::update(std::chrono::duration<double> dt) {
	IKIGAI_PROFILE_SCOPE("App Update");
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

	const bool simulate = !core.sceneManager->isEditingLocked() && core.sceneManager->hasCurrentScene();
	const auto fixedDt = TIME::Timer::GetInstance().getFixedDeltaTime();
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
		const float interpolationAlpha = static_cast<float>(m_fixedTimeAccumulator.count() / fixedDt.count());
		core.sceneManager->getCurrentScene().simulateFrame(dt, interpolationAlpha);
	}
	else {
		core.sceneManager->updateLoadingScene(TIME::Timer::GetInstance().getDeltaTimeUnscaled());
	}
#ifndef OCULUS

	if (frameDriver) {
		frameDriver->latencySimulationEnd();
		frameDriver->latencySubmitBegin();
	}
#if defined(USE_SDL) && (defined(USE_EDITOR) || USE_CHEATS)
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
		core.render->beginFrame();
		core.renderer->setPresentationMode(
			mEditorViewportMode ? RENDER::PresentationMode::EditorViewport : RENDER::PresentationMode::Window, mEditorViewportSize);
		core.renderer->renderScene();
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

	// EDITOR
#ifdef USE_EDITOR
#ifndef OCULUS
#endif
#endif

#ifdef OCULUS
	core.render->beginFrame();
	core.window->update(
		[this](XrCompositionLayerProjectionView& layerView, render_target_t& rtarget, XrPosef& stagePose, uint32_t viewID) {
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
#if defined(USE_SDL) && defined(OPENGL_BACKEND)
	core.window->draw([this] {
#if !defined(OCULUS) && (defined(USE_EDITOR) || USE_CHEATS)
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
