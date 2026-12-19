#include "ragdollInstance.h"
#if USE_PHYSICS_3D
#include <algorithm>
#include <stdexcept>

namespace IKIGAI::SKELETON {
namespace {
	using V = MATH::Vector3f;
	using Q = MATH::QuaternionF;
	bool unit(Q value) {
		const float length = value.x * value.x + value.y * value.y + value.z * value.z + value.w * value.w;
		return std::isfinite(length) && std::abs(length - 1) < .001f;
	}
	V angularVelocity(Q before, Q after, float dt) {
		auto delta = Q::Normalize(after * Q::Conjugate(before));
		if (delta.w < 0) {
			delta = delta * -1.f;
		}
		const V vector { delta.x, delta.y, delta.z };
		const float sine = vector.magnitude();
		return sine > 1e-7f ? vector * (2 * std::atan2(sine, delta.w) / (sine * dt)) : V {};
	}
}
RagdollInstance::RagdollInstance(std::shared_ptr<const RagdollDefinition> definition)
	: mDefinition(std::move(definition)) {
	if (!mDefinition || !mDefinition->skeleton) {
		throw std::invalid_argument("Ragdoll requires a compiled definition");
	}
}
RagdollInstance::~RagdollInstance() {
	reset();
}
std::vector<RagdollFrame> RagdollInstance::modelFrames(const Skeleton& skeleton, const Pose& pose, float units) {
	if (pose.numKeyframes != skeleton.joints().size() || pose.numKeyframes > MAXBONES || !std::isfinite(units) || units <= 0) {
		throw std::invalid_argument("Ragdoll pose/skeleton mismatch");
	}
	std::vector<RagdollFrame> result(pose.numKeyframes);
	for (std::size_t index = 0; index < result.size(); ++index) {
		const auto& key = pose.keyframes[index];
		if (!PHYSICS_COMMON::finite(key.translation) || !unit(key.rotation) || !PHYSICS_COMMON::finite(key.scale)
			|| (key.scale - V { 1, 1, 1 }).magnitude() > .001f) {
			throw std::invalid_argument("Ragdoll requires finite rigid bone TRS with unit bone scale");
		}
		const int parent = skeleton.joints()[index].parentIndex;
		if (parent < -1 || parent >= static_cast<int>(index)) {
			throw std::invalid_argument("Invalid ragdoll skeleton hierarchy");
		}
		const RagdollFrame base = parent >= 0 ? result[parent] : RagdollFrame {};
		result[index] = { base.position + base.rotation * (key.translation * units), Q::Normalize(base.rotation * key.rotation) };
	}
	return result;
}
void RagdollInstance::activate(
	std::shared_ptr<PHYSICS::World> world, const Pose& pose, RagdollFrame root, const Pose* previous, const RagdollFrame* previousRoot, float dt) {
	if (simulated()) {
		return;
	}
	if (!world || !PHYSICS_COMMON::finite(root.position) || !unit(root.rotation)) {
		throw std::invalid_argument("Invalid ragdoll world/root");
	}
	const auto frames = modelFrames(*mDefinition->skeleton, pose, mDefinition->unitsToMeters);
	std::vector<RagdollFrame> old {};
	if (previous && previousRoot && std::isfinite(dt) && dt > 0) {
		if (!PHYSICS_COMMON::finite(previousRoot->position) || !unit(previousRoot->rotation)) {
			throw std::invalid_argument("Invalid previous root");
		}
		old = modelFrames(*mDefinition->skeleton, *previous, mDefinition->unitsToMeters);
	}
	std::vector<PHYSICS::Id> bodies {};
	std::vector<PHYSICS::Id> joints {};
	bodies.reserve(mDefinition->segments.size());
	joints.reserve(mDefinition->joints.size());
	try {
		for (const auto& segment : mDefinition->segments) {
			auto body = segment.body;
			const auto& bone = frames[segment.bone];
			body.position = root.position + root.rotation * (bone.position + bone.rotation * segment.offset);
			body.orientation = Q::Normalize(root.rotation * bone.rotation * segment.rotation);
			if (!old.empty()) {
				const auto& before = old[segment.bone];
				const auto oldPosition = previousRoot->position + previousRoot->rotation * (before.position + before.rotation * segment.offset);
				body.velocity = (body.position - oldPosition) * (1.f / dt);
				body.angularVelocity = angularVelocity(previousRoot->rotation * before.rotation * segment.rotation, body.orientation, dt);
			}
			bodies.push_back(world->createBody(body));
		}
		for (const auto& source : mDefinition->joints) {
			auto joint = source.joint;
			joint.bodyA = bodies[source.parent];
			joint.bodyB = bodies[source.child];
			joints.push_back(world->createJoint(joint));
		}
	} catch (...) {
		for (auto id : joints) {
			world->destroyJoint(id);
		}
		for (auto id : bodies) {
			world->destroyBody(id);
		}
		throw;
	}
	mWorld = world;
	mBodies = std::move(bodies);
	mJoints = std::move(joints);
	mReference = pose;
	mPhysicsBlend = 1.f;
	mOutput = pose;
	mRoot = mSimulationRoot = root;
	mPelvisOffset = world->body(mBodies[mDefinition->pelvis])->getPosition() - root.position;
	mCurrent.resize(mBodies.size());
	for (std::size_t index = 0; index < mBodies.size(); ++index) {
		const auto& body = *world->body(mBodies[index]);
		mCurrent[index] = { body.getPosition(), body.getOrientation() };
	}
	mPrevious = mCurrent;
	interpolate(1);
}
void RagdollInstance::releaseBodies() {
	if (auto world = mWorld.lock()) {
		for (auto id : mJoints) {
			world->destroyJoint(id);
		}
		for (auto id : mBodies) {
			world->destroyBody(id);
		}
	}
	mJoints.clear();
	mBodies.clear();
}
void RagdollInstance::reset() {
	stopFollowing();
	releaseBodies();
	mFrozen = false;
	mDriven = false;
	mRestTime = 0.f;
	mWorld.reset();
}
bool RagdollInstance::simulated() const {
	return (mFrozen || !mBodies.empty()) && !mWorld.expired();
}
void RagdollInstance::resume() {
	mRestTime = 0.f;
	if (auto world = mWorld.lock(); mFrozen && world) {
		mFrozen = false;
		try {
			activate(world, mOutput, mRoot);
		} catch (...) {
			mFrozen = true;
			throw;
		}
	}
}
void RagdollInstance::relocate(RagdollFrame root) {
	resume();
	auto world = mWorld.lock();
	if (!world || !simulated() || std::any_of(mBodies.begin(), mBodies.end(), [&](auto id) { return !world->body(id); })) {
		return;
	}
	const auto rotation = Q::Normalize(root.rotation * Q::Conjugate(mRoot.rotation));
	for (auto id : mBodies) {
		const auto& body = *world->body(id);
		world->teleport(
			id, root.position + rotation * (body.getPosition() - mSimulationRoot.position), Q::Normalize(rotation * body.getOrientation()));
		world->setVelocity(id, {}, {});
	}
	mPelvisOffset = rotation * mPelvisOffset;
	mRoot = mSimulationRoot = root;
	capture();
	mPrevious = mCurrent;
	interpolate(1);
}
void RagdollInstance::capture(float fixedDt) {
	if (auto world = mWorld.lock(); world && !mBodies.empty()) {
		for (auto id : mBodies) {
			if (!world->body(id)) {
				reset();
				return;
			}
		}
		mPrevious = mCurrent;
		for (std::size_t index = 0; index < mBodies.size(); ++index) {
			const auto& body = *world->body(mBodies[index]);
			mCurrent[index] = { body.getPosition(), body.getOrientation() };
		}
		mSimulationRoot.position = mCurrent[mDefinition->pelvis].position - mPelvisOffset;
		if (mAnchor && fixedDt > 0) {
			mBalance.observe(*world, mBodies, fixedDt);
		}
		if (mDefinition->freezeOnRest && !mDriven && fixedDt > 0) {
			updateRest(*world, fixedDt);
		}
	}
}
void RagdollInstance::updateRest(const PHYSICS::World& world, float dt) {
	// Compare RMS motion across the whole body. A single joint correction
	// can spike for one tick even on level ground. Fast limbs still veto rest.
	constexpr float restSpeed = .23f;
	constexpr float peakSpeed = .85f;
	constexpr float restSeconds = .45f;
	float sumSquared = 0.f;
	for (std::size_t i = 0; i < mCurrent.size(); ++i) {
		const auto& shape = mDefinition->segments[i].body.shape;
		const float radius = shape.kind == PHYSICS::Shape::Kind::Sphere ? shape.radius : shape.halfSize.magnitude();
		const auto displacement = mCurrent[i].position - mPrevious[i].position;
		const auto rotation = angularVelocity(mPrevious[i].rotation, mCurrent[i].rotation, dt);
		const float speedSquared = displacement.dot(displacement) / (dt * dt) + rotation.dot(rotation) * radius * radius;
		if (speedSquared > peakSpeed * peakSpeed) {
			mRestTime = 0.f;
			return;
		}
		sumSquared += speedSquared;
	}
	const auto gravity = world.settings.gravity;
	const float threshold = .65f * gravity.magnitude();
	const bool supported = std::ranges::any_of(world.contacts(), [&](const PHYSICS::Contact& contact) {
		// Contact normals point from B to A.
		for (int side = 0; side < 2; ++side) {
			const auto* support = static_cast<const PHYSICS::Body*>(contact.body[1 - side]);
			const auto* body = static_cast<const PHYSICS::Body*>(contact.body[side]);
			if (support && body && support->type == PHYSICS::BodyType::Static
				&& contact.contactNormal.dot(gravity) * (side == 0 ? -1.f : 1.f) > threshold
				&& std::ranges::find(mBodies, body->id) != mBodies.end()) {
				return true;
			}
		}
		return false;
	});
	const bool quiet = sumSquared < restSpeed * restSpeed * static_cast<float>(mCurrent.size());
	mRestTime = quiet && supported ? mRestTime + dt : std::max(0.f, mRestTime - 2.f * dt);
	if (supported && quiet && mRestTime >= restSeconds) {
		interpolate(1.f);
		mFrozen = true;
		releaseBodies();
	}
}
void RagdollInstance::drive(const Pose& target, float dt, float frequencyHz, float dampingRatio, float maxTorque, float physicsBlend) {
	if (!(dt > 0 && std::isfinite(dt) && frequencyHz >= 0 && frequencyHz <= 100 && dampingRatio >= 0 && dampingRatio <= 10 && std::isfinite(maxTorque)
			&& maxTorque >= 0 && physicsBlend >= 0 && physicsBlend <= 1)) {
		throw std::invalid_argument("Invalid physical animation drive");
	}
	mDriven = frequencyHz > 0 || physicsBlend < 1.f
		|| (mDefinition->freezeOnRest && std::ranges::any_of(mDefinition->segments, [](const auto& segment) { return segment.physicsWeight < 1.f; }));
	if (mDriven) {
		resume();
	}
	auto world = mWorld.lock();
	if (!world || mBodies.empty()) {
		return;
	}
	const auto frames = modelFrames(*mDefinition->skeleton, target, mDefinition->unitsToMeters);
	mPhysicsBlend = physicsBlend;
	mReference = target;
	if (frequencyHz == 0 || maxTorque == 0) {
		return;
	}
	const auto segmentRotation = [&](std::size_t index) {
		const auto& segment = mDefinition->segments[index];
		return Q::Normalize(frames[segment.bone].rotation * segment.rotation);
	};
	// Implicit spring gains. Drive relative orientation, leaving the pelvis free
	// and preserving total angular momentum with equal and opposite torques.
	const float omega = 6.28318530718f * frequencyHz;
	const float stiffness = omega * omega;
	const float damping = 2 * dampingRatio * omega + dt * stiffness;
	for (const auto& joint : mDefinition->joints) {
		auto* parent = world->body(mBodies[joint.parent]);
		auto* child = world->body(mBodies[joint.child]);
		const float weight = mDefinition->segments[joint.child].driveWeight * (1.f - .8f * mBalance.reaction(joint.child));
		if (!parent || !child || weight == 0) {
			continue;
		}
		const auto relative = Q::Conjugate(segmentRotation(joint.parent)) * segmentRotation(joint.child);
		const V error = angularVelocity(child->getOrientation(), parent->getOrientation() * relative, 1.f);
		const V speed = child->getRotation() - parent->getRotation();
		const V acceleration = (error * stiffness - speed * damping) * (1.f / (1.f + dt * damping));
		const float magnitude = acceleration.magnitude();
		if (magnitude < 1e-6f) {
			continue;
		}
		const V axis = acceleration * (1.f / magnitude);
		const float inverseInertia
			= axis.dot(parent->getInverseInertiaTensorWorld().transform(axis) + child->getInverseInertiaTensorWorld().transform(axis));
		if (inverseInertia > 1e-8f) {
			const V torque = axis * (weight * std::min(maxTorque, magnitude / inverseInertia));
			child->addTorque(torque);
			parent->addTorque(torque * -1.f);
		}
	}
}
void ActiveRagdollSettings::validate() const {
	Balance.validate();
	if (!(FrequencyHz >= 0 && FrequencyHz <= 30 && DampingRatio > 0 && DampingRatio <= 4 && MaxAcceleration > 0 && MaxAcceleration <= 1000
			&& MaxTorque > 0 && MaxTorque <= 10000 && PhysicsBlend >= 0 && PhysicsBlend <= 1 && FallDistance > 0 && FallDistance <= 10
			&& FallDelay >= 0 && FallDelay <= 5)) {
		throw std::invalid_argument("Invalid active ragdoll settings");
	}
}
void RagdollInstance::follow(const Pose& target, RagdollFrame root, float dt, const ActiveRagdollSettings& settings) {
	settings.validate();
	if (!unit(root.rotation) || !PHYSICS_COMMON::finite(root.position) || settings.FrequencyHz <= 0) {
		throw std::invalid_argument("Invalid active ragdoll target");
	}
	auto world = mWorld.lock();
	if (!world || !simulated()) {
		return;
	}
	// At high travel speeds, a bounded servo cannot accelerate a swinging
	// limb as fast as a sprint clip. Reduce the visible lag smoothly using
	// travel speed relative to the velocity the drive can correct in 1/omega.
	// Keep simulating contacts and measuring balance at full strength.
	const float omega = 2 * MATH::PI * settings.FrequencyHz;
	const float speedRatio = mAnchor ? (root.position - mAnchor->position).magnitude() * omega / (settings.MaxAcceleration * dt) : 0.f;
	const float desiredBlend = settings.PhysicsBlend / (1.f + speedRatio * speedRatio);
	const float blend = mAnchor ? mPhysicsBlend + (desiredBlend - mPhysicsBlend) * (1.f - std::exp(-omega * dt)) : desiredBlend;
	if (!mAnchor) {
		mBalance.configure(*mDefinition, settings.Balance);
	}
	Pose corrected = target;
	mBalance.apply(corrected, root, false);
	if (!settings.Balance.Feet.empty()) {
		mBalance.observe(*world, mBodies, 0.f);
	}
	drive(corrected, dt, settings.FrequencyHz, settings.DampingRatio, settings.MaxTorque, blend);
	const auto frames = modelFrames(*mDefinition->skeleton, corrected, mDefinition->unitsToMeters);
	const bool first = !mAnchor;
	mAnchor = root;
	mTargets.resize(mBodies.size());
	const float stiffness = omega * omega;
	const float damping = 2 * settings.DampingRatio * omega;
	const float gain = 1.f / (1.f + dt * damping + dt * dt * stiffness);
	const auto limited = [](V value, float cap) {
		float length = value.magnitude();
		return length > cap ? value * (cap / length) : value;
	};
	// Track the next sampled centre with a bounded implicit spring. Include the
	// target velocity so steady locomotion doesn't leave the bodies behind.
	for (size_t i = 0; i < mBodies.size(); ++i) {
		auto* body = world->body(mBodies[i]);
		if (!body) {
			continue;
		}
		const auto& segment = mDefinition->segments[i];
		const auto& frame = frames[segment.bone];
		auto& previous = mTargets[i];
		const V goal = root.position + root.rotation * (frame.position + frame.rotation * segment.offset);
		const Q orientation = Q::Normalize(root.rotation * frame.rotation * segment.rotation);
		const V velocity = first ? V {} : (goal - previous.position) * (1.f / dt);
		const V speed = body->getVelocity();
		const V acceleration = ((goal - body->getPosition() - speed * dt) * stiffness + (velocity - speed) * damping) * gain
			- world->settings.gravity * body->gravityScale;
		const float strength = segment.driveWeight * (1.f - .8f * mBalance.reaction(i));
		body->addForce(limited(acceleration, settings.MaxAcceleration * strength) * body->getMass());
		// Internal joint drives conserve angular momentum. Only the pelvis receives
		// a world-space righting torque from the character controller.
		if (i == mDefinition->pelvis) {
			const V spin = body->getRotation();
			const V desired = first ? V {} : angularVelocity(previous.rotation, orientation, dt);
			const V error = angularVelocity(body->getOrientation(), orientation, 1.f);
			const V angular = ((error - spin * dt) * stiffness + (desired - spin) * damping) * gain;
			const float magnitude = angular.magnitude();
			if (magnitude > 1.e-6f) {
				const V axis = angular * (1.f / magnitude);
				const float inertia = axis.dot(body->getInverseInertiaTensorWorld().transform(axis));
				if (inertia > 1.e-8f) {
					body->addTorque(axis * (strength * std::min(settings.MaxTorque, magnitude / inertia)));
				}
			}
			mPelvisOffset = goal - root.position;
		}
		previous = { goal, orientation };
	}
}
void RagdollInstance::stopFollowing() {
	mBalance.clear();
	if (mAnchor) {
		mSimulationRoot.rotation = mAnchor->rotation;
		mRoot.rotation = mAnchor->rotation;
		mAnchor.reset();
		mTargets.clear();
	}
}
float RagdollInstance::trackingError() const {
	if (!mAnchor || mTargets.size() != mCurrent.size()) {
		return 0.f;
	}
	V error {};
	float mass = 0;
	for (size_t i = 0; i < mCurrent.size(); ++i) {
		const float weight = mDefinition->segments[i].body.mass;
		error += (mCurrent[i].position - mTargets[i].position) * weight;
		mass += weight;
	}
	return mass > 0 ? error.magnitude() / mass : 0.f;
}
void RagdollInstance::push(V impulse) {
	if (!PHYSICS_COMMON::finite(impulse)) {
		throw std::invalid_argument("Invalid ragdoll impulse");
	}
	if (auto world = mWorld.lock(); world && simulated()) {
		resume();
		float mass = 0;
		for (const auto& segment : mDefinition->segments) {
			mass += segment.body.mass;
		}
		for (auto id : mBodies) {
			if (auto* body = world->body(id)) {
				world->applyImpulse(id, impulse * (body->getMass() / mass), body->getPosition());
			}
		}
	}
}
void RagdollInstance::interpolate(float alpha) {
	if (mFrozen || !simulated()) {
		return;
	}
	alpha = std::clamp(alpha, 0.f, 1.f);
	std::vector<RagdollFrame> frames(mCurrent.size());
	for (std::size_t index = 0; index < frames.size(); ++index) {
		frames[index] = { V::Lerp(mPrevious[index].position, mCurrent[index].position, alpha),
			Q::Normalize(Q::Slerp(mPrevious[index].rotation, mCurrent[index].rotation, alpha)) };
	}
	if (mAnchor) {
		mRoot = *mAnchor;
	}
	else {
		mRoot.position = frames[mDefinition->pelvis].position - mPelvisOffset;
	}
	const Q inverseRoot = Q::Conjugate(mRoot.rotation);
	std::vector<RagdollFrame> bones(mDefinition->skeleton->joints().size());
	mOutput = mReference;
	bool blended = false;
	mBoundsRadius = 0;
	for (std::size_t index = 0; index < bones.size(); ++index) {
		const int parent = mDefinition->skeleton->joints()[index].parentIndex;
		const RagdollFrame base = parent >= 0 ? bones[parent] : RagdollFrame {};
		const int segmentIndex = mDefinition->boneSegments[index];
		if (segmentIndex < 0) {
			bones[index] = { base.position + base.rotation * (mReference.keyframes[index].translation * mDefinition->unitsToMeters),
				Q::Normalize(base.rotation * mReference.keyframes[index].rotation) };
		}
		else {
			const auto& segment = mDefinition->segments[segmentIndex];
			const auto rotation = Q::Normalize(frames[segmentIndex].rotation * Q::Conjugate(segment.rotation));
			const auto position = frames[segmentIndex].position - rotation * segment.offset;
			bones[index] = { inverseRoot * (position - mRoot.position), Q::Normalize(inverseRoot * rotation) };
			mOutput.keyframes[index].translation
				= Q::Conjugate(base.rotation) * (bones[index].position - base.position) * (1.f / mDefinition->unitsToMeters);
			mOutput.keyframes[index].rotation = Q::Normalize(Q::Conjugate(base.rotation) * bones[index].rotation);
			// Rigid joint anchors can drift or have fixed lengths unlike stretchy IK.
			// Keep the authored limb translations and let only the pelvis carry drift.
			if (mAnchor && static_cast<size_t>(segmentIndex) != mDefinition->pelvis) {
				mOutput.keyframes[index].translation = mReference.keyframes[index].translation;
			}
			const float response = mBalance.reaction(segmentIndex);
			const float weight = (mPhysicsBlend + (1.f - mPhysicsBlend) * response) * segment.physicsWeight;
			if (weight < 1.f) {
				blended = true;
				auto& key = mOutput.keyframes[index];
				const auto& animated = mReference.keyframes[index];
				key.translation = V::Lerp(animated.translation, key.translation, weight);
				key.rotation = Q::Normalize(Q::Slerp(animated.rotation, key.rotation, weight));
			}
		}
		mBoundsRadius = std::max(mBoundsRadius, bones[index].position.magnitude());
	}
	if (mAnchor) {
		mBalance.apply(mOutput, *mAnchor, true);
	}
	// The final local blend can move the rendered limb outside the rigid bodies.
	if (blended) {
		bones = modelFrames(*mDefinition->skeleton, mOutput, mDefinition->unitsToMeters);
		for (const auto& bone : bones) {
			mBoundsRadius = std::max(mBoundsRadius, bone.position.magnitude());
		}
	}
	// Conservative padding for geometry extending beyond joint positions.
	for (const auto& segment : mDefinition->segments) {
		const float radius
			= segment.body.shape.kind == PHYSICS::Shape::Kind::Sphere ? segment.body.shape.radius : segment.body.shape.halfSize.magnitude();
		mBoundsRadius = std::max(mBoundsRadius, bones[segment.bone].position.magnitude() + segment.offset.magnitude() + radius);
	}
}
void RagdollInstance::applyImpulse(std::size_t segment, V impulse, V point) {
	if (segment >= mDefinition->segments.size() || !simulated()) {
		throw std::out_of_range("Ragdoll segment ID");
	}
	if (auto world = mWorld.lock()) {
		resume();
		world->applyImpulse(mBodies[segment], impulse, point);
		if (mAnchor) {
			mBalance.hit(segment, impulse.magnitude());
		}
	}
}
void RagdollInstance::update(float) { }
Pose* RagdollInstance::getPose() {
	return &mOutput;
}
std::unique_ptr<IAnimationPlayable> RagdollInstance::clone() const {
	auto result = std::make_unique<RagdollInstance>(mDefinition);
	result->mReference = mReference;
	result->mOutput = mOutput;
	return result;
}
RagdollFrame RagdollInstance::root() const {
	return mRoot;
}
RagdollFrame RagdollInstance::simulationRoot() const {
	return mSimulationRoot;
}
float RagdollInstance::boundsRadius() const {
	return mBoundsRadius;
}
const std::vector<PHYSICS::Id>& RagdollInstance::bodies() const {
	return mBodies;
}
const RagdollDefinition& RagdollInstance::definition() const {
	return *mDefinition;
}
}
#endif
