#include "particleSimulationSystem.h"
#include "coreModule/ecs/components/environmentComponent.h"
#include "coreModule/ecs/components/propertyAnimationComponent.h"
#include "coreModule/ecs/components/surfaceComponent.h"
#include "environmentSystem.h"
#include "surfaceModule/surfaceGenerator.h"
#include "trailSystem.h"
#include <type_traits>

#include "coreModule/ecs/components/gpuParticleSystem3DComponent.h"
#include "coreModule/ecs/components/particleSystemComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "coreModule/gui/components/spriteComponent.h"
#include "sceneModule/scene.h"
#include "utilsModule/containers/smallVector.h"

#include <algorithm>
#include <utility>
#include <variant>

#ifndef __EMSCRIPTEN__
#include "taskModule/taskSystem.h"
#include "utilsModule/serviceManager.h"

#include <array>
#include <cmath>
#include <exception>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <vector>
#endif

namespace IKIGAI::ECS {
namespace {
	// Variant order is the tick order for multiple components on the same object.
	using ParticleTick = std::variant<ParticleSystem2DComponent*, ParticleSystem3DComponent*, SpriteParticleComponent*>;
	struct OrderedParticleTick {
		std::size_t objectIndex = 0;
		ParticleTick component = {};
		double dt = 0.;
	};
	constexpr std::size_t MinSimulatingInstances = 8;

#ifndef __EMSCRIPTEN__
	// Job submission and joining have a fixed cost. Require both work that can be
	// spread across several instances and enough currently live particles.
	constexpr std::size_t MinLiveParticles = 1024;
	constexpr std::size_t MaxParallelJobs = 8;

	struct ParticleUpdate {
		std::variant<PARTICLES::Runtime<2>*, PARTICLES::Runtime<3>*> runtime = {};
		MATH::Matrix4f transform = MATH::Matrix4f::Identity;
		double dt = 0.;
	};

	struct ParticleBatchWork {
		std::span<const ParticleUpdate> updates = {};
		std::size_t chunkSize = 0;
		const PARTICLES::ParticleEnvironment* environment = nullptr;
		std::array<std::exception_ptr, MaxParallelJobs> exceptions = {};
	};

	void executeParticleChunk(void* payload, std::size_t chunk, std::size_t) {
		auto& work = *static_cast<ParticleBatchWork*>(payload);
		const auto begin = chunk * work.chunkSize;
		const auto count = std::min(work.chunkSize, work.updates.size() - begin);
		try {
			for (const auto& update : work.updates.subspan(begin, count)) {
				std::visit([&](auto* runtime) { runtime->update(update.dt, update.transform, *work.environment); }, update.runtime);
			}
		} catch (...) {
			work.exceptions[chunk] = std::current_exception();
		}
	}

	bool runParticleBatch(TASK::TaskSystem& tasks, std::size_t workerCount, std::span<const ParticleUpdate> updates,
		const PARTICLES::ParticleEnvironment& environment) {
		const auto laneCount = std::min(workerCount + 1, MaxParallelJobs);
		const auto chunkSize = 1 + (updates.size() - 1) / laneCount;
		const auto chunkCount = 1 + (updates.size() - 1) / chunkSize;
		ParticleBatchWork work { updates, chunkSize, &environment };
		const TASK::JobDescriptor job { &executeParticleChunk, &work, "Update Scene Particles", TASK::JobAffinity::AnyCpu };
		auto batch = tasks.createJobBatch();
		TASK::JobBatchResult result = {};
		try {
			for (std::size_t chunk = 0; chunk < chunkCount; ++chunk) {
				if (!tasks.submit(batch, job, chunk, chunk + 1)) {
					if (chunk == 0) {
						return false;
					}
					throw std::runtime_error("Task system rejected part of a particle batch");
				}
			}
			tasks.close(batch);
			result = tasks.wait(batch);
		} catch (...) {
			// An accepted chunk may already have advanced its instances. Join before
			// the borrowed work goes out of scope and propagate the submission failure.
			tasks.cancel(batch);
			(void)tasks.wait(batch);
			throw;
		}

		// Contiguous chunks retain scene order for reporting simulation failures.
		for (const auto& exception : work.exceptions) {
			if (exception) {
				std::rethrow_exception(exception);
			}
		}
		if (result.status == TASK::JobBatchStatus::Failed) {
			std::rethrow_exception(result.exception);
		}
		if (result.status == TASK::JobBatchStatus::Cancelled) {
			throw std::runtime_error("Task system cancelled a particle batch");
		}
		return true;
	}
#endif
}

void ParticleSimulationSystem::update(SCENE_SYSTEM::Scene& scene, double dt) {
	if (scene.getObjects().empty()) {
		return;
	}

	TrailSystem::update(scene, dt);
	UTILS::SmallVector<OrderedParticleTick, MinSimulatingInstances> ticks;
	auto& components = *scene.getWorld().getComponentManager();
	// Resolve scene access once, on the caller. Jobs read borrowed surface data
	// until runParticleBatch joins. Disabled effects do not request any queries.
	PARTICLES::ParticleEnvironment environment;
	bool windReady = false;
	const auto prepareEnvironment = [&](const PARTICLES::Runtime<3>* runtime) {
		if (!runtime) {
			return;
		}
		for (const auto& emitter : runtime->definition().emitters) {
			const auto& fx = emitter.effects;
			if (fx.lodEnd > 0 && !environment.camera) {
				if (auto camera = scene.findMainCamera()) {
					environment.camera = camera->obj->getTransform()->getWorldPosition();
				}
			}
			if (fx.wind && !windReady) {
				if (auto* weather = EnvironmentSystem::active(scene)) {
					const auto wind = weather->runtime().gpu().Wind;
					environment.wind = { wind.x, 0, wind.y };
				}
				windReady = true;
			}
			if (!fx.collision || fx.collisionSource != PARTICLES::CollisionSource::Heightfield || environment.surface) {
				continue;
			}
			struct Terrain {
				const SURFACE::Settings* settings = nullptr;
				MATH::Matrix4f model = {};
				MATH::Matrix4f inverse = {};
				MATH::Matrix4f normal = {};
			};
			std::vector<Terrain> surfaces;
			for (auto& surface : components.getComponentsArray<SurfaceComponent>()) {
				if (!surface.obj->getIsActive() || !scene.getObjectIndex(surface.obj.get())) {
					continue;
				}
				auto model = surface.obj->getTransform()->getWorldMatrix();
				// An upright heightfield must have a unique world Y for each XZ.
				if (std::abs(model(0, 1)) > 1e-5f || std::abs(model(2, 1)) > 1e-5f || model(1, 1) <= 0
					|| std::abs(MATH::Matrix4f::Determinant(model)) < 1e-10f) {
					continue;
				}
				const auto inverse = MATH::Matrix4f::Inverse(model);
				surfaces.push_back({ &surface.settings(), model, inverse, MATH::Matrix4f::Transpose(inverse) });
			}
			environment.surface = [surfaces = std::move(surfaces)](MATH::Vector3f position) {
				std::optional<PARTICLES::SurfacePoint> highest;
				for (const auto& terrain : surfaces) {
					const auto local = terrain.inverse * MATH::Vector4f { position.x, position.y, position.z, 1 };
					if (!SURFACE::contains(*terrain.settings, local.x, local.z)) {
						continue;
					}
					const auto sample = SURFACE::project(*terrain.settings, local.x, local.z);
					const auto point = terrain.model * MATH::Vector4f { local.x, sample.Position.y, local.z, 1 };
					if (highest && highest->height >= point.y) {
						continue;
					}
					const auto normal = terrain.normal * MATH::Vector4f { sample.Normal.x, sample.Normal.y, sample.Normal.z, 0 };
					highest = PARTICLES::SurfacePoint { point.y, MATH::Vector3f::Normalize({ normal.x, normal.y, normal.z }) };
				}
				return highest;
			};
		}
	};
	// Resolve the player on the scene thread. Each parallel job receives only its own elapsed time.
	const auto timelineDelta = [&](ParticleSystem3DComponent& effect) {
		const auto& settings = effect.mDescriptor;
		const auto player = components.getComponent<PropertyAnimationComponent>(Entity(Entity::ID(settings.TimelinePlayerId)));
		const auto* animation = player && player->obj->getScene() == &scene && player->obj->getIsActive() ? player->getRuntimeAnimation() : nullptr;
		const double target = animation && animation->getStatus() != ANIMATION::AnimationBase::Status::STOP
			? animation->curTime - animation->frameToTime(settings.StartFrame)
			: -1.;
		auto& previous = effect.mTimelineSeconds;
		if (!(target >= 0.)) {
			if (previous >= 0.) {
				effect.stop(true);
				previous = -1.;
			}
			return -1.;
		}
		if (previous == target) {
			return -1.;
		}
		if (previous < 0. || target < previous) {
			effect.mRuntime->restart(settings.Seed);
			previous = 0.;
		}
		double remaining = target - previous;
		previous = target;
		// Runtime drops excess wall time after eight fixed steps. Rebuild a seek in
		// smaller batches, leaving one step for a fractional accumulator.
		constexpr double batch = 7 * PARTICLES::Runtime<3>::Step;
		if (remaining > batch) {
			const auto transform = effect.obj->getTransform()->getWorldMatrix();
			while (remaining > batch && !effect.isComplete()) {
				effect.mRuntime->update(batch, transform, environment);
				remaining -= batch;
			}
		}
		return effect.isComplete() ? -1. : remaining;
	};
	const auto gather = [&](Entity, auto& component) {
		const auto& owner = component.obj.get();
		if (const auto index = scene.getObjectIndex(owner); index && component.runtime() && owner.getIsActive()) {
			double elapsed = dt;
			if constexpr (std::is_same_v<std::remove_cvref_t<decltype(component)>, ParticleSystem3DComponent>) {
				prepareEnvironment(component.runtime());
				if (component.mDescriptor.TimelinePlayerId) {
					elapsed = timelineDelta(component);
					if (elapsed < 0.) {
						return;
					}
				}
			}
			ticks.push_back({ *index, &component, elapsed });
		}
	};
	components.forEach<GpuParticleSystem3DComponent>([&](Entity, auto& component) {
		if (component.obj->getIsActive() && scene.getObjectIndex(component.obj.get())) {
			prepareEnvironment(component.runtime());
			component.tick(dt, environment);
		}
	});
	components.forEach<ParticleSystem2DComponent>(gather);
	components.forEach<ParticleSystem3DComponent>(gather);
	components.forEach<SpriteParticleComponent>(gather);
	// Pool order can change after an archetype transition or row removal.
	std::ranges::sort(ticks, {}, [](const OrderedParticleTick& tick) { return std::pair { tick.objectIndex, tick.component.index() }; });

#ifndef __EMSCRIPTEN__
	const auto tryParallelUpdate = [&] {
		if (ticks.size() < MinSimulatingInstances || !std::isfinite(dt) || dt < 0. || !UTILS::ServiceManager::Check<TASK::TaskSystem>()) {
			return false;
		}
		auto& tasks = UTILS::ServiceManager::Get<TASK::TaskSystem>();
		const auto workerCount = tasks.getThreadCounts();
		if (workerCount == 0 || !tasks.isReady() || tasks.isFrameWorkerThread()) {
			return false;
		}

		std::size_t simulatingInstances = 0;
		std::size_t liveParticles = 0;
		for (const auto& tick : ticks) {
			// Legacy sprite particles rebuild their public mirror on the caller.
			if (std::holds_alternative<SpriteParticleComponent*>(tick.component)) {
				return false;
			}
			std::visit(
				[&](const auto* component) {
					const auto* runtime = component->runtime();
					if (runtime->state() == PARTICLES::State::Playing || runtime->state() == PARTICLES::State::Draining) {
						++simulatingInstances;
						for (const auto& emitter : runtime->emitters()) {
							liveParticles += std::min(emitter.particles.size(), MinLiveParticles - liveParticles);
						}
					}
				},
				tick.component);
		}
		if (simulatingInstances < MinSimulatingInstances || liveParticles < MinLiveParticles) {
			return false;
		}

		std::vector<ParticleUpdate> updates;
		updates.reserve(ticks.size());
		for (const auto& tick : ticks) {
			std::visit(
				[&](auto* component) {
					using Component = std::remove_pointer_t<decltype(component)>;
					if constexpr (!std::is_same_v<Component, SpriteParticleComponent>) {
						updates.push_back({ component->mRuntime.get(), component->obj->getTransform()->getWorldMatrix(), tick.dt });
					}
				},
				tick.component);
		}
		// The phase owns the scene until the join. Jobs borrow independent
		// runtimes and read the matrices copied on the caller.
		return runParticleBatch(tasks, workerCount, updates, environment);
	};
	if (tryParallelUpdate()) {
		return;
	}
#endif
	for (const auto& tick : ticks) {
		std::visit(
			[elapsed = tick.dt, &environment](auto* component) {
				if constexpr (std::is_same_v<std::remove_pointer_t<decltype(component)>, ParticleSystem3DComponent>) {
					component->mRuntime->update(elapsed, component->obj->getTransform()->getWorldMatrix(), environment);
				}
				else {
					component->tick(elapsed);
				}
			},
			tick.component);
	}
}
}
