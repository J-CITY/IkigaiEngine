#include "vehicleComponent.h"
#if USE_PHYSICS_3D
#include "audioComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "particleSystemComponent.h"
#include "physics3dComponent.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/scene.h"
#include "windowModule/inputManager/inputManager.h"
#include "windowModule/window/window.h"
#include <numbers>

namespace IKIGAI::ECS {
namespace {
	const bool registered = ComponentCatalog::enroll<VehicleComponent>();
	void validatePads(const std::vector<VehicleComponent::PadDescriptor>& pads) {
		for (const auto& pad : pads) {
			if (!(std::isfinite(pad.center.squareMagnitude()) && pad.forward.y == 0 && std::abs(pad.forward.squareMagnitude() - 1.f) < .001f
					&& pad.halfWidth > 0 && std::isfinite(pad.halfWidth) && pad.halfLength > 0 && std::isfinite(pad.halfLength) && pad.speed > 0
					&& std::isfinite(pad.speed) && pad.action >= PHYSICS::TrackAction::Boost && pad.action <= PHYSICS::TrackAction::Random)) {
				throw std::invalid_argument("Invalid vehicle track pad");
			}
		}
	}
}
VehicleComponent::VehicleComponent(UTILS::Ref<Object> owner)
	: VehicleComponent(owner, Descriptor {}) { }
VehicleComponent::VehicleComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor)) {
	__NAME__ = GetComponentName<VehicleComponent>();
	mSettings.VehicleConfig::validate();
	validatePads(mSettings.Pads);
	for (const auto& circuit : mSettings.Circuits) {
		validatePads(circuit.Pads);
	}
	mSettings.DriftTuning::validate();
	mSettings.FrontGrip.validate();
	mSettings.RearGrip.validate();
	mSettings.SteeringSpeedRange::validate();
	setHighSpeedSteering(mSettings.HighSpeedSteering);
	if (mSettings.Profile != "Casual" && mSettings.Profile != "Simulation") {
		throw std::invalid_argument("Unknown vehicle profile: " + mSettings.Profile);
	}
	setControls(mSettings.Assistance == -1.f ? (mSettings.Profile == "Casual" ? 1.f : 0.f) : mSettings.Assistance, mSettings.Steering,
		mSettings.Transmission);
}
void VehicleComponent::setAxleGrip(PHYSICS::VehicleAxle axle, const GripDescriptor& curve) {
	curve.validate();
	(axle == PHYSICS::VehicleAxle::Front ? mSettings.FrontGrip : mSettings.RearGrip) = curve;
}
void VehicleComponent::setSteeringSpeedRange(const PHYSICS::SteeringSpeedRange& range) {
	range.validate();
	static_cast<PHYSICS::SteeringSpeedRange&>(mSettings) = range;
}
void VehicleComponent::setHighSpeedSteering(float multiplier) {
	if (!(multiplier >= PHYSICS::Vehicle::minHighSpeedSteering && multiplier <= PHYSICS::Vehicle::maxHighSpeedSteering)) {
		throw std::invalid_argument("Invalid high-speed steering multiplier");
	}
	mSettings.HighSpeedSteering = multiplier;
}
void VehicleComponent::setDriftTuning(const PHYSICS::DriftTuning& tuning) {
	tuning.validate();
	static_cast<PHYSICS::DriftTuning&>(mSettings) = tuning;
}
void VehicleComponent::setControls(float assistance, PHYSICS::SteeringMode steeringMode, PHYSICS::TransmissionMode transmission) {
	if (!(assistance >= 0 && assistance <= 1) || steeringMode < PHYSICS::SteeringMode::AutoCenter || steeringMode > PHYSICS::SteeringMode::HoldAngle
		|| transmission < PHYSICS::TransmissionMode::Direct || transmission > PHYSICS::TransmissionMode::ForwardReverse) {
		throw std::invalid_argument("Invalid vehicle controls");
	}
	if (mSettings.Transmission != transmission) {
		mGear = 1;
		throttle = 0;
	}
	mSettings.Assistance = assistance;
	mSettings.Profile = assistance == 1.f ? "Casual" : "Simulation";
	mSettings.Steering = steeringMode;
	mSettings.Transmission = transmission;
}
const VehicleComponent::Descriptor& VehicleComponent::getDescriptor() const {
	return mSettings;
}
const PHYSICS::VehicleConfig& VehicleComponent::config() const {
	return mSettings;
}
void VehicleComponent::configure(const PHYSICS::VehicleConfig& settings) {
	settings.validate();
	static_cast<PHYSICS::VehicleConfig&>(mSettings) = settings;
}
const std::vector<VehicleComponent::PadDescriptor>& VehicleComponent::trackPads(SCENE_SYSTEM::Scene& scene) {
	if (mSettings.Circuits.empty()) {
		return mSettings.Pads;
	}
	if (mCircuits.empty()) {
		std::vector<std::weak_ptr<Object>> roots;
		size_t activeCount = 0;
		for (const auto& circuit : mSettings.Circuits) {
			auto root = scene.findObjectByName(circuit.Name);
			if (!root || !root->findUniqueChild("Start") || !root->findUniqueChild("Circuit road")) {
				throw std::invalid_argument("Incomplete vehicle circuit: " + circuit.Name);
			}
			if (root->getIsActive()) {
				mActiveCircuit = roots.size();
				++activeCount;
			}
			roots.push_back(root);
		}
		if (activeCount != 1) {
			throw std::invalid_argument("Exactly one vehicle circuit must be active");
		}
		mCircuits = std::move(roots);
	}
	return mSettings.Circuits[mActiveCircuit].Pads;
}
std::shared_ptr<Object> VehicleComponent::activeCircuit() const {
	return mCircuits.empty() ? nullptr : mCircuits[mActiveCircuit].lock();
}
void VehicleComponent::selectCircuit(size_t index) {
	auto current = activeCircuit();
	auto next = mCircuits.at(index).lock();
	auto start = next ? next->findUniqueChild("Start") : nullptr;
	auto rigid = obj->getComponent<Physics3DComponent>();
	if (!current || !start || !rigid) {
		return;
	}
	if (current != next) {
		current->setActive(false);
		current->setVisible(false);
		next->setActive(true);
		next->setVisible(true);
		mActiveCircuit = index;
	}
	// Recreate the body on the next physics tick so contacts, suspension and pad state start fresh.
	rigid->runtime.reset();
	rigid->pendingForce = {};
	rigid->pendingImpulse = {};
	rigid->settings.Velocity = {};
	rigid->settings.AngularVelocity = {};
	const auto* spawn = start->tryGetTransform();
	obj->tryGetTransform()->setLocalPose(spawn->getWorldPosition(), spawn->getWorldRotation());
	mPreviousCameraTarget.reset();
	mGear = 1;
	throttle = steering = brake = handbrake = 0;
	nitroRequested = false;
	requestedTrick.reset();
	if (auto pivot = mStuntPivot.lock()) {
		pivot->tryGetTransform()->setLocalRotation(MATH::QuaternionF::Identity);
	}
	if (auto rig = mChaseRig.lock()) {
		rig->tryGetTransform()->setLocalPose({}, MATH::QuaternionF::Identity);
	}
	auto resetEffects = [](const auto& effects) {
		for (const auto& ref : effects) {
			if (auto emitter = ref.lock()) {
				if (auto fx = emitter->template getComponent<ParticleSystem3DComponent>()) {
					fx->restart(fx->getDescriptor().Seed);
				}
			}
		}
	};
	resetEffects(mTireEffects);
	resetEffects(mExhaustEffects);
#ifdef USE_EDITOR
	mCornerHistory.clear();
#endif
}
void VehicleComponent::onStart() {
	mChaseRig = obj->findUniqueChild("Chase rig");
	mPreviousCameraTarget.reset();
	auto pivot = obj->findUniqueChild("Stunt pivot");
	mStuntPivot = pivot;
	auto& shell = pivot ? *pivot : obj.get();
	mChassisVisual = shell.findUniqueChild("Chassis");
	mCabinVisual = shell.findUniqueChild("Cabin");
	mIdleAudio = obj->findUniqueChild("Engine idle");
	mLoadAudio = obj->findUniqueChild("Engine load");
	mExhaustEffects[0] = shell.findUniqueChild("Left exhaust");
	mExhaustEffects[1] = shell.findUniqueChild("Right exhaust");
	constexpr std::array tireNames { "Front left spray", "Front right spray", "Rear left spray", "Rear right spray" };
	constexpr std::array names { "FrontLeft", "FrontRight", "RearLeft", "RearRight" };
	for (size_t i = 0; i < names.size(); ++i) {
		mWheelVisuals[i] = shell.findUniqueChild(names[i]);
		if (auto hub = mWheelVisuals[i].lock()) {
			mRollingVisuals[i] = hub->findUniqueChild("Rolling");
		}
		else {
			mRollingVisuals[i].reset();
		}
		mTireEffects[i] = obj->findUniqueChild(tireNames[i]);
	}
}
void VehicleComponent::onUpdate(std::chrono::duration<double>) {
	if (!mSettings.Keyboard) {
		return;
	}
	auto& input = RESOURCES::ServiceManager::Get<INPUT_SYSTEM::InputManager>();
	using Key = INPUT_SYSTEM::EKey;
	nitroRequested = false;
	requestedTrick.reset();
	throttle = steering = brake = handbrake = 0;
	if (input.getUiCapture().keyboard || !RESOURCES::ServiceManager::Get<WINDOW::Window>().hasFocus()) {
		return;
	}
	nitroRequested = input.isKeyPressed(Key::KEY_LEFT_SHIFT);
	if (input.isKeyPressed(Key::KEY_J)) {
		requestedTrick = PHYSICS::TrackAction::RollLeft;
	}
	else if (input.isKeyPressed(Key::KEY_L)) {
		requestedTrick = PHYSICS::TrackAction::RollRight;
	}
	else if (input.isKeyPressed(Key::KEY_K)) {
		requestedTrick = PHYSICS::TrackAction::Spin;
	}
	throttle = float(input.isKeyPressed(Key::KEY_W));
	if (mSettings.Transmission == PHYSICS::TransmissionMode::Direct) {
		throttle -= float(input.isKeyPressed(Key::KEY_S));
	}
	else {
		const int shift = int(input.wasKeyPressedThisFrame(Key::KEY_E)) - int(input.wasKeyPressedThisFrame(Key::KEY_Q));
		if (shift != 0) {
			mGear = mSettings.Transmission == PHYSICS::TransmissionMode::Manual ? std::clamp(mGear + shift, -1, 5) : shift;
		}
	}
	handbrake = float(input.isKeyPressed(Key::KEY_SPACE));
	brake = float(input.isKeyPressed(Key::KEY_LEFT_CONTROL));
	steering = float(input.isKeyPressed(Key::KEY_A)) - float(input.isKeyPressed(Key::KEY_D));
	if (input.isKeyPressed(Key::KEY_C)) {
		setControls(1, mSettings.Steering, mSettings.Transmission);
	}
	if (input.isKeyPressed(Key::KEY_V)) {
		setControls(0, mSettings.Steering, mSettings.Transmission);
	}
}
#ifdef USE_EDITOR
void VehicleComponent::recordCornerSample(const PHYSICS::VehicleState& state, double dt) {
	if (dt <= 0.) {
		return;
	}
	const double time = (mCornerHistory.empty() ? 0. : mCornerHistory.back().time) + dt;
	while (!mCornerHistory.empty() && time - mCornerHistory.front().time > historySeconds) {
		mCornerHistory.pop_front();
	}
	mCornerHistory.push_back({ time, .5f * (state.wheels[0].steer + state.wheels[1].steer), state.axleSlipAngle(PHYSICS::VehicleAxle::Front),
		state.axleSlipAngle(PHYSICS::VehicleAxle::Rear), state.yawRate });
}
#endif
void VehicleComponent::updateChaseCamera(const MATH::Vector3f& velocity, float dt) {
	auto rig = mChaseRig.lock();
	if (!rig || dt <= 0) {
		return;
	}
	const auto& chassis = *obj->tryGetTransform();
	const auto target = chassis.getWorldPosition();
	const auto forward = chassis.getWorldRotation() * MATH::Vector3f { 0, 0, 1 };
	constexpr float pi = std::numbers::pi_v<float>;
	constexpr float turn = 2.f * pi;
	float heading = mCameraHeading;
	if (std::hypot(forward.x, forward.z) > .15f) {
		heading = std::atan2(forward.x, forward.z);
		// Look into the slide. Fade out the velocity influence near a stop or in reverse.
		const float along = velocity.x * std::sin(heading) + velocity.z * std::cos(heading);
		const float blend = .65f * std::clamp((along - 2.f) / 9.f, 0.f, 1.f);
		heading += blend * std::remainder(std::atan2(velocity.x, velocity.z) - heading, turn);
	}
	if (!mPreviousCameraTarget || (target - *mPreviousCameraTarget).squareMagnitude() > 225.f) {
		mCameraHeading = heading;
		mCameraYawRate = 0;
		mCameraHeight = target.y;
	}
	else {
		// Critically damp the shortest yaw arc, including across the +/-180 degree seam.
		constexpr float response = 12.f;
		constexpr float maxRate = 2.4f;
		const float error = std::remainder(mCameraHeading - heading, turn);
		const float slope = mCameraYawRate + response * error;
		const float decay = std::exp(-response * dt);
		const float step = (error + slope * dt) * decay - error;
		mCameraYawRate = std::clamp((mCameraYawRate - response * slope * dt) * decay, -maxRate, maxRate);
		mCameraHeading = std::remainder(mCameraHeading + std::clamp(step, -maxRate * dt, maxRate * dt), turn);
		// Filter suspension travel while keeping the car in frame on large jumps.
		mCameraHeight = target.y + std::clamp((mCameraHeight - target.y) * std::exp(-7.f * dt), -.85f, .85f);
	}
	mPreviousCameraTarget = target;
	const auto inverse = MATH::QuaternionF::Conjugate(chassis.getWorldRotation());
	const MATH::QuaternionF yaw(MATH::Vector3f { 0, mCameraHeading * 180.f / pi, 0 });
	rig->tryGetTransform()->setLocalPose(inverse * MATH::Vector3f { 0, mCameraHeight - target.y, 0 }, inverse * yaw);
}
void VehicleComponent::present(const PHYSICS::Vehicle& vehicle) {
	if (auto pivot = mStuntPivot.lock()) {
		pivot->tryGetTransform()->setLocalRotationDeg(vehicle.state.flipAxis * vehicle.state.flipDegrees);
	}
	const auto h = vehicle.config.chassis == PHYSICS::ChassisStyle::Authored ? vehicle.originalShape.halfSize
																			 : PHYSICS::chassisDimensions(vehicle.config.chassis).halfSize;
	auto resize = [](auto& reference, MATH::Vector3f size) {
		if (auto visual = reference.lock(); visual && visual->tryGetTransform()->getLocalScale() != size) {
			visual->tryGetTransform()->setLocalScale(size);
		}
	};
	if (mSettings.FitProvingGroundMeshes) {
		resize(mChassisVisual, h * 2.f);
		resize(mCabinVisual, { h.x * 1.6f, h.y * 2.05f, h.z * (vehicle.config.chassis == PHYSICS::ChassisStyle::Truck ? .55f : .89f) });
		if (auto cabin = mCabinVisual.lock()) {
			const MATH::Vector3f pos { 0, h.y * 1.64f, h.z * (vehicle.config.chassis == PHYSICS::ChassisStyle::Truck ? .56f : -.0833f) };
			if (cabin->tryGetTransform()->getLocalPosition() != pos) {
				cabin->tryGetTransform()->setLocalPosition(pos);
			}
		}
	}
	const float load = std::abs(vehicle.throttle);
	const float rpm = vehicle.state.engineRpm;
	const float loadBlend = std::clamp((rpm - 1100.f) / 2400.f, 0.f, 1.f);
	auto mixVoice = [](const std::weak_ptr<Object>& ref, float volume, float pitch) {
		if (auto source = ref.lock()) {
			if (auto audio = source->getComponent<AudioComponent>(); audio && audio->res && audio->res->id) {
				audio->setVolume(volume);
				AUDIO::AudioManagerAL::GetInstance().setPlaybackSpeed(*audio->res, pitch);
			}
		}
	};
	// Reference speeds of the idle and load loops from the JDM V6 bank.
	mixVoice(mIdleAudio, .42f * (1.f - loadBlend), std::clamp(rpm / 1130.f, .25f, 4.f));
	mixVoice(mLoadAudio, (.23f + .25f * load) * loadBlend, std::clamp(rpm / 5240.f, .15f, 3.5f));
	for (size_t i = 0; i < mExhaustEffects.size(); ++i) {
		if (auto nozzle = mExhaustEffects[i].lock()) {
			const MATH::Vector3f position { (i == 0 ? -1.f : 1.f) * h.x * .65f, -h.y * .65f, -h.z - .04f };
			if (nozzle->tryGetTransform()->getLocalPosition() != position) {
				nozzle->tryGetTransform()->setLocalPosition(position);
			}
			if (auto fx = nozzle->getComponent<ParticleSystem3DComponent>()) {
				fx->setRuntimeParameter("ExhaustRate", { load * (vehicle.state.boosting ? 6.f : 23.f) });
				fx->setRuntimeParameter("NitroRate", { vehicle.state.boosting ? 88.f : 0.f });
			}
		}
	}
	constexpr float degrees = 180.f / std::numbers::pi_v<float>;
	for (size_t i = 0; i < mWheelVisuals.size(); ++i) {
		if (auto contact = mTireEffects[i].lock()) {
			const auto& wheel = vehicle.state.wheels[i];
			auto position = vehicle.config.mount(i);
			position.y -= wheel.length + vehicle.config.radius - .06f;
			if (contact->tryGetTransform()->getLocalPosition() != position) {
				contact->tryGetTransform()->setLocalPosition(position);
			}
			if (auto fx = contact->getComponent<ParticleSystem3DComponent>()) {
				struct Spray {
					MATH::Vector3f color;
					float alpha;
					float radius;
					float density;
				};
				// Same order as RoadSurface. Dry pavement emits smoke only during slip.
				static const Spray surfaces[] { { { .47f, .47f, .47f }, .38f, .16f, 0 }, { { .48f, .48f, .48f }, .44f, .19f, 0 },
					{ { .69f, .88f, 1.f }, .52f, .07f, .60f }, { { .25f, .13f, .055f }, .90f, .13f, 1.9f },
					{ { .77f, .62f, .32f }, .62f, .20f, 1.8f }, { { .92f, .95f, 1.f }, .82f, .16f, 2.f }, { { .58f, .72f, .81f }, .43f, .10f, 2.1f },
					{ { .60f, .42f, .24f }, .61f, .17f, 1.5f } };
				const auto& spray = surfaces[static_cast<size_t>(wheel.surface)];
				const float rate = wheel.normalLoad > 0
					? std::min(38.f, std::max(0.f, vehicle.state.speed - .65f) * spray.density + 3.f * std::max(0.f, wheel.slipSpeed - 1.6f))
					: 0.f;
				fx->setRuntimeParameter("Rate", { rate });
				fx->setRuntimeParameter("Tint", { spray.color.x, spray.color.y, spray.color.z, spray.alpha });
				fx->setRuntimeParameter("Size", { spray.radius, spray.radius });
			}
		}
		if (auto visual = mWheelVisuals[i].lock()) {
			const auto& wheel = vehicle.state.wheels[i];
			const float radius = vehicle.config.radius;
			if (mSettings.FitProvingGroundMeshes) {
				resize(mWheelVisuals[i], { radius * .682f, radius * 2, radius * 2 });
			}
			auto center = vehicle.config.mount(i);
			center.y -= wheel.length;
			const MATH::QuaternionF steer(MATH::Vector3f { 0, wheel.steer * degrees, 0 });
			const MATH::QuaternionF spin(MATH::Vector3f { wheel.rotation * degrees, 0, 0 });
			if (auto rolling = mRollingVisuals[i].lock()) {
				visual->tryGetTransform()->setLocalPose(center, steer);
				rolling->tryGetTransform()->setLocalPose({}, spin);
			}
			else {
				visual->tryGetTransform()->setLocalPose(center, steer * spin);
			}
		}
	}
}
}
#endif
