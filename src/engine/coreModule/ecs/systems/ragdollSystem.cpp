#include "ragdollSystem.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/componentReference.inl"
#include "coreModule/ecs/components/characterMotorComponent.h"
#include "coreModule/ecs/components/modelRenderer.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/ragdollComponent.h"
#include "coreModule/ecs/components/skeletalAnimationComponent.h"
#include "coreModule/ecs/components/skeletalComponent.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "sceneModule/scene.h"
#include "skeletalModule/animationBlend.h"
#include "skeletalModule/animationCodec.h"
#include "skeletalModule/animationInstance.h"
#include "skeletalModule/characterAnimation.h"

namespace IKIGAI::ECS {
namespace {
	using Frame = SKELETON::RagdollFrame;
	bool needsAnimation(const RagdollComponent::Descriptor& settings, const SKELETON::RagdollDefinition& definition) {
		return settings.DriveFrequencyHz != 0 || settings.PhysicsBlend != 1
			|| std::ranges::any_of(definition.segments, [](const auto& segment) { return segment.physicsWeight < 1; });
	}
	void setRoot(Object& object, Frame root) {
		if (auto parent = object.getParent()) {
			root.position = MATH::Matrix4f::Inverse(parent->tryGetTransform()->getWorldMatrix()) * root.position;
			root.rotation = MATH::QuaternionF::Conjugate(parent->tryGetTransform()->getWorldRotation()) * root.rotation;
		}
		object.tryGetTransform()->setLocalPosition(root.position);
		object.tryGetTransform()->setLocalRotation(root.rotation);
	}
	Frame frame(Object& object) {
		return { object.tryGetTransform()->getWorldPosition(), object.tryGetTransform()->getWorldRotation() };
	}
	void compatible(const SKELETON::Skeleton& a, const SKELETON::Skeleton& b) {
		if (a.joints().size() != b.joints().size()) {
			throw std::runtime_error("Ragdoll skeleton size mismatch");
		}
		for (std::size_t index = 0; index < a.joints().size(); ++index) {
			const auto& left = a.joints()[index];
			const auto& right = b.joints()[index];
			if (left.name != right.name || left.parentIndex != right.parentIndex
				|| (left.bindPose.translation - right.bindPose.translation).magnitude() > .001f
				|| (left.bindPose.scale - right.bindPose.scale).magnitude() > .001f
				|| std::abs(MATH::QuaternionF::Dot(left.bindPose.rotation, right.bindPose.rotation)) < .999f) {
				throw std::runtime_error("Ragdoll skeleton bind mismatch at " + left.name);
			}
			for (int element = 0; element < 16; ++element) {
				if (std::abs(left.offsetTransform.getData()[element] - right.offsetTransform.getData()[element]) > .001f) {
					throw std::runtime_error("Ragdoll inverse-bind mismatch at " + left.name);
				}
			}
		}
	}
}
bool RagdollSystem::controlsMotor(SCENE_SYSTEM::Scene& scene, CharacterMotorComponent& motor) {
	if (auto ragdoll = motor.obj->getComponent<RagdollComponent>(); ragdoll && ragdoll->state() == RagdollState::Simulated) {
		return true;
	}
	if (!motor.settings.Visual.empty()) {
		if (auto visual = Resolve<TransformComponent>(scene, motor.settings.Visual)) {
			if (auto ragdoll = visual->obj->getComponent<RagdollComponent>()) {
				return ragdoll->state() == RagdollState::Simulated;
			}
		}
	}
	return false;
}
void RagdollSystem::balanceMotor(SCENE_SYSTEM::Scene& scene, CharacterMotorComponent& motor, float dt) {
	if (motor.settings.Visual.empty()) {
		return;
	}
	auto visual = Resolve<TransformComponent>(scene, motor.settings.Visual);
	if (!visual) {
		return;
	}
	auto rag = visual->obj->getComponent<RagdollComponent>();
	if (!rag || rag->state() != RagdollState::Active || rag->mActivateRequested || rag->mResetRequested) {
		return;
	}
	const bool stationary = motor.wish.squareMagnitude() < .01f && std::abs(motor.turnRate) < 30.f && !motor.jumpAccepted && !motor.landed;
	rag->mInstance->balance().advance(scene.physics3d(), motor.motor, stationary, dt);
}
void RagdollSystem::beforePhysics(SCENE_SYSTEM::Scene& scene, float dt) {
	for (auto& object : scene.getObjects()) {
		auto component = object->getComponent<RagdollComponent>();
		if (!component) {
			continue;
		}
		auto& c = *component;
		if (!object->getIsActive()) {
			c.onDisable();
			continue;
		}
		c.mFixedDt = dt;
		c.mRemainder = std::max(0.f, c.mRemainder - dt);
		if (!c.mStarted) {
			c.mActivateRequested |= c.settings.StartSimulated;
			c.mStarted = true;
		}
		if (c.mResetRequested) {
			c.release();
			continue;
		}
		if (c.settings.Definition.empty()) {
			if (c.mActivateRequested) {
				throw std::runtime_error("Ragdoll Definition is empty");
			}
			c.release();
			continue;
		}
		auto resource = RESOURCES::ServiceManager::Get<RESOURCES::RagdollLoader>().loadResource(c.settings.Definition);
		if (!resource || !resource->definition) {
			throw std::runtime_error("Ragdoll resource has no definition");
		}
		auto skeleton = object->getComponent<SkeletalComponent>();
		if (!skeleton || !skeleton->getSkeleton()) {
			throw std::runtime_error("Ragdoll requires SkeletalComponent");
		}
		if (c.mResource != resource || c.mRevision != resource->revision || c.mLoadedPath != c.settings.Definition) {
			try {
				compatible(*skeleton->getSkeleton(), *resource->definition->skeleton);
			} catch (const std::exception& error) {
				if (!c.mDefinition || c.mLoadedPath != c.settings.Definition) {
					throw;
				}
				c.mLastError = error.what();
				c.mRevision = resource->revision;
				continue;
			}
			// A valid resource replacement resets simulation at the next fixed boundary.
			const bool activate = c.mActivateRequested;
			auto impulses = std::move(c.mImpulses);
			if (c.mDefinition) {
				c.release();
			}
			c.mImpulses = std::move(impulses);
			c.mActivateRequested = activate;
			std::vector<std::shared_ptr<SKELETON::IAnimationPlayable>> getUps;
			for (const auto& path : c.settings.GetUpClips) {
				auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getFile(path);
				if (!file || !file->isValid()) {
					throw std::runtime_error("Missing get-up clip " + path);
				}
				const auto rig = skeleton->getSkeleton();
				auto animation = std::make_shared<SKELETON::Animation>(SKELETON::decodeAnimation(file->read(), *rig));
				auto sample = std::make_shared<SKELETON::AnimSample>(rig, animation);
				const float duration = c.settings.GetUpDuration > 0 ? c.settings.GetUpDuration : sample->duration();
				if (!(sample->duration() > 0 && c.settings.RecoveryBlend > 0 && duration > 2 * c.settings.RecoveryBlend)) {
					throw std::runtime_error("Invalid get-up blend duration");
				}
				sample->setLooping(false);
				getUps.push_back(std::move(sample));
			}
			c.mGetUpClips = std::move(getUps);
			c.mResource = resource;
			c.mDefinition = resource->definition;
			c.mLastError.clear();
			c.mRevision = resource->revision;
			c.mLoadedPath = c.settings.Definition;
		}
		compatible(*skeleton->getSkeleton(), *c.mDefinition->skeleton);
		// Active tracking owns the pose only. A fall hands the very same bodies,
		// including velocities and contacts, to the free simulation.
		if (c.mActive && c.mActivateRequested) {
			c.mInstance->stopFollowing();
			c.mActive = false;
			c.mSavedLocalPosition = object->tryGetTransform()->getLocalPosition();
			c.mSavedLocalRotation = object->tryGetTransform()->getLocalRotation();
			c.mSavedMotorPosition = c.mCurrentRoot.position;
		}
		const float window = c.settings.ActiveSecondsAfterImpulse;
		if (window > 0 && c.state() != RagdollState::Simulated && !c.mActivateRequested) {
			if (!c.mImpulses.empty() || c.mPush.squareMagnitude() > 0) {
				c.mActiveRemaining = window;
			}
			else {
				c.mActiveRemaining = std::max(0.f, c.mActiveRemaining - dt);
			}
			// Pose history is still recorded after animation. A new impact
			// can inherit both pose and velocity without idle physics bodies.
			if (!c.mActive && (c.mActiveRemaining <= 0 || !c.mSamples)) {
				continue;
			}
		}
		bool follow = false;
		if (c.settings.Active.FrequencyHz > 0 && c.state() != RagdollState::Simulated && !c.mTimelinePose && c.mSamples) {
			auto motor = Resolve<CharacterMotorComponent>(scene, c.settings.Motor);
			if (!motor) {
				throw std::runtime_error("Active ragdoll motor is missing");
			}
			follow = (window == 0 || c.mActiveRemaining > 0) && motor->initialized && motor->obj->getIsActive()
				&& motor->motionStep.owner == CharacterMotionOwner::Motor && motor->motionStep.result != CharacterMotionResult::Reset;
		}
		if (window > 0 && !follow && !c.mActive && !c.mActivateRequested && c.state() == RagdollState::Animated) {
			// The motor may have handed off to traversal since the hit.
			c.mImpulses.clear();
			c.mPush = {};
			c.mActiveRemaining = 0;
			continue;
		}
		if (c.mActive && !follow) {
			c.release(true);
			continue;
		}
		if ((c.mActivateRequested || follow) && c.state() == RagdollState::Animated) {
			if (object->getComponent<Physics3DComponent>()) {
				throw std::runtime_error("Ragdoll and rigid body cannot drive the same transform");
			}
			const auto scale = object->tryGetTransform()->getWorldScale();
			const float units = c.mDefinition->unitsToMeters;
			if ((scale - MATH::Vector3f { units, units, units }).magnitude() > .0001f) {
				throw std::runtime_error("Ragdoll visual world scale must equal UnitsToMeters on every axis");
			}
			for (auto parent = object->getParent(); parent; parent = parent->getParent()) {
				if ((parent->tryGetTransform()->getWorldScale() - MATH::Vector3f { 1, 1, 1 }).magnitude() > .0001f) {
					throw std::runtime_error("Ragdoll ancestors require unit scale");
				}
			}
			auto motor
				= c.settings.Motor.empty() ? UTILS::WeakPtr<CharacterMotorComponent> {} : Resolve<CharacterMotorComponent>(scene, c.settings.Motor);
			if (!c.settings.Motor.empty() && !motor) {
				throw std::runtime_error("Ragdoll Motor reference is missing");
			}
			if (motor && motor->obj.get().getID() != object->getID()) {
				auto visual = Resolve<TransformComponent>(scene, motor->settings.Visual);
				if (!visual || visual->obj.get().getID() != object->getID()) {
					throw std::runtime_error("Ragdoll Motor must drive this visual");
				}
			}
			SKELETON::Pose pose {};
			auto root = frame(*object);
			if (c.mSamples) {
				pose = c.mCurrentPose;
				root = c.mCurrentRoot;
			}
			else if (auto animator = object->getComponent<SkeletalAnimationComponent>(); animator && animator->getPlayable()) {
				pose = *animator->getPlayable()->getPose();
			}
			else {
				pose.numKeyframes = static_cast<std::uint32_t>(skeleton->getSkeleton()->joints().size());
				for (std::size_t index = 0; index < pose.numKeyframes; ++index) {
					pose.keyframes[index] = skeleton->getSkeleton()->joints()[index].bindPose;
				}
			}
			auto instance = std::make_shared<SKELETON::RagdollInstance>(c.mDefinition);
			c.mCurrentPose = pose;
			instance->activate(scene.physics3dShared(), pose, root, c.mSamples > 1 ? &c.mPreviousPose : nullptr,
				c.mSamples > 1 ? &c.mPreviousRoot : nullptr, c.mTimelinePose ? c.mTimelineSampleDt : dt);
			c.mSavedLocalPosition = object->tryGetTransform()->getLocalPosition();
			c.mSavedLocalRotation = object->tryGetTransform()->getLocalRotation();
			if (motor) {
				c.mMotor = UTILS::WeakPtr<ComponentBase>(motor.get());
				c.mSavedMotorPosition = motor->initialized ? motor->motor.capsule.feet : motor->obj->tryGetTransform()->getWorldPosition();
			}
			// Retain the last animated pose until the fixed step has built the bodies.
			if (c.mTimelinePose) {
				skeleton->clearPoseOverride(c.mTimelinePose);
				c.clearTimelinePose(c.mTimelinePose);
			}
			skeleton->setPoseOverride(instance);
			c.mInstance = std::move(instance);
			c.mActive = follow && !c.mActivateRequested;
			c.mRemainder = 0;
		}
		c.mActivateRequested = false;
		// The capsule changes vertical speed instantly at takeoff and landing.
		// Allow the bounded body drives to catch up unless a real push intervenes.
		if (c.mActive && c.settings.JumpLandingGrace > 0 && c.mMotor) {
			const auto& motor = static_cast<const CharacterMotorComponent&>(*c.mMotor);
			if (c.mPush.squareMagnitude() > 0 || !c.mImpulses.empty()) {
				c.mJumpGraceRemaining = 0.f;
			}
			else if (motor.jumpAccepted) {
				c.mJumpGraceRemaining = c.settings.JumpLandingGrace;
			}
			else if (motor.motor.grounded && !motor.landed) {
				c.mJumpGraceRemaining = std::max(0.f, c.mJumpGraceRemaining - dt);
			}
		}
		// Read the post-impact velocity when calculating this tick's damping.
		// Delaying that response by one tick makes short pushes depend on the step size.
		if (c.state() != RagdollState::Animated) {
			if (c.mPush.squareMagnitude() > 0) {
				c.mInstance->push(c.mPush);
				c.mPush = {};
			}
			for (const auto& pending : c.mImpulses) {
				c.mInstance->applyImpulse(pending.segment, pending.impulse, pending.point);
			}
		}
		else if (!c.mImpulses.empty()) {
			throw std::runtime_error("Ragdoll impulse requires an active or requested simulation");
		}
		c.mImpulses.clear();
		if (c.state() == RagdollState::Active) {
			auto active = c.settings.Active;
			if (window > 0) {
				active.PhysicsBlend *= std::min(1.f, c.mActiveRemaining / std::min(.16f, window));
			}
			c.mInstance->follow(c.mCurrentPose, c.mCurrentRoot, dt, active);
		}
		if (c.state() == RagdollState::Simulated) {
			float blend = c.settings.PhysicsBlend;
			auto* target = &c.mCurrentPose;
			SKELETON::Pose standing {};
			if (c.mRecovery) {
				const auto& recovery = *c.mRecovery;
				const float time = recovery.elapsed + dt;
				const float transition = c.mGetUp ? c.settings.RecoveryBlend : recovery.duration;
				blend *= 1.f - SKELETON::CHARACTER::smooth(0, transition, time);
				if (c.mGetUp) {
					auto& sample = static_cast<SKELETON::AnimSample&>(*c.mGetUp);
					// Blend on the simulation clock but sample the entire get-up motion.
					sample.seek(time * (sample.duration() / recovery.duration));
					target = sample.getPose();
					if (time > recovery.duration - transition) {
						SKELETON::AnimBlend mixer(skeleton->getSkeleton());
						standing = *mixer.blend(
							target, &c.mCurrentPose, SKELETON::CHARACTER::smooth(recovery.duration - transition, recovery.duration, time));
						target = &standing;
					}
				}
			}
			c.mInstance->drive(*target, dt, c.settings.DriveFrequencyHz, c.settings.DampingRatio, c.settings.MaxTorque, blend);
		}
	}
}
void RagdollSystem::afterPhysics(SCENE_SYSTEM::Scene& scene) {
	for (auto& object : scene.getObjects()) {
		if (auto c = object->getComponent<RagdollComponent>(); object->getIsActive() && c && c->mInstance) {
			c->mInstance->capture(c->mFixedDt);
			if (!c->mInstance->simulated()) {
				c->release();
				continue;
			}
			c->mInstance->interpolate(1);
			if (c->mActive) {
				const auto& config = c->settings.Active;
				if (c->mJumpGraceRemaining <= 0 && c->trackingError() > config.FallDistance) {
					c->mUnbalancedTime += c->mFixedDt;
					if (c->mUnbalancedTime >= config.FallDelay) {
						c->activate();
					}
				}
				else {
					c->mUnbalancedTime = 0;
				}
				continue;
			}
			if (c->mRecovery) {
				auto& recovery = *c->mRecovery;
				recovery.elapsed += c->mFixedDt;
				if (recovery.elapsed >= recovery.duration) {
					const auto landing = c->presentationRoot(c->mInstance->simulationRoot());
					c->mSavedMotorPosition = recovery.feet;
					if (c->mMotor) {
						auto& motor = static_cast<CharacterMotorComponent&>(*c->mMotor);
						motor.heading = motor.desiredHeading = recovery.heading;
						auto root = frame(motor.obj.get());
						root.position = recovery.feet;
						setRoot(motor.obj.get(), root);
					}
					c->release(true);
					setRoot(*object, landing);
					continue;
				}
			}
			setRoot(*object, c->presentationRoot(c->mInstance->simulationRoot()));
		}
	}
}
void RagdollSystem::afterAnimation(SCENE_SYSTEM::Scene& scene, float dt) {
	for (auto& object : scene.getObjects()) {
		auto c = object->getComponent<RagdollComponent>();
		if (!c || !object->getIsActive() || c->mTimelinePose || c->settings.Definition.empty()
			|| (c->state() == RagdollState::Simulated && !c->mRecovery && !needsAnimation(c->settings, *c->mDefinition))) {
			continue;
		}
		auto animator = object->getComponent<SkeletalAnimationComponent>();
		if (!animator || !animator->getPlayable()) {
			continue;
		}
		animator->advanceFixed(dt);
		c->mPreviousPose = c->mCurrentPose;
		c->mPreviousRoot = c->mCurrentRoot;
		c->mCurrentPose = *animator->getPlayable()->getPose();
		c->mCurrentRoot = frame(*object);
		if (!c->settings.Motor.empty()) {
			if (auto motor = Resolve<CharacterMotorComponent>(scene, c->settings.Motor); motor && motor->initialized) {
				c->mCurrentRoot = { motor->motor.capsule.feet, MATH::QuaternionF(MATH::Vector3f { 0, motor->heading, 0 }) };
			}
		}
		c->mSamples = std::min(2u, c->mSamples + 1);
	}
}
void RagdollSystem::update(SCENE_SYSTEM::Scene& scene, float dt) {
	for (auto& object : scene.getObjects()) {
		if (auto c = object->getComponent<RagdollComponent>(); object->getIsActive() && c && c->mInstance) {
			c->mRemainder += dt;
			c->mInstance->interpolate(c->mRemainder / c->mFixedDt);
			if (!c->mActive) {
				const auto root = c->presentationRoot(c->mInstance->root());
				setRoot(*object, root);
				if (c->mMotor) {
					auto& motor = static_cast<CharacterMotorComponent&>(*c->mMotor);
					motor.rendered = root.position;
				}
			}
			if (auto model = object->getComponent<ModelRenderer>()) {
				object->componentChangedEvent.run(model.get());
			}
		}
	}
}
}
#endif
