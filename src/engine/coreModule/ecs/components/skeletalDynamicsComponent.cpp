#include "skeletalDynamicsComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "coreModule/ecs/componentReference.inl"
#include "skeletalComponent.h"
#include "transform.h"
#if USE_PHYSICS_3D
#include "characterMotorComponent.h"
#endif
#include "sceneModule/scene.h"
#include <cmath>
#include <stdexcept>

namespace IKIGAI::ECS {
SkeletalDynamicsComponent::SkeletalDynamicsComponent(UTILS::Ref<Object> owner)
	: ComponentBase(owner) {
	__NAME__ = "SkeletalDynamicsComponent";
	mSettings.Type = GetType<SkeletalDynamicsComponent>();
}
SkeletalDynamicsComponent::SkeletalDynamicsComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: SkeletalDynamicsComponent(owner) {
	mSettings = static_cast<const Descriptor&>(descriptor);
}
void SkeletalDynamicsComponent::onDisable() {
	if (mSolver) {
		mSolver->reset();
	}
	mHistory = false;
}
void SkeletalDynamicsComponent::update(
	SCENE_SYSTEM::Scene& scene, SKELETON::Pose& pose, float units, float dt, std::optional<uint8_t> contacts, bool reset) {
	auto component = obj->getComponent<SkeletalComponent>();
	if (!component || !component->getSkeleton()) {
		return;
	}
	if (!mSolver || mSkeleton != component->getSkeleton() || mUnits != units) {
		mSolver = std::make_unique<SKELETON::IK::BodyDynamics>(component->getSkeleton(), mSettings.Body, units);
		mSkeleton = component->getSkeleton();
		mUnits = units;
		mHistory = false;
	}
	if (!(dt > 0 && dt <= .25f)) {
		onDisable();
		return;
	}
	using Vec = MATH::Vector3f;
	SKELETON::IK::BodyInput input;
	input.contacts = contacts;
	Vec position {};
	Vec velocity {};
	float heading = 0;
	if (mSettings.Motor.empty()) {
		auto transform = obj->tryGetTransform();
		if (!transform) {
			onDisable();
			return;
		}
		position = transform->getWorldPosition();
		auto front = transform->getWorldRotation() * Vec { 0, 0, 1 };
		heading = std::atan2(front.x, front.z) * 180.f / MATH::PI;
		if (mHistory) {
			velocity = (position - mLastPosition) * (1.f / dt);
		}
	}
	else {
#if USE_PHYSICS_3D
		auto motor = Resolve<CharacterMotorComponent>(scene, mSettings.Motor);
		if (!motor) {
			throw std::runtime_error("Missing skeletal dynamics motor");
		}
		if (!motor->initialized || motor->motionStep.owner != CharacterMotionOwner::Motor
			|| motor->motionStep.result == CharacterMotionResult::Reset) {
			onDisable();
			return;
		}
		position = motor->motor.capsule.feet;
		velocity = motor->motor.velocity;
		heading = motor->heading;
		input.grounded = motor->motor.grounded;
		input.landingSpeed = motor->landed ? std::max(0.f, motor->impactSpeed) : 0.f;
#else
		throw std::runtime_error("Skeletal dynamics motor requires 3D physics");
#endif
	}
	if (reset || (mHistory && (position - mLastPosition).magnitude() > mSettings.Body.TeleportDistance)) {
		onDisable();
		if (mSettings.Motor.empty()) {
			velocity = {};
		}
	}
	input.yawDeltaDegrees = mHistory ? std::remainder(heading - mHeading, 360.f) : 0.f;
	input.velocity = MATH::QuaternionF(Vec { 0, -heading, 0 }) * velocity;
	mSolver->update(pose, input, dt);
	mHeading = heading;
	mLastPosition = position;
	mHistory = true;
}
}
namespace {
[[maybe_unused]] const bool registered = IKIGAI::ECS::ComponentCatalog::enroll<IKIGAI::ECS::SkeletalDynamicsComponent>();
}
