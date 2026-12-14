#include "audioSystem.h"

#include "audioModule/audioManager.h"
#include "coreModule/ecs/components/audioComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "ecsModule/systemManager.h"
#include "ecsModule/world.h"

#include "audioModule/audioEvents.h"
#include "coreModule/ecs/components/reverbZoneComponent.h"
#include "coreModule/ecs/object.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/physics3dComponent.h"
#include "physicsModule/worldQueries.h"
#include "sceneModule/sceneManager.h"
#endif
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace IKIGAI::ECS {
namespace {
	constexpr int audioPriority = 30;

	MATH::Vector3f velocity(MATH::Vector3f delta, float seconds) {
		if (!(seconds > 0.f && seconds <= .25f)) {
			return {};
		}
		const auto v = delta / seconds;
		// Suppress teleports and discontinuities after a pause.
		return v.magnitude() <= 200.f ? v : MATH::Vector3f {};
	}
	struct ListenerPose {
		uint64_t id = 0;
		int priority = 0;
		MATH::Vector3f up {};
		float wet = 0.f;
		MATH::Vector3f position {};
		MATH::Vector3f direction {};
	};

	struct SourcePose {
		ComponentHandle<AudioComponent> source {};
		uint64_t body = 0;
		MATH::Vector3f position {};
	};

	struct ListenerFrame {
		std::optional<ListenerPose> pose {};
	};

	struct SourceFrame {
		std::vector<SourcePose> poses {};
	};

	struct AudioSpatialFrame {
		ListenerFrame listener {};
		SourceFrame sources {};
	};

	class AudioListenerGatherSystem final : public System {
	public:
		AudioListenerGatherSystem(const ComponentManager& components, std::shared_ptr<AudioSpatialFrame> frame)
			: mFrame(std::move(frame)) {
			mName = "AudioListenerGatherSystem";
			setPhases({ SystemPhase::LateUpdate });
			mPriority = audioPriority;
			mPreferInline = true;
			mValidateAccess = true;
			mReads.insert(components.getComponentType<AudioListenerComponent>());
			mReads.insert(components.getComponentType<TransformComponent>());
			mReads.insert(components.getComponentType<ReverbZoneComponent>());
			writesResource<ListenerFrame>();
		}

		void onLateUpdate(World& world, CommandBuffer&, std::chrono::duration<double>) override {
			auto& listener = writeResource(mFrame->listener).pose;
			listener.reset();
			auto& components = *world.getComponentManager();
			components.forEachSparse<Read<AudioListenerComponent>>([&](Entity entity, const AudioListenerComponent& audio) {
				const auto id = entity.getUniqueId().value();
				if (!audio.obj.get().getIsActive()
					|| (listener && (listener->priority > audio.priority || (listener->priority == audio.priority && listener->id <= id)))) {
					return;
				}
				if (const auto* transform = std::as_const(components).tryGetComponent<TransformComponent>(entity)) {
					const auto rotation = transform->getWorldRotation();
					listener = ListenerPose { static_cast<uint64_t>(id), audio.priority, rotation * MATH::Vector3f::Up, 0.f,
						transform->getWorldPosition(), rotation * (-MATH::Vector3f::Forward) };
				}
			});
			if (!listener) {
				return;
			}
			int priority = std::numeric_limits<int>::lowest();
			components.forEachSparse<Read<ReverbZoneComponent>>([&](Entity entity, const ReverbZoneComponent& zone) {
				const auto rank = zone.getDescriptor().Priority;
				if (!zone.obj.get().getIsActive() || rank < priority) {
					return;
				}
				if (const auto* transform = std::as_const(components).tryGetComponent<TransformComponent>(entity)) {
					const auto distance = (transform->getWorldPosition() - listener->position).magnitude();
					if (distance >= zone.getDescriptor().Radius) {
						return;
					}
					const auto wet = zone.wetAt(distance);
					listener->wet = rank > priority ? wet : std::max(listener->wet, wet);
					priority = rank;
				}
			});
		}

	private:
		std::shared_ptr<AudioSpatialFrame> mFrame;
	};

	class AudioSourceGatherSystem final : public System {
	public:
		AudioSourceGatherSystem(const ComponentManager& components, std::shared_ptr<AudioSpatialFrame> frame)
			: mFrame(std::move(frame)) {
			mName = "AudioSourceGatherSystem";
			setPhases({ SystemPhase::LateUpdate });
			mPriority = audioPriority;
			mPreferInline = true;
			mValidateAccess = true;
			mReads.insert(components.getComponentType<AudioComponent>());
			mReads.insert(components.getComponentType<TransformComponent>());
#if USE_PHYSICS_3D
			mReads.insert(components.getComponentType<Physics3DComponent>());
#endif
			writesResource<SourceFrame>();
		}

		void onLateUpdate(World& world, CommandBuffer&, std::chrono::duration<double>) override {
			auto& poses = writeResource(mFrame->sources).poses;
			poses.clear();
			auto& components = *world.getComponentManager();
			components.forEachSparse<Read<AudioComponent>>([&](Entity entity, const AudioComponent& audio) {
				if (!audio.res || !audio.res->id || !audio.getIs3D() || !audio.obj.get().getIsActive()) {
					return;
				}
				uint64_t body = 0;
#if USE_PHYSICS_3D
				if (audio.res->data.occlusion) {
					if (const auto* physics = std::as_const(components).tryGetComponent<Physics3DComponent>(entity))
						body = physics->simulationId();
				}
#endif
				if (const auto* transform = std::as_const(components).tryGetComponent<TransformComponent>(entity)) {
					poses.push_back(SourcePose { components.getComponentHandle<AudioComponent>(entity), body, transform->getWorldPosition() });
				}
			});
		}

	private:
		std::shared_ptr<AudioSpatialFrame> mFrame;
	};

	class AudioSystem final : public System {
	public:
		AudioSystem(const ComponentManager& components, std::shared_ptr<AudioSpatialFrame> frame)
			: mFrame(std::move(frame)) {
			mName = "AudioSystem";
			setPhases({ SystemPhase::LateUpdate });
			mPriority = audioPriority;
			mExclusiveBatch = true;
			mValidateAccess = true;
			mReads.insert(components.getComponentType<AudioComponent>());
			mReads.insert(components.getComponentType<TransformComponent>());
			readsResource<ListenerFrame>();
			readsResource<SourceFrame>();
			writesResource<AUDIO::AudioManagerAL>();
			runAfter("AudioListenerGatherSystem");
			runAfter("AudioSourceGatherSystem");
		}

		void onLateUpdate(World& world, CommandBuffer&, std::chrono::duration<double> dt) override {
			const auto& listener = readResource(mFrame->listener).pose;
			const auto& sources = readResource(mFrame->sources).poses;
			if (!listener && sources.empty() && !UTILS::ServiceManager::Check<AUDIO::AudioManagerAL>()) {
				return;
			}
			const auto& components = *world.getComponentManager();
			auto& manager = writeResource(AUDIO::AudioManagerAL::GetInstance());
			const float seconds = static_cast<float>(dt.count());
			const float alpha = 1.f - std::exp(-std::clamp(seconds, 0.f, .25f) * 12.f);
			if (listener) {
				manager.setListenerPos(listener->position, listener->direction);
				manager.setListenerUp(listener->up);
				manager.setListenerVelocity(
					mPrevious && mPrevious->id == listener->id ? velocity(listener->position - mPrevious->position, seconds) : MATH::Vector3f {});
			}
			else if (mPrevious) {
				manager.setListenerVelocity({});
				manager.setListenerPos({}, -MATH::Vector3f::Forward);
				manager.setListenerUp(MATH::Vector3f::Up);
			}
			mPrevious = listener;
			const float target = listener ? listener->wet : 0.f;
			mWet += (target - mWet) * alpha;
			if (std::abs(target - mWet) < .0001f) {
				mWet = target;
			}
			manager.setReverb(mWet);
			auto& events = AUDIO::AudioEvents::instance();
			events.update();
			mOccludable.clear();
			for (const auto& pose : sources) {
				const auto* audio = components.resolveComponent(pose.source);
				if (!audio || !audio->res) {
					continue;
				}
				auto& source = *audio->res;
				manager.setSourceVelocity(source, source.hasPosition ? velocity(pose.position - source.position, seconds) : MATH::Vector3f {});
				source.hasPosition = true;
				source.position = pose.position;
				manager.setSourcePos(source, pose.position);
				if (source.data.occlusion) {
					mOccludable.push_back({ &source, pose.body });
				}
			}
			for (const auto& event : events.events()) {
				if (event.follow && event.voice->data.is3D) {
					auto& source = *event.voice;
					manager.setSourceVelocity(
						source, source.hasPosition ? velocity(source.position - source.previousPosition, seconds) : MATH::Vector3f {});
					source.hasPosition = true;
				}
				if (event.voice->data.is3D && event.voice->data.occlusion) {
					mOccludable.push_back({ event.voice.get(), 0 });
				}
			}
			if (!mOccludable.empty()) {
				updateObstacles(world, listener, manager, alpha);
			}
			manager.updateSpatialAudio();
		}

	private:
		struct Emitter {
			AUDIO::SoundResource* source = nullptr;
			uint64_t body = 0;
		};
		void updateObstacles(World& world, const std::optional<ListenerPose>& listener, AUDIO::AudioManagerAL& manager, float alpha) {
			bool enabled = false;
#if USE_PHYSICS_3D
			if (listener && UTILS::ServiceManager::Check<SCENE_SYSTEM::SceneManager>()) {
				auto& scenes = UTILS::ServiceManager::Get<SCENE_SYSTEM::SceneManager>();
				if (scenes.hasCurrentScene() && &scenes.getCurrentScene().getWorld() == &world) {
					if (auto physics = scenes.getCurrentScene().physics3dShared()) {
						enabled = true;
						const auto count = std::min<size_t>(8, mOccludable.size());
						for (size_t i = 0; i < count; ++i) {
							auto& emitter = mOccludable[mRayIndex++ % mOccludable.size()];
							PHYSICS::QUERY::Filter filter;
							filter.ignore = emitter.body;
							const auto delta = emitter.source->position - listener->position;
							emitter.source->blocked
								= delta.magnitude() > .001f && PHYSICS::QUERY::raycast(*physics, listener->position, delta, filter);
						}
					}
				}
			}
#endif
			for (auto& emitter : mOccludable) {
				auto& source = *emitter.source;
				if (!enabled) {
					source.blocked = false;
				}
				float target = source.blocked ? 1.f : 0.f;
				float next = source.obstruction + alpha * (target - source.obstruction);
				if (std::abs(next - target) < .0001f) {
					next = target;
				}
				if (source.obstruction != next) {
					manager.setObstruction(source, next);
				}
			}
		}
		std::vector<Emitter> mOccludable {};
		size_t mRayIndex = 0;
		std::optional<ListenerPose> mPrevious {};
		float mWet = 0.f;
		std::shared_ptr<const AudioSpatialFrame> mFrame;
	};
}

void registerAudioSystems(SystemManager& systems) {
	auto frame = std::make_shared<AudioSpatialFrame>();
	const auto& components = *systems.getComponentManager();
	systems.registerSystem<AudioListenerGatherSystem>(components, frame);
	systems.registerSystem<AudioSourceGatherSystem>(components, frame);
	systems.registerSystem<AudioSystem>(components, std::move(frame));
}
}
