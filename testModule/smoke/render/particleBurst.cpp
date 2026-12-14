#include "particleBurst.h"
#include "coreModule/config.h"
#include "coreModule/core/app.h"
#include "coreModule/ecs/components/gpuParticleSystem3DComponent.h"
#include "coreModule/ecs/components/particleSystemComponent.h"
#include "renderModule/backends/driverFactory.h"
#ifdef OPENGL_BACKEND
#include "renderModule/backends/gl/driverGl.h"
#endif
#include "renderModule/diagnostics/renderStatistics.h"
#include "renderModule/gameRenderer.h"
#include "sceneModule/sceneManager.h"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
#ifdef OPENGL_BACKEND
class VertexParticleTestDriver final : public IKIGAI::RENDER::DriverGl {
public:
	IKIGAI::RENDER::GpuFeatures gpuFeatures() const override {
		return {};
	}
};
#endif
void check(bool result, const char* message) {
	if (!result) {
		throw std::runtime_error(message);
	}
}
}

void RunParticleBurstSmoke(const std::string& backend) {
	using namespace IKIGAI;
	auto requestedBackend = backend;
#ifdef OPENGL_BACKEND
	if (backend == "opengl-vertex") {
		RENDER::RegisterRenderBackend(RENDER::RenderSettings::Backend::OPENGL, [] { return std::make_unique<VertexParticleTestDriver>(); });
		requestedBackend = "opengl";
	}
#endif
	check(RENDER::ParseBackendName(requestedBackend).has_value(), "Unknown render backend");
	Config::WINDOW_WIDTH = 800;
	Config::WINDOW_HEIGHT = 600;
	Config::WINDOW_FULLSCREEN = false;
	Config::STORAGE_ROOT = std::filesystem::absolute("storage").string();
	RENDER::SetCliRenderBackendOverride(requestedBackend);
	RENDER::SetCliRenderExecutorOverride("immediate");
	CORE::PlatformStartup startup;
	startup.game.showDefaultViews = false;
	const std::string path = "scenes/particles-demo.json";
	CORE::App app(startup, path);
	auto nextFrame = [&] { check(app.runMainLoop(), "Window closed"); };
	auto& core = app.getCore().get();
	auto load = core.sceneManager->loadFromFileAsync(path);
	while (!load.done()) {
		nextFrame();
	}
	if (load.status() != SCENE_SYSTEM::SceneLoadStatus::Completed) {
		throw std::runtime_error(load.error());
	}
	auto& scene = core.sceneManager->getCurrentScene();
	auto owner = scene.findObjectByName("GPU sparks");
	check(bool(owner), "GPU sparks missing from demo");
	auto component = owner->getComponent<ECS::GpuParticleSystem3DComponent>();
	check(bool(component), "GPU particle component missing");
	check(component->gpu() && !component->runtime(), "GPU sparks fell back to CPU simulation");
	for (const auto& object : scene.getObjects()) {
		if (object != owner && object->getName() != "Camera") {
			object->setActive(false);
		}
	}
	auto pixels = [&] {
		nextFrame();
		return core.driver->readTexture(core.renderer->getCurrentPipeline().mTextures.at("VectorColor"), 0, 0);
	};
	component->stop(true);
	const auto background = pixels();
	auto fixedBurst = [&] {
		component->restart(13);
		component->tick(8 * PARTICLES::Runtime<3>::Step);
		component->pause();
		return pixels();
	};
	auto& stats = RENDER::RenderStatistics::Get();
	stats.setEnabled(true);
	const auto sparks = fixedBurst();
	check(sparks.size() == background.size() && !sparks.empty(), "Missing render target");
	size_t changed = 0;
	for (size_t i = 0; i < sparks.size(); i += 4) {
		if (sparks[i] > background[i] + 0.05f) {
			++changed;
		}
	}
	check(changed > 8, "Particle draw produced no visible sparks");
	nextFrame();
	const auto counters = stats.lastFrame().Total;
	const auto features = core.driver->gpuFeatures();
	if (features.Compute && features.BufferUsageFlags && features.BufferTransfer && features.DrawIndirect && core.driver->supportsVertexPulling()
		&& features.MaxComputeWorkGroupCountX >= 2) {
		check(counters.Dispatches && counters.IndirectDraws, "Missing compute or indirect draw");
	}
	else {
		check(!counters.Dispatches && !counters.IndirectDraws && counters.Instances >= 128, "Missing instanced vertex simulation");
	}
	check(pixels() == sparks, "Paused burst changed");
	check(fixedBurst() == sparks, "Restart with same seed changed pixels");
	component->resume();
	component->stop(false);
	check(component->isAlive(), "Drain cleared live particles");
	for (int i = 0; i < 10; ++i) {
		component->tick(8 * PARTICLES::Runtime<3>::Step);
	}
	check(component->isComplete() && !component->isAlive(), "Burst did not finish draining");
	check(pixels() == background, "Completed burst was drawn");
	component->restart(13);
	for (int i = 0; i < 16; ++i) {
		component->tick(8 * PARTICLES::Runtime<3>::Step);
	}
	check(component->isAlive(), "Second cycle did not emit");
	component->stop(true);
	check(component->isComplete() && pixels() == background, "Clear left visible particles");
	std::cout << backend << " sparks pixels=" << changed << " dispatches=" << counters.Dispatches << " indirect=" << counters.IndirectDraws
			  << std::endl;
	auto fallbackOwner = scene.createObject("GPU fountain fallback");
	ECS::GpuParticleSystem3DComponent::Descriptor fallbackDescriptor;
	fallbackDescriptor.EffectPath = "/particles/fountain3d.particle.json";
	fallbackOwner->addComponent<ECS::GpuParticleSystem3DComponent>(fallbackDescriptor);
	auto fallback = fallbackOwner->getComponent<ECS::GpuParticleSystem3DComponent>();
	fallback->tick(8 * PARTICLES::Runtime<3>::Step);
	check(!fallback->gpu() && fallback->runtime() && fallback->isAlive(), "Unsupported effect lost its CPU fallback");
	fallbackOwner->setActive(false);

	// Use the same asset for both runs. The stress variant lives only in the smoke process.
	auto& files = *core.fileSystem;
	auto effect = nlohmann::json::parse(files.getFile("/particles/sparks3d.particle.json")->readStr());
	effect["Emitters"][0]["Capacity"] = 32768;
	effect["Emitters"][0]["Emission"]["Bursts"][0]["Count"] = 32769;
	files.addMemoryFileSystem("/particle-smoke");
	const std::string stressPath = "/particle-smoke/stress.particle.json";
	auto file = files.getFile(stressPath, RESOURCES::FileMode::WRITE);
	file->write(effect.dump());
	file->close();
	auto& renderer = dynamic_cast<RENDER::GameRenderer&>(*core.renderer);
	renderer.enableGpuProfiling();
	const auto measure = [&]<class Component>(const char* name) {
		auto actor = scene.createObject(name);
		typename Component::Descriptor descriptor;
		descriptor.EffectPath = stressPath;
		actor->addComponent<Component>(descriptor);
		auto fx = actor->getComponent<Component>();
		if constexpr (std::is_same_v<Component, ECS::GpuParticleSystem3DComponent>) {
			check(fx->gpu() != nullptr, "Stress effect fell back");
		}
		fx->tick(0);
		fx->pause();
		nextFrame();
		renderer.resetGpuProfile();
		double tickMs = 0;
		constexpr int frames = 16;
		for (int index = 0; index < frames; ++index) {
			fx->resume();
			const auto before = std::chrono::steady_clock::now();
			fx->tick(PARTICLES::Runtime<3>::Step);
			tickMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - before).count();
			fx->pause();
			nextFrame();
		}
		std::cout << name << " live=32768 mean simulation CPU ms=" << tickMs / frames << std::endl;
		for (const auto& stage : renderer.gpuProfile().Stages) {
			if (stage.Name == "Frame") {
				std::cout << name << " GPU frame ms=" << stage.MeanMilliseconds << " samples=" << stage.Samples << std::endl;
			}
		}
		actor->setActive(false);
	};
	measure.operator()<ECS::ParticleSystem3DComponent>("CPU");
	measure.operator()<ECS::GpuParticleSystem3DComponent>("GPU");
}
