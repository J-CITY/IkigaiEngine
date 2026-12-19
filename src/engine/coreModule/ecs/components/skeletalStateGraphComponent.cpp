#include "skeletalStateGraphComponent.h"
#include "arenaCombatComponent.h"
#include "coreModule/ecs/componentReference.inl"
#include "coreModule/testHooks.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/skeletonStateGraphManager.h"
#include "skeletalAnimationComponent.h"
#include "skeletalComponent.h"
#include "skeletalDynamicsComponent.h"
#include "skeletalModule/motionMatchingPlayer.h"
#include "transform.h"
#include "variableContextComponent.h"
#if USE_PHYSICS_3D
#include "characterMotorComponent.h"
#include "sceneModule/scene.h"
#endif
#include <cmath>
#include <iostream>

namespace IKIGAI::ECS {
#if USE_PHYSICS_3D
namespace {
	std::shared_ptr<SKELETON::MOTION::Player> loadPlayer(
		const MotionMatchingDescriptor& config, const std::shared_ptr<SKELETON::Skeleton>& rig, float units, std::span<const std::string> filters) {
		using namespace SKELETON::MOTION;
		const auto read = [](const std::string& path) {
			auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getFile(path);
			if (!file || !file->isValid()) {
				throw std::runtime_error("Missing motion resource: " + path);
			}
			return file->read();
		};
		if (config.Database.ends_with(".json")) {
			auto player = std::make_shared<Player>(rig, config.Database, read, filters, units);
			std::cout << "Motion Matching loaded " << player->clipCount() << " clips from " << config.Database << std::endl;
			return player;
		}
		const auto directory = config.Database.substr(0, config.Database.find_last_of('/') + 1);
		std::vector<Source> sources;
		for (const auto& clip : config.Clips) {
			if (!clip.File.ends_with(".ikanim") || clip.File.find_first_of("/\\:") != std::string::npos) {
				throw std::runtime_error("Expected IKAN filename: " + clip.File);
			}
			sources.push_back({ clip.File, clip.Role, clip.Speed, read(directory + clip.File) });
		}
		const std::array joints { rig->findJointIndex(config.LeftFoot), rig->findJointIndex(config.RightFoot), rig->findJointIndex(config.Pelvis) };
		const auto bytes = read(config.Database);
		auto player = std::make_shared<Player>(rig, bytes, sources, joints, units);
		std::cout << "Motion Matching loaded " << sources.size() << " clips from " << config.Database << std::endl;
		return player;
	}
}
#endif
SkeletalStateGraphComponent::SkeletalStateGraphComponent(UTILS::Ref<Object> o)
	: ComponentBase(o) {
	__NAME__ = "SkeletalStateGraphComponent";
	settings.Type = GetType<SkeletalStateGraphComponent>();
}
SkeletalStateGraphComponent::SkeletalStateGraphComponent(UTILS::Ref<Object> o, const ComponentBase::Descriptor& d)
	: SkeletalStateGraphComponent(o) {
	settings = static_cast<const Descriptor&>(d);
}
void SkeletalStateGraphComponent::onDisable() {
	motionWarp.cancel();
	if (playbackTarget) {
		static_cast<SkeletalAnimationComponent*>(playbackTarget.get())->releasePlayback(*this);
	}
	playbackTarget = nullptr;
	instance.reset();
	matching.reset();
	matchingElapsed = 0.f;
	environment.reset();
	bindings.clear();
	modifiers = {};
	poseElapsed = 0.f;
	poseInterval = 0.f;
	boundContext = nullptr;
	lastTick = 0;
}
void SkeletalStateGraphComponent::onDestroy() {
	onDisable();
}
void SkeletalStateGraphComponent::update(SCENE_SYSTEM::Scene& scene, float dt, bool updatePose) {
	if (settings.Graph.empty()) {
		return;
	}
	auto animator = Resolve<SkeletalAnimationComponent>(scene, settings.Animator);
	auto context = Resolve<VariableContextComponent>(scene, settings.Context);
	if (!animator || !context) {
		std::cerr << "State graph context/animator reference is missing on " << obj->getName() << std::endl;
		return;
	}
	auto resource = RESOURCES::ServiceManager::Get<RESOURCES::SkeletonStateGraphLoader>().loadResource(settings.Graph);
	if (!resource || !resource->definition) {
		std::cerr << "State graph component requires a compiled graph: " << settings.Graph << std::endl;
		return;
	}
	bool resetDynamics = !instance;
	if (!instance) {
		auto skeleton = animator->obj->getComponent<SkeletalComponent>();
		if (!skeleton || !skeleton->getSkeleton()) {
			std::cerr << "State graph animator has no skeleton on " << obj->getName() << std::endl;
			return;
		}
		environment = std::make_shared<UTILS::Environment>();
		// The instance keeps the loader resource alive (the loader cache is weak).
		// The owner validates context bindings before publishing a new definition.
		instance = std::make_shared<SKELETON::SkeletalStateGraphInstance>(skeleton->getSkeleton(), resource, environment);
		instance->setReloadPolicy(SKELETON::SkeletalStateGraphInstance::ReloadPolicy::OwnerValidated);
#if USE_PHYSICS_3D
		if (!settings.MotionMatching.Database.empty()) {
			try {
				if (settings.ApplyRootMotion) {
					throw std::runtime_error("Ground motion matching requires motor-driven displacement");
				}
				if (!Resolve<CharacterMotorComponent>(scene, settings.MotionMatching.Motor)) {
					throw std::runtime_error("Missing motion matching motor");
				}
				matching = loadPlayer(settings.MotionMatching, skeleton->getSkeleton(), instance->runtime()->ir().rig.unitsToMeters,
					instance->runtime()->ir().motionFilters);
			} catch (const std::exception& e) {
				std::cerr << "Motion Matching disabled on " << obj->getName() << ": " << e.what() << std::endl;
			}
		}
#endif
		revision = resource->revision;
	}
	auto compileBindings = [&](const std::vector<SKELETON::StateGraphParameter>& parameters, UTILS::Environment& schema) {
		std::vector<Binding> candidate;
		for (const auto& parameter : parameters) {
			const auto& name = parameter.name;
			const auto expected = std::visit([](auto value) { return DATA::typeOf(DATA::Value(value)); }, parameter.defaultValue);
			schema.declare(name, parameter.defaultValue, parameter.trigger);
			if (!settings.Bindings.contains(name)) {
				throw std::runtime_error("Unbound graph parameter: " + name);
			}
			const auto slot = context->slot(settings.Bindings.at(name));
			if (context->type(slot) != expected) {
				throw std::runtime_error("Graph binding type mismatch: " + name);
			}
			candidate.push_back({ slot, schema.slot(name), expected });
		}
		return candidate;
	};
	const auto bindModifiers = [&](const SKELETON::StateGraphIR& graph) {
		if (settings.PoseModifiers.empty()) {
			return PoseModifiers {};
		}
		auto skeleton = animator->obj->getComponent<SkeletalComponent>();
		return PoseModifiers(settings.PoseModifiers, *context, skeleton ? skeleton->getSkeleton() : nullptr, graph);
	};
	if (resource->revision != revision && !instance->runtime()->activeState().lockTransitions) {
		try {
			auto schema = *environment;
			auto candidate = compileBindings(resource->definition->parameters, schema);
			auto candidateModifiers = bindModifiers(resource->definition->ir);
#if USE_PHYSICS_3D
			auto candidateMatching = matching;
			if (settings.MotionMatching.Database.ends_with(".json") && !settings.ApplyRootMotion) {
				const auto& graph = resource->definition->ir;
				candidateMatching = loadPlayer(settings.MotionMatching, animator->obj->getComponent<SkeletalComponent>()->getSkeleton(),
					graph.rig.unitsToMeters, graph.motionFilters);
			}
#endif
			std::string error;
			if (!instance->runtime()->replace(resource->definition, error)) {
				throw std::runtime_error(error);
			}
			bindings = std::move(candidate);
			modifiers = std::move(candidateModifiers);
#if USE_PHYSICS_3D
			matching = std::move(candidateMatching);
#endif
			if (matching) {
				matching->reset();
			}
			matchingElapsed = 0.f;
			resetDynamics = true;
			updatePose = true;
			if (TESTHOOK::stateGraphReloaded) {
				TESTHOOK::stateGraphReloaded(instance->runtime()->state());
			}
		} catch (const std::exception& e) {
			std::cerr << "State graph component reload rejected: " << e.what() << std::endl;
		}
		revision = resource->revision;
	}
	if (!boundContext || boundContext.get() != context.get()) {
		auto schema = *environment;
		bindings = compileBindings(instance->runtime()->parameters(), schema);
		modifiers = bindModifiers(instance->runtime()->ir());
		boundContext = UTILS::WeakPtr<ComponentBase>(static_cast<ComponentBase*>(context.get()));
		lastTick = 0;
	}
	animator->claimPlayback(*this);
	playbackTarget = UTILS::WeakPtr<ComponentBase>(static_cast<ComponentBase*>(animator.get()));
	if (animator->getPlayable() != instance.get()) {
		animator->setPlayable(instance);
	}
	if (paused || context->tick() == lastTick) {
		return;
	}
	for (const auto& b : bindings) {
		const auto& value = context->read(b.context);
		if (auto p = std::get_if<float>(&value)) {
			environment->set(b.parameter, *p);
		}
		else if (auto p = std::get_if<int>(&value)) {
			environment->set(b.parameter, *p);
		}
		else if (auto p = std::get_if<bool>(&value)) {
			environment->set(b.parameter, *p);
		}
	}
	MATH::Vector3f offset {};
	if (!settings.PoseOffset.empty()) {
		offset = std::get<MATH::Vector3f>(context->read(context->slot(settings.PoseOffset)));
		instance->runtime()->setPoseOffset(offset);
	}
	const auto* previousState = &instance->runtime()->activeState();
	const bool poseUpdated = instance->update(dt, updatePose);
	if (previousState != &instance->runtime()->activeState()) {
		motionWarp.cancel();
	}
#if USE_PHYSICS_3D
	if (matching) {
		auto motor = Resolve<CharacterMotorComponent>(scene, settings.MotionMatching.Motor);
		const auto& state = instance->runtime()->activeState();
		bool releasing = false;
#if USE_AI
		if (motor && motor->motionStep.owner == CharacterMotionOwner::Traversal) {
			auto actor = motor->obj->getComponent<ArenaCombatComponent>();
			releasing = actor && (actor->activity.autoTraversal || actor->activity.atLedge() || actor->activity.phase == ArenaPhase::Slide);
		}
#endif
		if (!motor || !motor->initialized || !motor->obj->getIsActive() || (motor->motionStep.owner != CharacterMotionOwner::Motor && !releasing)
			|| motor->motionStep.result == CharacterMotionResult::Reset || settings.ApplyRootMotion) {
			matching->reset();
			matchingElapsed = 0.f;
		}
		else if (releasing || (matching->profiled() ? !state.matching : (!motor->motor.grounded || state.lockTransitions))) {
			matchingElapsed += dt;
			if (poseUpdated) {
				matching->releaseTo(instance->editablePose(), matchingElapsed);
				matchingElapsed = 0.f;
			}
		}
		else {
			matchingElapsed += dt;
			if (poseUpdated) {
				SKELETON::MOTION::Input input { motor->motor.velocity, motor->wish, motor->heading, motor->desiredHeading, motor->fixedDt };
				input.filter = state.matching ? state.matching->filter : 0;
				input.origin = motor->motor.capsule.feet;
				input.sweep = [&](MATH::Vector3f start, MATH::Vector3f delta) {
					auto shape = motor->motor.capsule;
					shape.feet += start;
					auto hit = PHYSICS::CHARACTER::sweep(scene.physics3d(), shape, delta, motor->motor.filter);
					return hit ? hit.fraction : 1.f;
				};
				auto& pose = instance->editablePose();
				const auto& rig = instance->runtime()->ir().rig;
				const bool offsetRoot = state.applyPoseOffset && rig.rootJoint >= 0 && rig.rootJoint < int(pose.numKeyframes);
				// The graph has already added the visual offset to the fallback pose.
				// Keep it out of the first query and the crossfade source.
				if (!matching->active() && offsetRoot) {
					pose.keyframes[rig.rootJoint].translation -= offset / rig.unitsToMeters;
				}
				pose = matching->update(input, matchingElapsed, pose);
				matchingElapsed = 0.f;
				if (offsetRoot) {
					pose.keyframes[rig.rootJoint].translation += offset / rig.unitsToMeters;
				}
			}
		}
	}
#endif
	if (poseUpdated) {
#if USE_AI && USE_PHYSICS_3D
		if (auto fighter = context->obj->getComponent<ArenaCombatComponent>()) {
			if (auto skeleton = animator->obj->getComponent<SkeletalComponent>()) {
				auto& arenaPose = instance->editablePose();
				const auto& rig = skeleton->getSkeleton();
				fighter->applyPose(rig, arenaPose, std::max(dt, poseElapsed));
				if (fighter->worldEnabled) {
					// Older UE packs contain animated joint stretch on stops and dodges.
					// This mannequin drives a rigid skeleton. Keep the authored bind
					// scale before dynamics, contacts and the active ragdoll sample it.
					for (size_t i = 0; i < arenaPose.numKeyframes; ++i) {
						arenaPose.keyframes[i].scale = rig->joints()[i].bindPose.scale;
					}
				}
			}
		}
#endif
		if (auto dynamics = animator->obj->getComponent<SkeletalDynamicsComponent>()) {
			dynamics->update(scene, instance->editablePose(), instance->runtime()->ir().rig.unitsToMeters, std::max(dt, poseElapsed),
				matching ? matching->contactMask() : std::nullopt, resetDynamics);
		}
		if (!modifiers.empty()) {
			if (auto transform = animator->obj->getTransform()) {
				modifiers.apply(scene, *context, *instance->runtime(), transform->getWorldMatrix(), instance->editablePose());
			}
		}
#if USE_AI && USE_PHYSICS_3D
		if (auto fighter = context->obj->getComponent<ArenaCombatComponent>()) {
			fighter->updateContacts(instance->editablePose());
		}
#endif
		poseElapsed = poseInterval > 0.f && poseElapsed >= poseInterval ? std::fmod(poseElapsed, poseInterval) : 0.f;
	}
#if USE_PHYSICS_3D
	if (settings.ApplyRootMotion) {
		const auto& motion = instance->rootMotion();
		if (motion.valid) {
			if (TESTHOOK::rootMotionSampled) {
				TESTHOOK::rootMotionSampled(motion);
			}
			if (auto motor = Resolve<CharacterMotorComponent>(scene, settings.RootMotionMotor)) {
				// Character.FixedUpdate already ran. Only the motor commits displacement on the next tick.
				if (!motor->initialized || !motor->obj->getIsActive() || motor->motionStep.owner == CharacterMotionOwner::Ragdoll
					|| motor->motionStep.owner == CharacterMotionOwner::Traversal || motor->motionStep.owner == CharacterMotionOwner::Climbing
					|| motor->motionStep.result == CharacterMotionResult::Reset) {
					motionWarp.cancel();
				}
				else {
					motor->queueRootMotion(*this, motion.translationDeltaMeters, dt, instance->runtime()->clockTime());
				}
			}
		}
	}
#endif
	lastTick = context->tick();
}
}

#include "coreModule/ecs/componentCatalog.h"
namespace {
[[maybe_unused]] const bool kRegisterComponents = [] {
	IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::SkeletalStateGraphComponent>();
	return true;
}();
}
