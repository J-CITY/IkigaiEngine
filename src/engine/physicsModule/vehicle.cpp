#include "vehicle.h"
#include "worldQueries.h"
#include <algorithm>
#include <numbers>
#include <stdexcept>

namespace IKIGAI::PHYSICS {
ChassisDimensions chassisDimensions(ChassisStyle style) {
	switch (style) {
	case ChassisStyle::Sport:
		return { 1280, { .95f, .19f, 2.05f } };
	case ChassisStyle::Crossover:
		return { 1900, { .99f, .32f, 2.23f } };
	case ChassisStyle::Truck:
		return { 4100, { 1.18f, .44f, 2.95f } };
	default:
		return {};
	}
}
VehicleConfig vehiclePreset(ChassisStyle style) {
	VehicleConfig config;
	config.chassis = style;
	switch (style) {
	case ChassisStyle::Sport:
		config.suspension = SuspensionStyle::Sport;
		config.tires = TireStyle::Performance;
		config.engine = EngineStyle::Sport;
		config.brakes = BrakeStyle::Sport;
		config.centerOfMass.y = -.12f;
		break;
	case ChassisStyle::Crossover:
		config.suspension = SuspensionStyle::Touring;
		config.tires = TireStyle::AllTerrain;
		config.drive = DriveLayout::All;
		config.engine = EngineStyle::Utility;
		config.centerOfMass.y = .08f;
		break;
	case ChassisStyle::Truck:
		config.suspension = SuspensionStyle::HeavyDuty;
		config.tires = TireStyle::AllTerrain;
		config.engine = EngineStyle::Diesel;
		config.brakes = BrakeStyle::HeavyDuty;
		config.centerOfMass = { 0, .19f, .16f };
		break;
	default:
		break;
	}
	return config;
}
VehicleConfig VehicleConfig::resolved() const {
	auto result = *this;
	if (chassis != ChassisStyle::Authored) {
		const auto h = chassisDimensions(chassis).halfSize;
		result.trackWidth = h.x * 1.86f;
		result.wheelBase = h.z * 1.54f;
		constexpr std::array radii { .32f, .39f, .52f };
		result.radius = radii.at(static_cast<size_t>(chassis) - 1);
	}
	if (suspension != SuspensionStyle::Authored) {
		struct SpringKit {
			float length;
			float travel;
			float rate;
			float damping;
			float antiRoll;
			float loadLimit;
		};
		constexpr std::array kits {
			SpringKit { .28f, .12f, 55000, 4200, 22000, 21000 }, // Sport
			SpringKit { .44f, .22f, 37000, 3500, 12000, 21000 }, // Touring
			SpringKit { .55f, .29f, 90000, 8000, 30000, 48000 } // Heavy duty
		};
		const auto& kit = kits.at(static_cast<size_t>(suspension) - 1);
		result.restLength = kit.length;
		result.maxCompression = kit.travel;
		result.maxDroop = kit.travel;
		result.stiffness = kit.rate;
		result.compressionDamping = kit.damping;
		result.reboundDamping = kit.damping * 1.45f;
		result.antiRollStiffness = kit.antiRoll;
		result.maxSuspensionForce = kit.loadLimit;
	}
	switch (engine) {
	case EngineStyle::Sport:
		result.driveTorque = 2200;
		break;
	case EngineStyle::Utility:
		result.driveTorque = 1650;
		break;
	case EngineStyle::Diesel:
		result.driveTorque = 4100;
		break;
	default:
		break;
	}
	return result;
}
RoadResponse tireResponse(TireStyle tire, RoadSurface surface, float colliderFriction) {
	// Grip for road, performance, all-terrain and winter tires. Last column is Crr.
	static constexpr float responses[][5] = {
		{ 1, 1.08f, .94f, .92f, 0 }, // Existing collider friction
		{ 1, 1.18f, .93f, .91f, .012f }, // Dry asphalt
		{ .10f, .07f, .12f, .21f, .014f }, // Ice
		{ .35f, .21f, .62f, .40f, .11f }, // Mud
		{ .48f, .31f, .65f, .49f, .095f }, // Sand
		{ .30f, .17f, .42f, .64f, .052f }, // Snow
		{ .70f, .73f, .67f, .71f, .018f }, // Wet asphalt
		{ .66f, .49f, .83f, .65f, .038f } // Dirt road
	};
	if (tire < TireStyle::Road || tire > TireStyle::Winter || surface < RoadSurface::Collider || surface > RoadSurface::DirtRoad) {
		throw std::invalid_argument("Unknown tire or surface");
	}
	const auto& row = responses[static_cast<size_t>(surface)];
	return { row[static_cast<size_t>(tire)] * (surface == RoadSurface::Collider ? colliderFriction : 1.f), row[4] };
}
float VehicleConfig::engineTorqueAt(float rpm) const {
	const float position = std::clamp((rpm - idleRpm) / (redlineRpm - idleRpm), 0.f, 1.f) * (torqueCurve.size() - 1);
	const size_t left = static_cast<size_t>(position);
	return driveTorque / referenceReduction * std::lerp(torqueCurve[left], torqueCurve[std::min(left + 1, torqueCurve.size() - 1)], position - left);
}
void VehicleConfig::validate() const {
	if (wheelContact != WheelContactMode::Raycast && wheelContact != WheelContactMode::SphereSweep) {
		throw std::invalid_argument("Invalid wheel contact mode");
	}
	if (!(differentialLock >= 0.f && differentialLock <= 1.f)) {
		throw std::invalid_argument("Invalid differential lock");
	}
	if (!(idleRpm >= 300 && idleRpm <= 3000 && redlineRpm >= idleRpm + 500 && redlineRpm <= 16000 && shiftSeconds >= 0 && shiftSeconds <= 2
			&& finalDrive >= 1 && finalDrive <= 8 && reverseRatio >= .25f && reverseRatio <= 8)
		|| forwardRatios.size() != 5 || torqueCurve.size() != 5) {
		throw std::invalid_argument("Invalid drivetrain configuration");
	}
	float previous = 9.f;
	for (float ratio : forwardRatios) {
		if (!(ratio >= .25f && ratio <= 8.f && ratio < previous)) {
			throw std::invalid_argument("Invalid forward ratios");
		}
		previous = ratio;
	}
	for (float torque : torqueCurve) {
		if (!(torque >= 0 && torque <= 1.f)) {
			throw std::invalid_argument("Invalid torque curve");
		}
	}
	if (chassis < ChassisStyle::Authored || chassis > ChassisStyle::Truck || suspension < SuspensionStyle::Authored
		|| suspension > SuspensionStyle::HeavyDuty || tires < TireStyle::Road || tires > TireStyle::Winter || brakes < BrakeStyle::Standard
		|| brakes > BrakeStyle::HeavyDuty || engine < EngineStyle::Authored || engine > EngineStyle::Diesel || drive < DriveLayout::Rear
		|| drive > DriveLayout::All) {
		throw std::invalid_argument("Unknown vehicle part");
	}
	for (float value : { massOverrideKg, wheelBase, trackWidth, radius, restLength, maxCompression, maxDroop, stiffness, compressionDamping,
		 reboundDamping, antiRollStiffness, maxSuspensionForce, driveTorque }) {
		if (!std::isfinite(value) || value < 0) {
			throw std::invalid_argument("Invalid vehicle configuration");
		}
	}
	if (!std::isfinite(centerOfMass.x) || !std::isfinite(centerOfMass.y) || !std::isfinite(centerOfMass.z)) {
		throw std::invalid_argument("Invalid centre of mass");
	}
	if (wheelBase <= 0 || trackWidth <= 0 || radius <= 0 || restLength <= 0 || maxCompression > restLength || stiffness <= 0
		|| maxSuspensionForce <= 0) {
		throw std::invalid_argument("Invalid wheel geometry or suspension");
	}
}
Vec3 VehicleConfig::mount(std::size_t wheel) const {
	return { (wheel % 2 ? -.5f : .5f) * trackWidth, 0, (wheel < 2 ? .5f : -.5f) * wheelBase };
}

std::optional<float> VehicleState::axleSlipAngle(VehicleAxle axle) const {
	const size_t first = axle == VehicleAxle::Front ? 0 : 2;
	const auto& left = wheels[first];
	const auto& right = wheels[first + 1];
	const float load = left.normalLoad + right.normalLoad;
	if (load <= 0.f) {
		return std::nullopt;
	}
	return (left.normalLoad * left.slipAngle + right.normalLoad * right.slipAngle) / load;
}
void AxleGripCurve::validate() const {
	if (!(breakawayDegrees >= minAngleDegrees && breakawayDegrees <= maxAngleDegrees && remainingGrip >= 0 && remainingGrip <= 1.f)) {
		throw std::invalid_argument("Invalid axle grip curve");
	}
}
float AxleGripCurve::gripAt(float absoluteDegrees) const {
	const float t = std::clamp((absoluteDegrees - breakawayDegrees) / breakawayDegrees, 0.f, 1.f);
	return std::lerp(1.f, remainingGrip, t * t * (3.f - 2.f * t));
}
void SteeringSpeedRange::validate() const {
	if (!(startKmh >= 0.f && fullKmh <= maxKmh && fullKmh - startKmh >= 1.f)) {
		throw std::invalid_argument("Invalid high-speed steering speed range");
	}
}
void DriftTuning::validate() const {
	if (!(antiSkidStrength >= 0 && antiSkidStrength <= 1 && breakawaySensitivity >= 0 && breakawaySensitivity <= 1 && powerAngleDegrees >= minAngle
			&& powerAngleDegrees <= maxAngle && recoverySeconds >= minRecovery && recoverySeconds <= maxRecovery)) {
		throw std::invalid_argument("Invalid arcade drift tuning");
	}
}

SteeringResponse advanceSteering(Vehicle& vehicle, float speed, float assist, float dt) {
	const auto& range = vehicle.steeringSpeedRange;
	const float speedBlend = std::clamp((speed * 3.6f - range.startKmh) / (range.fullKmh - range.startKmh), 0.f, 1.f);
	const float steeringScale = std::lerp(1.f, vehicle.highSpeedSteering, speedBlend);
	const float steeringLimit = steeringScale * std::lerp(.60f / (1.f + .015f * speed), .74f / (1.f + .047f * speed), assist);
	const float target = std::clamp(vehicle.steering, -1.f, 1.f) * steeringLimit;
	auto& angle = vehicle.state.steeringAngle;
	if (vehicle.steeringMode == SteeringMode::HoldAngle) {
		angle = std::clamp(angle + 2.1f * dt * std::clamp(vehicle.steering, -1.f, 1.f) * steeringLimit / .60f, -.60f, .60f);
	}
	else {
		const bool returning = vehicle.steering == 0 || angle * target < 0;
		const float slew = std::lerp(2.1f, returning ? 13.f : 9.f, assist);
		angle += std::clamp(target - angle, -slew * dt, slew * dt);
	}
	return { std::clamp(angle / steeringLimit, -1.f, 1.f), steeringScale };
}

float driftYawCorrection(const Vehicle& vehicle, float steerFraction) {
	const auto& state = vehicle.state;
	// Track the changing travel heading plus a driver-controlled sideslip angle.
	// Countersteering reduces that angle; releasing the throttle blends normal tyre response back in.
	const float direction = std::copysign(1.f, state.driftEngagement);
	const float throttle = std::clamp(vehicle.throttle, 0.f, 1.f);
	const float powerAngle = vehicle.driftTuning.powerAngleDegrees * std::numbers::pi_v<float> / 180.f;
	const float baseAngle = std::lerp(.22f, powerAngle, throttle);
	const float steerIntoSlide = direction * steerFraction;
	// Scale countersteer authority with the power angle so even a wide slide can be caught under throttle.
	const float steerAuthority = steerIntoSlide < 0 ? std::lerp(.5f, powerAngle + .03f, throttle) : .24f;
	const float targetSlip = state.driftEngagement * (baseAngle + steerAuthority * steerIntoSlide);
	const bool recovering = throttle < .05f || steerIntoSlide < -.1f;
	const float recoveryResponse = recovering ? std::clamp(1.f / (1.8f * vehicle.driftTuning.recoverySeconds), .5f, 2.f) : 1.f;
	return 4.f * recoveryResponse * (targetSlip - state.driftAngle);
}

void updateDriftEngagement(Vehicle& vehicle, float longitudinalSpeed, float steerFraction, bool forwardGear, float assist, float dt) {
	const bool axleContact = (vehicle.state.wheels[0].normalLoad > 0 || vehicle.state.wheels[1].normalLoad > 0)
		&& (vehicle.state.wheels[2].normalLoad > 0 || vehicle.state.wheels[3].normalLoad > 0);
	auto& engagement = vehicle.state.driftEngagement;
	const auto& tuning = vehicle.driftTuning;
	const float entrySteer = std::lerp(.32f, .04f, tuning.breakawaySensitivity);
	float targetEngagement = 0;
	if (assist > 0 && axleContact && forwardGear && longitudinalSpeed > 5.f && vehicle.brake < .1f && vehicle.throttle >= 0) {
		if (vehicle.handbrake > .35f && longitudinalSpeed > 10.f && std::abs(steerFraction) > entrySteer) {
			targetEngagement = std::copysign(1.f, std::abs(engagement) > .05f ? engagement : steerFraction);
		}
		else if (std::abs(engagement) > .05f && vehicle.throttle > .05f && vehicle.handbrake < .35f) {
			targetEngagement = std::copysign(1.f, engagement);
		}
	}
	const bool straightened = vehicle.handbrake < .1f && steerFraction * engagement < -.3f && std::abs(vehicle.state.driftAngle) < .09f;
	if (!tuning.driftEnabled || straightened || !axleContact || !forwardGear || assist == 0 || longitudinalSpeed <= 0) {
		engagement = 0;
	}
	else {
		const float transition = (targetEngagement == 0 ? 1.f / tuning.recoverySeconds : std::lerp(2.f, 10.f, tuning.breakawaySensitivity)) * dt;
		engagement += std::clamp(targetEngagement - engagement, -transition, transition);
	}
}

namespace {
	float advanceDrivetrain(Vehicle& car, float longitudinalSpeed, float dt) {
		const auto& config = car.config;
		auto& state = car.state;
		const bool direct = car.transmission == TransmissionMode::Direct;
		const float pedal = std::clamp(direct ? std::abs(car.throttle) : car.throttle, 0.f, 1.f);
		const auto& wheels = state.wheels;
		const float front = .5f * (wheels[0].angularSpeed + wheels[1].angularSpeed);
		const float rear = .5f * (wheels[2].angularSpeed + wheels[3].angularSpeed);
		constexpr float toRpm = 30.f / std::numbers::pi_v<float>;
		float drivenOmega = .5f * (front + rear);
		if (config.drive == DriveLayout::Front) {
			drivenOmega = front;
		}
		else if (config.drive == DriveLayout::Rear) {
			drivenOmega = rear;
		}
		const float shaftRpm = std::abs(drivenOmega) * toRpm * config.finalDrive;
		auto ratioFor = [&](int gear) {
			if (gear == 0) {
				return 0.f;
			}
			return gear < 0 ? -config.reverseRatio : config.forwardRatios[gear - 1];
		};
		int requested = std::clamp(car.gear, -1, 5);
		if (direct || (car.transmission == TransmissionMode::ForwardReverse && requested > 0)) {
			const bool reverse = direct && (car.throttle < 0 || (car.throttle == 0 && state.targetGear < 0));
			requested = reverse ? -1 : std::max(1, state.targetGear);
			if (requested > 0 && state.shiftRemaining == 0.f) {
				// Schedule automatic shifts from road speed so wheelspin cannot cycle the gearbox.
				const float roadRpm = std::abs(longitudinalSpeed) / config.radius * toRpm * config.finalDrive;
				while (requested < 5 && roadRpm * ratioFor(requested) > .93f * config.redlineRpm) {
					++requested;
				}
				while (requested > 1 && roadRpm * ratioFor(requested - 1) < .68f * config.redlineRpm) {
					--requested;
				}
			}
		}
		if (state.engineRpm == 0.f) {
			state.engineRpm = config.idleRpm;
			state.targetGear = state.engagedGear = requested;
		}
		else if (requested != state.targetGear) {
			state.targetGear = requested;
			state.shiftRemaining = config.shiftSeconds;
		}
		const float disconnectedTime = std::min(dt, state.shiftRemaining);
		state.shiftRemaining -= disconnectedTime;
		state.engagedGear = state.shiftRemaining > 0.f ? 0 : state.targetGear;
		const float ratio = ratioFor(state.targetGear);
		const float coupledRpm = shaftRpm * std::abs(ratio);
		const float targetRpm = ratio == 0.f
			? std::lerp(config.idleRpm, config.redlineRpm, pedal)
			: std::clamp(coupledRpm, std::min(config.redlineRpm, config.idleRpm * (1.f + .65f * pedal)), config.redlineRpm);
		state.engineRpm = std::lerp(state.engineRpm, targetRpm, 1.f - std::exp(-dt * (ratio == 0.f ? 4.f : 12.f)));
		const float limiter = std::clamp((config.redlineRpm - state.engineRpm) / (.04f * config.redlineRpm), 0.f, 1.f);
		state.axleDriveTorque = config.engineTorqueAt(state.engineRpm) * ratio * config.finalDrive * pedal * limiter * (1.f - disconnectedTime / dt);
		return state.axleDriveTorque;
	}
}
namespace {
	TrackAction chooseTrick(VehicleState& state, TrackAction action) {
		if (action == TrackAction::Random) {
			constexpr std::array tricks { TrackAction::Backflip, TrackAction::Frontflip, TrackAction::RollLeft, TrackAction::RollRight,
				TrackAction::Spin };
			do {
				action = tricks[std::uniform_int_distribution<size_t>(0, tricks.size() - 1)(state.trickRandom)];
			} while (action == state.lastTrick);
		}
		state.lastTrick = action;
		return action;
	}
	Vec3 trickAxis(TrackAction action) {
		// Local +Z points forward and +X points left as seen from the chase camera.
		switch (action) {
		case TrackAction::Backflip:
			return { -1, 0, 0 };
		case TrackAction::Frontflip:
			return { 1, 0, 0 };
		case TrackAction::RollLeft:
			return { 0, 0, -1 };
		case TrackAction::RollRight:
			return { 0, 0, 1 };
		case TrackAction::Spin:
			return { 0, 1, 0 };
		default:
			throw std::invalid_argument("Expected a vehicle trick");
		}
	}
}
void stepTrackPads(Body& chassis, Vehicle& vehicle, float gravity, float dt) {
	auto& state = vehicle.state;
	const Vec3 up { 0, 1, 0 };
	const bool supported = std::ranges::any_of(state.wheels, [](const auto& wheel) { return wheel.normalLoad > 0; });
	if (state.flipDuration > 0) {
		state.flipElapsed += dt;
		if (state.flipElapsed >= state.flipDuration || (supported && chassis.getVelocity().y < 0)) {
			state.flipDuration = 0;
			state.flipDegrees = 0;
		}
		else {
			// Leave clearance for the bumpers at takeoff and touchdown.
			const float t = std::clamp((state.flipElapsed / state.flipDuration - .16f) / .68f, 0.f, 1.f);
			state.flipDegrees = 360.f * state.flipTurns * t * t * (3.f - 2.f * t);
			const auto tilt = chassis.getDirectionInWorldSpace(up).cross(up);
			chassis.setRotation(tilt * 5.f);
		}
	}
	const auto previous = state.occupiedPad;
	state.occupiedPad = 0;
	for (size_t i = 0; i < vehicle.pads.size(); ++i) {
		const auto& pad = vehicle.pads[i];
		const auto delta = chassis.getPosition() - pad.center;
		if (std::abs(delta.y) > 1.6f || std::abs(delta.dot(pad.forward)) > pad.halfLength
			|| std::abs(delta.dot(up.cross(pad.forward))) > pad.halfWidth) {
			continue;
		}
		if (previous == i + 1) {
			state.occupiedPad = previous;
			return;
		}
		const auto velocity = chassis.getVelocity();
		const float speed = velocity.dot(pad.forward);
		if (!supported || speed <= 0 || state.flipDuration > 0) {
			continue;
		}
		state.occupiedPad = i + 1;
		if (pad.action == TrackAction::Boost) {
			chassis.setVelocity(velocity + pad.forward * pad.speed);
		}
		else if (gravity > 0) {
			// Keep the scripted jump within the straight even after a nitro run.
			chassis.setVelocity(pad.forward * std::clamp(speed, 18.f, 42.f) + up * pad.speed);
			chassis.setRotation({});
			state.flipDuration = 2.f * pad.speed / gravity;
			state.flipElapsed = 0;
			// Only open ramps accept a player override. A banked lip fixes the roll direction.
			const auto action = pad.action == TrackAction::Random ? vehicle.requestedTrick.value_or(pad.action) : pad.action;
			state.flipAxis = trickAxis(chooseTrick(state, action));
			const bool banked = pad.action == TrackAction::RollLeft || pad.action == TrackAction::RollRight;
			state.flipTurns = banked && state.flipDuration >= 2.f && std::bernoulli_distribution(.3)(state.trickRandom) ? 2 : 1;
		}
		return;
	}
}
void stepVehicle(const PhysicWorld& world, const Body& chassis, Vehicle& vehicle, float dt, Vec3& force, Vec3& torque) {
	const auto& config = vehicle.config;
	const float assist = vehicle.profile == VehicleProfile::Casual ? 1.f : std::clamp(vehicle.assistance, 0.f, 1.f);
	const Vec3 up = chassis.getDirectionInWorldSpace({ 0, 1, 0 });
	const float speed = std::sqrt(chassis.getVelocity().squareMagnitude());
	vehicle.state.speed = speed;
	vehicle.state.yawRate = chassis.getRotation().dot(up);
	const auto [steerFraction, steeringScale] = advanceSteering(vehicle, speed, assist, dt);
	const float angle = vehicle.state.steeringAngle;
	const float travel = config.restLength + config.maxDroop + config.radius;
	QUERY::Filter filter;
	filter.ignore = chassis.id;
	filter.mask = chassis.mask;
	filter.layer = chassis.layer;
	constexpr float wheelInertia = 1.2f;
	std::array<QUERY::Hit, 4> contacts {};
	for (size_t i = 0; i < contacts.size(); ++i) {
		auto& wheel = vehicle.state.wheels[i];
		const Vec3 mount = chassis.getPointInWorldSpace(config.mount(i) - chassis.centerOfMass);
		auto& hit = contacts[i];
		// Start the sphere one radius above the mount so both modes cover full compression.
		// On level ground its centre travels the same distance as the original ray tip.
		if (config.wheelContact == WheelContactMode::SphereSweep) {
			hit = QUERY::sphereSweep(world, mount + up * config.radius, config.radius, -up * travel, filter, .2f);
		}
		else {
			hit = QUERY::raycast(world, mount, -up * travel, filter);
		}
		wheel.length = config.restLength + config.maxDroop;
		wheel.normalLoad = 0;
		wheel.slipSpeed = 0;
		wheel.slipAngle = 0;
		wheel.surface = hit ? world.bodies().at(hit.body).roadSurface : RoadSurface::Collider;
		const float alignment = up.dot(hit.normal);
		if (!hit || alignment <= .2f) {
			continue;
		}
		const float length = hit.distance - config.radius;
		const float compression = config.restLength - length;
		wheel.length = std::max(length, config.restLength - config.maxCompression);
		const Vec3 pointVelocity = chassis.getVelocity() + chassis.getRotation().cross(hit.point - chassis.getPosition());
		const float extensionSpeed = pointVelocity.dot(hit.normal) / alignment;
		const float damping = extensionSpeed < 0 ? config.compressionDamping : config.reboundDamping;
		const float bumpStop = std::max(0.f, compression - config.maxCompression) * 3 * config.stiffness;
		wheel.normalLoad
			= std::clamp((compression * config.stiffness + bumpStop - damping * extensionSpeed) / alignment, 0.f, config.maxSuspensionForce);
	}
	for (size_t axle = 0; axle < 4; axle += 2) {
		auto& left = vehicle.state.wheels[axle];
		auto& right = vehicle.state.wheels[axle + 1];
		if (left.normalLoad > 0 && right.normalLoad > 0) {
			const float transfer = std::clamp((right.length - left.length) * config.antiRollStiffness,
				-std::min(left.normalLoad, config.maxSuspensionForce - right.normalLoad),
				std::min(right.normalLoad, config.maxSuspensionForce - left.normalLoad));
			left.normalLoad += transfer;
			right.normalLoad -= transfer;
		}
	}
	const float drivenWheelCount = config.drive == DriveLayout::All ? 4.f : 2.f;
	const float longitudinalSpeed = chassis.getVelocity().dot(chassis.getDirectionInWorldSpace({ 0, 0, 1 }));
	const float axleTorque = advanceDrivetrain(vehicle, longitudinalSpeed, dt);
	const bool forwardGear = vehicle.state.targetGear > 0;
	const bool grounded = std::ranges::any_of(vehicle.state.wheels, [](const auto& wheel) { return wheel.normalLoad > 0; });
	auto& state = vehicle.state;
	state.boosting = vehicle.nitroRequested && forwardGear && axleTorque > 0 && vehicle.brake == 0 && vehicle.handbrake == 0 && grounded
		&& state.nitroCharge > 0;
	const float boostFraction = state.boosting ? std::min(1.f, state.nitroCharge * 4.f / dt) : 0.f;
	if (state.boosting) {
		state.nitroCharge = std::max(0.f, state.nitroCharge - dt / 4.f);
	}
	else if (!vehicle.nitroRequested) {
		state.nitroCharge = std::min(1.f, state.nitroCharge + dt / 10.f);
	}
	// Arcade gearing delivers strong launch torque and progressively trades it for speed.
	// All acceleration still passes through the selected driven wheels and the contact patch.
	const Vec3 sideways = chassis.getDirectionInWorldSpace({ 1, 0, 0 });
	const Vec3 planarVelocity = chassis.getVelocity() - up * chassis.getVelocity().dot(up);
	const float planarSpeed = planarVelocity.magnitude();
	const Vec3 travelDirection = planarSpeed > .1f ? planarVelocity * (1.f / planarSpeed) : Vec3 {};
	const float slip = std::atan2(-planarVelocity.dot(sideways), longitudinalSpeed);
	state.driftAngle = planarSpeed > 1.f ? slip : 0.f;
	updateDriftEngagement(vehicle, longitudinalSpeed, steerFraction, forwardGear, assist, dt);
	const float drift = std::abs(state.driftEngagement) * assist;
	Vec3 contactForce {};
	float tireYawTorque = 0;
	float availableGrip = 0;
	float lateralCapacity = 0;
	const bool reverse = state.targetGear < 0;
	const float progress = std::clamp((reverse ? -longitudinalSpeed : longitudinalSpeed) / (reverse ? 15.f : 72.f + 14.f * boostFraction), 0.f, 1.f);
	const float arcadeDrive = (reverse ? 2.8f : 6.4f) * (1.f - progress * progress);
	const float drivePerWheel = (1.f - .35f * drift) * axleTorque * std::lerp(1.f, arcadeDrive, assist) * (1.f + boostFraction) / drivenWheelCount;
	// Share the extra grip between steering and acceleration. The handbrake can still lock the rear wheels.
	const float gripMultiplier = 1.f + assist * (1.8f + .65f * boostFraction);
	constexpr std::array brakeTorques { 1900.f, 3300.f, 5500.f }; // Standard, sport, heavy duty (Nm per front wheel)
	const float maxFrontBrakeTorque = brakeTorques.at(static_cast<size_t>(config.brakes)) * std::clamp(vehicle.brake, 0.f, 1.f);
	std::array<float, 2> axleDrive {};
	std::array<float, 4> roadSpeeds {};
	for (size_t axle = 0; axle < 2; ++axle) {
		if ((axle == 0 && config.drive == DriveLayout::Rear) || (axle == 1 && config.drive == DriveLayout::Front)) {
			continue;
		}
		// Apply traction assistance upstream of the differential so an open axle supplies equal torque.
		float limit[2] {};
		for (size_t side = 0; side < 2; ++side) {
			const size_t i = 2 * axle + side;
			const auto& wheel = state.wheels[i];
			if (wheel.normalLoad > 0.f) {
				const auto response = tireResponse(config.tires, wheel.surface, world.bodies().at(contacts[i].body).friction);
				limit[side] = wheel.normalLoad * response.grip * config.radius * gripMultiplier;
			}
		}
		const float assistedLimit = std::lerp(std::min(limit[0], limit[1]), .5f * (limit[0] + limit[1]), config.differentialLock);
		axleDrive[axle]
			= limit[0] + limit[1] > 0.f ? std::lerp(drivePerWheel, std::clamp(drivePerWheel, -assistedLimit, assistedLimit), assist) : drivePerWheel;
	}
	for (size_t i = 0; i < contacts.size(); ++i) {
		auto& wheel = vehicle.state.wheels[i];
		const auto& hit = contacts[i];
		const auto localMount = config.mount(i);
		wheel.steer = i < 2 ? std::atan2(config.wheelBase * std::sin(angle), config.wheelBase * std::cos(angle) - localMount.x * std::sin(angle)) : 0;
		const bool front = i < 2;
		const float drive = axleDrive[i / 2];
		const float brakeLimit = maxFrontBrakeTorque * (front ? 1.f : .65f)
			+ (front ? 0.f : brakeTorques.at(static_cast<size_t>(config.brakes)) * std::clamp(vehicle.handbrake, 0.f, 1.f));
		wheel.angularSpeed += drive * dt / wheelInertia;
		if (wheel.normalLoad > 0) {
			const Vec3 arm = hit.point - chassis.getPosition();
			const Vec3 velocity = chassis.getVelocity() + chassis.getRotation().cross(arm);
			const Vec3 heading = chassis.getDirectionInWorldSpace({ std::sin(wheel.steer), 0, std::cos(wheel.steer) });
			const Vec3 side = MATH::Vector3f::Normalize(hit.normal.cross(heading));
			const Vec3 forward = side.cross(hit.normal);
			const float longitudinalSpeed = velocity.dot(forward);
			roadSpeeds[i] = longitudinalSpeed;
			// Implicit wheel reaction keeps the stiff slip law stable through zero speed.
			const float stiffness = 80000.f / std::max(1.f, std::abs(longitudinalSpeed));
			const auto response = tireResponse(config.tires, wheel.surface, world.bodies().at(hit.body).friction);
			const float grip = response.grip * wheel.normalLoad * gripMultiplier;
			// Torque required to hold the wheel at zero against the road's reaction.
			const float lockedForce = std::clamp(-stiffness * longitudinalSpeed, -grip, grip);
			const float holdTorque = wheel.angularSpeed * wheelInertia / dt - lockedForce * config.radius;
			wheel.angularSpeed -= std::clamp(holdTorque, -brakeLimit, brakeLimit) * dt / wheelInertia;
			float longitudinal = stiffness * (wheel.angularSpeed * config.radius - longitudinalSpeed)
				/ (1 + stiffness * dt * config.radius * config.radius / wheelInertia);
			wheel.slipSpeed = std::hypot(wheel.angularSpeed * config.radius - longitudinalSpeed, velocity.dot(side));
			wheel.slipAngle = -std::atan2(velocity.dot(side), std::max(1.f, std::abs(longitudinalSpeed)));
			float lateral = 60000.f * wheel.slipAngle;
			// Bound lateral impulse by the supported quarter mass near standstill.
			const float lateralLimit = std::abs(velocity.dot(side)) * chassis.getMass() / (4 * dt);
			lateral = std::clamp(lateral, -lateralLimit, lateralLimit);

			lateral *= 1.f - (front ? .25f : .65f) * drift;
			// Scale only lateral grip so fast saturated turns respond without changing straight-line traction.
			const float demand = std::hypot(longitudinal, lateral / steeringScale);
			if (demand > grip) {
				const float scale = grip / demand;
				longitudinal *= scale;
				lateral *= scale;
			}
			const auto& curve = front ? vehicle.frontGrip : vehicle.rearGrip;
			const float lateralFraction = curve.gripAt(std::abs(wheel.slipAngle) * 180.f / std::numbers::pi_v<float>);
			lateral *= lateralFraction;
			lateralCapacity += grip * lateralFraction;
			wheel.angularSpeed -= longitudinal * config.radius * dt / wheelInertia;
			const float rollingDrag = response.rollingResistance * wheel.normalLoad * std::tanh(longitudinalSpeed);
			const Vec3 support = hit.normal * wheel.normalLoad;
			// Redirect part of the lateral scrub across the path during an arcade slide.
			// A handbrake or service brake still removes speed through the longitudinal contact force.
			Vec3 cornerForce = side * lateral;
			cornerForce -= travelDirection * (std::min(0.f, cornerForce.dot(travelDirection)) * drift);
			const Vec3 tireForce = forward * (longitudinal - rollingDrag) + cornerForce;
			contactForce += tireForce;
			availableGrip += grip;
			// A shorter vertical lever arm limits arcade body roll and pitch without changing suspension geometry or yaw leverage.
			const Vec3 tireArm = arm - up * (arm.dot(up) * .78f * assist);
			force += support + tireForce;
			const Vec3 tireTorque = tireArm.cross(tireForce);
			tireYawTorque += tireTorque.dot(up);
			torque += arm.cross(support) + tireTorque;
		}
		else if (brakeLimit > 0) {
			const float delta = brakeLimit * dt / wheelInertia;
			wheel.angularSpeed -= std::clamp(wheel.angularSpeed, -delta, delta);
		}
	}
	// Equal and opposite axle impulses conserve angular momentum (equal wheel inertias).
	// Partial lock damps the speed difference over time; full lock enforces a common speed.
	const float lock = config.differentialLock;
	const float coupling = lock >= 1.f ? 1.f : -std::expm1(-20.f * dt * lock / (1.f - lock));
	for (size_t axle = 0; axle < 2; ++axle) {
		if ((axle == 0 && config.drive == DriveLayout::Rear) || (axle == 1 && config.drive == DriveLayout::Front)) {
			continue;
		}
		auto& left = state.wheels[2 * axle];
		auto& right = state.wheels[2 * axle + 1];
		const float transfer = .5f * (left.angularSpeed - right.angularSpeed) * coupling;
		left.angularSpeed -= transfer;
		right.angularSpeed += transfer;
	}
	for (size_t i = 0; i < state.wheels.size(); ++i) {
		auto& wheel = state.wheels[i];
		wheel.longitudinalSlipSpeed = wheel.normalLoad > 0.f ? wheel.angularSpeed * config.radius - roadSpeeds[i] : 0.f;
		wheel.rotation = std::remainder(wheel.rotation + wheel.angularSpeed * dt, 2 * std::numbers::pi_v<float>);
	}
	// With drift disabled, catch excess yaw relative to the actual curved path.
	const bool stabilize = !vehicle.driftTuning.driftEnabled && vehicle.driftTuning.antiSkidStrength > 0.f && forwardGear && longitudinalSpeed > 2.f
		&& (state.wheels[0].normalLoad > 0 || state.wheels[1].normalLoad > 0) && (state.wheels[2].normalLoad > 0 || state.wheels[3].normalLoad > 0);
	if ((drift > 0 || stabilize) && planarSpeed > 1.f) {
		const float pathYawRate = travelDirection.cross(contactForce).dot(up) / (chassis.getMass() * planarSpeed);
		const float yawRate = state.yawRate;
		float wantedYawRate = pathYawRate;
		float strength = drift;
		if (stabilize) {
			// Follow the steered arc within the contact grip left after acceleration or braking.
			strength = vehicle.driftTuning.antiSkidStrength * std::clamp((longitudinalSpeed - 2.f) / 4.f, 0.f, 1.f);
			const Vec3 turnSide = up.cross(travelDirection);
			const float alongForce = contactForce.dot(travelDirection);
			const float lateralFraction = availableGrip > 0.f ? lateralCapacity / availableGrip : 0.f;
			const float lateralBudget
				= steeringScale * lateralFraction * std::sqrt(std::max(0.f, availableGrip * availableGrip - alongForce * alongForce));
			const float massSpeed = chassis.getMass() * planarSpeed;
			const float steeringYawRate = longitudinalSpeed * std::tan(angle) / config.wheelBase;
			const float desiredLateral = std::clamp(massSpeed * steeringYawRate, -lateralBudget, lateralBudget);
			const float lateralCorrection = (desiredLateral - contactForce.dot(turnSide)) * strength;
			force += turnSide * lateralCorrection;
			wantedYawRate += lateralCorrection / massSpeed;
			wantedYawRate -= 5.f * (slip - std::clamp(slip, -.025f, .025f));
		}
		else {
			wantedYawRate += driftYawCorrection(vehicle, steerFraction);
		}
		const float inverseYawInertia = up.dot(chassis.getInverseInertiaTensorWorld().transform(up));
		if (inverseYawInertia > 0) {
			const float wantedTorque = (wantedYawRate - yawRate) * 10.f / inverseYawInertia;
			const float limit = lateralCapacity * config.wheelBase * .5f;
			torque += up * (std::clamp(wantedTorque - tireYawTorque, -limit, limit) * strength);
		}
	}
}
}
