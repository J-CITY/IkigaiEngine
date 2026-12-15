#include "skeletalStateGraphComponent.h"
#include "coreModule/ecs/componentReference.inl"
#include "coreModule/testHooks.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/skeletonStateGraphManager.h"
#include "skeletalAnimationComponent.h"
#include "skeletalComponent.h"
#include "transform.h"
#include "variableContextComponent.h"
#if USE_PHYSICS_3D
#include "characterMotorComponent.h"
#include "coreModule/ecs/systems/ragdollSystem.h"
#include "sceneModule/scene.h"
#endif
#include <cmath>
#include <iostream>

namespace IKIGAI::ECS {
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
			std::string error;
			if (!instance->runtime()->replace(resource->definition, error)) {
				throw std::runtime_error(error);
			}
			bindings = std::move(candidate);
			modifiers = std::move(candidateModifiers);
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
	if (!settings.PoseOffset.empty()) {
		instance->runtime()->setPoseOffset(std::get<MATH::Vector3f>(context->read(context->slot(settings.PoseOffset))));
	}
	const auto* previousState = &instance->runtime()->activeState();
	const bool poseUpdated = instance->update(dt, updatePose);
	if (previousState != &instance->runtime()->activeState()) {
		motionWarp.cancel();
	}
	if (poseUpdated) {
		if (!modifiers.empty()) {
			if (auto transform = animator->obj->getTransform()) {
				modifiers.apply(scene, *context, *instance->runtime(), transform->getWorldMatrix(), instance->editablePose());
			}
		}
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
				if (RagdollSystem::controlsMotor(scene, *motor)) {
					motionWarp.cancel();
					lastTick = context->tick();
					return;
				}
				auto& capsule = motor->motor.capsule;
				const bool warping = motionWarp.active();
				const auto step = motionWarp.advance(capsule.feet, motor->heading, motion.translationDeltaMeters, dt);
				if (warping && !PHYSICS::CHARACTER::clearPath(scene.physics3d(), capsule, capsule.feet + step.translation)) {
					motionWarp.cancel();
				}
				else {
					capsule.feet += step.translation;
					motor->heading = step.headingDegrees;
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
