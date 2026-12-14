#include "benchmark.h"
#include "captureModule/screenshot.h"
#include "coreModule/config.h"
#include "coreModule/core/app.h"
#include "coreModule/ecs/components/directionalSpriteComponent.h"
#include "coreModule/ecs/components/foliageComponent.h"
#include "coreModule/ecs/components/ikigaiScriptComponent.h"
#include "coreModule/ecs/surface/foliageImpostor.h"
#include "coreModule/ecs/systems/surfaceSystem.h"
#include "renderModule/backends/driverFactory.h"
#include "renderModule/gameRenderer.h"
#include "sceneModule/sceneManager.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
using namespace IKIGAI;
void nextFrame(CORE::App& app) {
	if (!app.runMainLoop()) {
		throw std::runtime_error("Window closed during impostor benchmark");
	}
}
void load(CORE::App& app, const std::string& scene) {
	auto ticket = app.getCore()->sceneManager->loadFromFileAsync(scene);
	while (!ticket.done()) {
		nextFrame(app);
	}
	if (ticket.status() != SCENE_SYSTEM::SceneLoadStatus::Completed) {
		throw std::runtime_error(ticket.error());
	}
}
void capture(CORE::App& app, const std::string& filename) {
	auto& screenshot = CAPTURE::ScreenshotService::Get();
	if (!screenshot.request(std::filesystem::absolute(filename))) {
		throw std::runtime_error("Screenshot request failed");
	}
	nextFrame(app);
	screenshot.wait();
	if (screenshot.status().state != CAPTURE::ScreenshotService::State::SAVED) {
		throw std::runtime_error(screenshot.status().error);
	}
}
}
void RunImpostorBenchmark(const std::string& backend) {
	using namespace IKIGAI;
	if (backend != "opengl" && backend != "vulkan") {
		throw std::invalid_argument("Expected opengl or vulkan");
	}
	Config::WINDOW_WIDTH = 800;
	Config::WINDOW_HEIGHT = 600;
	Config::WINDOW_FULLSCREEN = false;
	Config::STORAGE_ROOT = std::filesystem::absolute("storage").string();
	RENDER::SetCliRenderBackendOverride(backend);
	RENDER::SetCliRenderExecutorOverride("immediate");
	const std::string showcase = "scenes/spruce-impostor.json";
	CORE::PlatformStartup startup;
	startup.game.showDefaultViews = false;
	CORE::App app(startup, showcase);
	std::filesystem::path artifacts;
	for (unsigned run = 1;; ++run) {
		artifacts = backend + "-spruce-" + std::to_string(run);
		if (std::filesystem::create_directory(artifacts)) {
			break;
		}
	}
	std::cout << "ARTIFACTS " << std::filesystem::absolute(artifacts) << std::endl;
	const auto save = [&](const std::filesystem::path& name) { capture(app, (artifacts / name).string()); };
	load(app, showcase);
	auto& scene = app.getCore()->sceneManager->getCurrentScene();
	auto sprite = scene.findObjectByName("Spruce impostor");
	auto reference = scene.findObjectByName("Reference spruce");
	if (!sprite || !reference) {
		throw std::runtime_error("Missing showcase trees");
	}
	for (int i = 0; i < 16; ++i) {
		nextFrame(app);
	}
#if USE_IKIGAI_SCRIPT
	// The benchmark owns the camera and switches both trees for paired captures.
	scene.findMainCamera()->obj->removeComponent<ECS::IkigaiScriptComponent>();
#endif
	save("impostor.png");
	const auto camera = scene.findMainCamera()->obj->getTransform();
	camera->setLocalRotationDeg({ 25, 115, 0 });
	camera->setLocalPosition(MATH::Vector3f { 0, 3.3f, 0 } - camera->getLocalForward() * 14.f);
	nextFrame(app);
	save("orbit.png");
	auto directional = sprite->getComponent<ECS::DirectionalSpriteComponent>();
	for (int angle : { -70, 0, 70 }) {
		scene.findObjectByName("Sun")->getTransform()->setLocalRotationDeg({ 36, float(angle), 0 });
		for (const std::string mode : { "mesh", "plain", "visibility" }) {
			sprite->setActive(mode != "mesh");
			reference->setActive(mode == "mesh");
			directional->selfShadowEnabled = mode == "visibility";
			nextFrame(app);
			save("sun-" + std::to_string(angle) + "-" + mode + ".png");
		}
	}
	scene.findObjectByName("Sun")->getTransform()->setLocalRotationDeg({ 36, 52, 0 });
	nextFrame(app);
	save("turned-sun.png");
	// Turning the camera in place leaves directional cascade matrices unchanged.
	const auto readShadow = [&] {
		nextFrame(app);
		return app.getCore()->driver->readTexture(app.getCore()->renderer->getCurrentPipeline().mTextures.at("DirectionalShadow"), 0, 0);
	};
	const auto facing = readShadow();
	camera->setLocalRotationDeg({ 0, 295, 0 });
	const auto offscreen = readShadow();
	sprite->setActive(false);
	const auto empty = readShadow();
	if (facing.empty() || facing.size() != empty.size() || offscreen.size() != empty.size()) {
		throw std::runtime_error("Directional shadow readback failed");
	}
	size_t shadowPixels = 0;
	size_t unstablePixels = 0;
	for (size_t i = 0; i < empty.size(); ++i) {
		if (offscreen[i] + 1e-5f < empty[i]) {
			++shadowPixels;
		}
		if (std::abs(offscreen[i] - facing[i]) > 1e-5f) {
			++unstablePixels;
		}
	}
	std::cout << "SHADOW offscreen_pixels=" << shadowPixels << " orbit_changed_pixels=" << unstablePixels << std::endl;
	if (!shadowPixels || unstablePixels) {
		throw std::runtime_error("Camera-dependent or missing impostor shadow");
	}
	camera->setLocalRotationDeg({ 25, 115, 0 });
	reference->setActive(true);
	nextFrame(app);
	save("reference.png");

	const std::filesystem::path directory = "orbit";
	std::filesystem::create_directories(artifacts / directory);
	for (int step = 0; step < 24; ++step) {
		const float angle = step * (2.f * MATH::PI / 24.f);
		camera->setLocalRotationDeg({ 12.f + 12.f * std::sin(angle), 180.f + 15.f * step, 0 });
		camera->setLocalPosition(MATH::Vector3f { 0, 3.3f, 0 } - camera->getLocalForward() * 14.f);
		for (const bool mesh : { false, true }) {
			sprite->setActive(!mesh);
			reference->setActive(mesh);
			nextFrame(app);
			save(directory / ((mesh ? "mesh-" : "tree-") + std::to_string(step) + ".png"));
		}
	}
	load(app, "scenes/spruce-forest.json");
	auto& forest = app.getCore()->sceneManager->getCurrentScene();
	auto owner = forest.findObjectByName("Spruce forest");
	if (!owner) {
		throw std::runtime_error("Missing forest");
	}
	auto foliage = owner->getComponent<ECS::FoliageComponent>();
	if (!foliage || foliage->species().empty()) {
		throw std::runtime_error("Empty forest");
	}
	auto& renderer = dynamic_cast<RENDER::GameRenderer&>(*app.getCore()->renderer);
	renderer.enableGpuProfiling(true);
	for (const std::string mode : { "gpu", "cpu", "mesh" }) {
		foliage->gpuImpostorViews = mode == "gpu";
		if (mode == "mesh") {
			auto descriptor = foliage->getDescriptor();
			descriptor.Species.front().Lods.resize(1);
			descriptor.Species.front().Lods.front().Distance = descriptor.Species.front().ViewDistance;
			foliage->apply(descriptor);
		}
		for (int i = 0; i < 24; ++i) {
			nextFrame(app);
		}
		const auto count = foliage->instances().at(0).Placements.size();
		if (count != 400) {
			throw std::runtime_error("No resident spruce placements");
		}
		renderer.resetGpuProfile();
		for (int i = 0; i < 48; ++i) {
			nextFrame(app);
		}
		const auto view = forest.findMainCamera();
		const auto eye = view->obj->getTransform()->getWorldPosition();
		const auto& frustum = view->getCamera().getFrustum();
		if (mode == "gpu" && !foliage->instances().at(0).Impostors.back()->gpuView().model) {
			throw std::runtime_error("GPU impostor view unavailable");
		}
		std::vector<double> prepare;
		size_t groups = 0;
		for (int i = 0; i < 48; ++i) {
			RENDER::RenderChunk chunk({}, view);
			auto start = std::chrono::steady_clock::now();
			ECS::SurfaceSystem::append(forest, *foliage, chunk, eye, &frustum, {});
			prepare.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
			groups = chunk.opaqueDrawablesDeferred.size();
		}
		std::sort(prepare.begin(), prepare.end());
		std::cout << "FOREST mode=" << mode << " backend=" << backend << " instances=" << count << " visible_groups=" << groups
				  << " prepare_median_ms=" << (prepare[23] + prepare[24]) * 0.5 << std::endl;
		renderer.printGpuProfile();
		save("forest-" + mode + ".png");
	}
}
