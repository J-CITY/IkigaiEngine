#include "physicsModule/physicWorld.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>

using namespace IKIGAI::PHYSICS;
namespace {
void check(bool condition, const char* failure) {
	if (!condition) {
		throw std::runtime_error(failure);
	}
}
void section(World& world, Vec3 center, Vec3 half, float friction, RoadSurface surface = RoadSurface::Collider) {
	BodyDef road;
	road.shape = Shape::box(half);
	road.position = center;
	road.type = BodyType::Static;
	road.friction = friction;
	road.roadSurface = surface;
	world.createBody(road);
}
struct Measurements {
	float sag = 0;
	float bumpCompression = 0;
	float dryAcceleration = 0;
	float iceAcceleration = 0;
	float turnAngle = 0;
	float lateralTravel = 0;
	float dryTurnTravel = 0;
};
Measurements run(VehicleProfile profile) {
	World world;
	section(world, { 0, -.25f, -10 }, { 20, .25f, 30 }, 1);
	section(world, { 0, -.25f, 40 }, { 20, .25f, 20 }, .1f);
	section(world, { 0, .025f, 10 }, { 5, .025f, .65f }, 1);
	BodyDef chassis;
	chassis.mass = 1500;
	chassis.linearDamping = .01f;
	chassis.position = { 0, .72f, 0 };
	chassis.shape = Shape::box({ .86f, .22f, 1.8f });
	const auto id = world.createBody(chassis);
	auto& car = world.attachVehicle(id);
	car.profile = profile;
	auto& body = *world.body(id);
	constexpr float dt = 1.f / 60;
	Measurements m;
	for (int i = 0; i < 240; ++i) {
		world.step(dt);
	}
	const float expectedSag = chassis.mass * 9.81f / (4 * car.config.stiffness);
	for (const auto& wheel : car.state.wheels) {
		const float sag = car.config.restLength - wheel.length;
		check(std::abs(sag - expectedSag) < .002f, "Static sag out of tolerance");
		check(std::abs(wheel.normalLoad - chassis.mass * 9.81f / 4) < 25, "Static wheel load out of tolerance");
		m.sag += sag / 4;
	}
	car.throttle = 1;
	for (int i = 0; i < 900 && body.getPosition().z < 25; ++i) {
		const float z = body.getPosition().z;
		const float speed = body.getVelocity().z;
		world.step(dt);
		if (z > 2 && z < 3) {
			m.dryAcceleration = (body.getVelocity().z - speed) / dt;
		}
		if (z > 23 && z < 24) {
			m.iceAcceleration = (body.getVelocity().z - speed) / dt;
		}
		if (z > 7 && z < 12) {
			for (const auto& wheel : car.state.wheels) {
				m.bumpCompression = std::max(m.bumpCompression, car.config.restLength - wheel.length);
			}
		}
	}
	check(body.getPosition().z >= 25, "Drive did not cross the course");
	check(m.dryAcceleration > 1 && m.iceAcceleration < m.dryAcceleration * .6f, "Surface traction failed");
	check(m.bumpCompression > m.sag + .015f, "Bump did not compress suspension");
	car.steering = .7f;
	car.throttle = 0;
	const float startX = body.getPosition().x;
	for (int i = 0; i < 60; ++i) {
		world.step(dt);
	}
	m.turnAngle = car.state.steeringAngle;
	m.lateralTravel = body.getPosition().x - startX;
	check(m.lateralTravel > 0, "Car did not turn");
	// Isolate steering response from ice saturation and rear wheelspin.
	world.teleport(id, { 0, car.config.restLength + car.config.radius - expectedSag, -25 }, { 0, 0, 0, 1 });
	constexpr float entrySpeed = 10;
	world.setVelocity(id, { 0, 0, entrySpeed });
	car.state = {};
	for (auto& wheel : car.state.wheels) {
		wheel.angularSpeed = entrySpeed / car.config.radius;
	}
	car.steering = .22f;
	for (int i = 0; i < 60; ++i) {
		world.step(dt);
	}
	m.dryTurnTravel = body.getPosition().x;
	return m;
}
BodyDef testChassis() {
	BodyDef chassis;
	chassis.mass = 1500;
	chassis.shape = Shape::box({ .86f, .22f, 1.8f });
	chassis.position = { 0, 1, 0 };
	return chassis;
}
struct CurbPass {
	float firstContactSeconds = -1.f;
	float peakCompression = 0.f;
	float peakVerticalAcceleration = 0.f;
	double stepMicros = 0.;
};
CurbPass measureCurb(WheelContactMode mode, float headingDegrees) {
	World world;
	section(world, { 0, -.25f, 0 }, { 40, .25f, 80 }, 1);
	// The raised asphalt starts at z=5 m; the underlying road uses collider friction.
	section(world, { 0, .04f, 25 }, { 40, .04f, 20 }, 1, RoadSurface::Asphalt);
	auto chassis = testChassis();
	VehicleConfig config;
	config.wheelContact = mode;
	const float expectedSag = chassis.mass * 9.81f / (4.f * config.stiffness);
	chassis.position.y = config.restLength + config.radius - expectedSag;
	const float heading = headingDegrees * std::numbers::pi_v<float> / 180.f;

	const auto id = world.createBody(chassis);
	auto& car = world.attachVehicle(id, config);
	auto& body = *world.body(id);
	constexpr float dt = 1.f / 60.f;
	for (int i = 0; i < 150; ++i) {
		world.step(dt);
	}
	for (const auto& wheel : car.state.wheels) {
		check(std::abs(config.restLength - wheel.length - expectedSag) < .002f, "Wheel contact changed static ride height");
	}
	world.teleport(id, body.getPosition(), { 0, std::sin(.5f * heading), 0, std::cos(.5f * heading) });
	constexpr float speed = 6.f;
	world.setVelocity(id, body.getDirectionInWorldSpace({ 0, 0, speed }));
	for (auto& wheel : car.state.wheels) {
		wheel.angularSpeed = speed / config.radius;
	}
	CurbPass pass;
	constexpr int ticks = 120;
	for (int i = 0; i < ticks; ++i) {
		const float previousVy = body.getVelocity().y;
		const auto start = std::chrono::steady_clock::now();
		world.step(dt);
		pass.stepMicros += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
		pass.peakVerticalAcceleration = std::max(pass.peakVerticalAcceleration, std::abs(body.getVelocity().y - previousVy) / dt);
		for (const auto& wheel : car.state.wheels) {
			pass.peakCompression = std::max(pass.peakCompression, config.restLength - wheel.length);
			if (pass.firstContactSeconds < 0 && wheel.normalLoad > 0 && wheel.surface == RoadSurface::Asphalt) {
				pass.firstContactSeconds = (i + 1) * dt;
			}
		}
	}
	check(pass.firstContactSeconds > 0 && body.getPosition().z > 7.f, "Vehicle did not climb the curb");
	pass.stepMicros /= ticks;
	return pass;
}
void compareCurbContacts(float heading) {
	std::array<double, 7> rayTimes {}, sphereTimes {};
	CurbPass ray, sphere;
	for (size_t i = 0; i < rayTimes.size(); ++i) {
		if (i % 2 == 0) {
			ray = measureCurb(WheelContactMode::Raycast, heading);
			sphere = measureCurb(WheelContactMode::SphereSweep, heading);
		}
		else {
			sphere = measureCurb(WheelContactMode::SphereSweep, heading);
			ray = measureCurb(WheelContactMode::Raycast, heading);
		}
		rayTimes[i] = ray.stepMicros;
		sphereTimes[i] = sphere.stepMicros;
	}
	std::ranges::sort(rayTimes);
	std::ranges::sort(sphereTimes);
	check(sphere.firstContactSeconds < ray.firstContactSeconds, "Sphere failed to contact curb before ray");
	std::cout << "Curb heading_deg=" << heading << " ray/sphere contact_s=" << ray.firstContactSeconds << "/" << sphere.firstContactSeconds
			  << " compression_cm=" << ray.peakCompression * 100 << "/" << sphere.peakCompression * 100
			  << " vertical_m_s2=" << ray.peakVerticalAcceleration << "/" << sphere.peakVerticalAcceleration << " step_us=" << rayTimes[3] << "/"
			  << sphereTimes[3] << '\n';
}
void exerciseWorkshop() {
	World world;
	section(world, { 0, -.25f, 0 }, { 30, .25f, 150 }, 1, RoadSurface::Asphalt);
	auto id = world.createBody(testChassis());
	auto& car = world.attachVehicle(id);
	auto& body = *world.body(id);
	for (auto style : { ChassisStyle::Sport, ChassisStyle::Crossover, ChassisStyle::Truck }) {
		auto parts = vehiclePreset(style);
		const auto origin = geometry(body).position;
		world.configureVehicle(id, parts);
		check((geometry(body).position - origin).squareMagnitude() < 1e-8f, "COM edit displaced collider");
		check(std::abs(body.getMass() - chassisDimensions(style).mass) < .1f, "Preset mass mismatch");
		for (int i = 0; i < 300; ++i) {
			world.step(1.f / 60);
		}
		float load = 0;
		for (auto& wheel : car.state.wheels) {
			check(wheel.normalLoad > 0 && wheel.surface == RoadSurface::Asphalt, "Preset failed to settle");
			load += wheel.normalLoad;
		}
		check(std::abs(load - body.getMass() * 9.81f) < body.getMass() * .12f, "Preset not supporting weight");
		std::cout << "preset_mass_kg=" << body.getMass() << " supported_N=" << load << '\n';
	}
	VehicleConfig parts;
	world.configureVehicle(id, parts);
	for (int i = 0; i < 240; ++i) {
		world.step(1.f / 60);
	}
	for (auto style : { ChassisStyle::Authored, ChassisStyle::Truck }) {
		auto setup = vehiclePreset(style);
		world.configureVehicle(id, setup);
		const float initialMass = body.getMass();
		const float inverseInertia = body.getInverseInertiaTensor()(0, 0);
		setup.massOverrideKg = initialMass * 1.25f;
		world.configureVehicle(id, setup);
		check(
			std::abs(body.getMass() - setup.massOverrideKg) < .01f && std::abs(body.getInverseInertiaTensor()(0, 0) / inverseInertia - .8f) < .0001f,
			"Mass override did not update chassis inertia");
		setup.massOverrideKg = 0;
		world.configureVehicle(id, setup);
		check(std::abs(body.getMass() - initialMass) < .01f, "Chassis mass reset failed");
	}
	world.configureVehicle(id, parts);
	const float level = car.state.wheels[0].normalLoad + car.state.wheels[1].normalLoad;
	parts.centerOfMass.z = .35f;
	world.configureVehicle(id, parts);
	for (int i = 0; i < 240; ++i) {
		world.step(1.f / 60);
	}
	const float front = car.state.wheels[0].normalLoad + car.state.wheels[1].normalLoad;
	check(front > level + 1500, "Forward COM edit did not load front axle");
	std::cout << "front_axle_N=" << level << " forward_COM_N=" << front << '\n';
	parts = vehiclePreset(ChassisStyle::Truck);
	parts.engine = EngineStyle::Sport;
	parts.tires = TireStyle::Winter;
	parts.drive = DriveLayout::Front;
	parts.centerOfMass = { .3f, .2f, 0 };
	world.configureVehicle(id, parts);
	world.teleport(id, { 0, 8, 0 }, { 0, 0, 0, 1 });
	world.setVelocity(id, {});
	world.applyImpulse(id, { 0, 0, 1000 }, geometry(body).position);
	check(std::abs(body.getRotation().x) > .005f && std::abs(body.getRotation().y) > .005f, "Lateral/vertical COM did not change impulse arms");
	car.throttle = 1;
	car.state = {};
	world.step(1.f / 60);
	check(body.getMass() > 4000 && car.config.driveTorque == 2200 && car.state.wheels[0].angularSpeed > 0 && car.state.wheels[2].angularSpeed == 0,
		"Mixed truck, sport engine and front drive failed");
}
float brakeDistance(RoadSurface surface, TireStyle tires, BrakeStyle brakes = BrakeStyle::Standard, float pedal = 1) {
	World world;
	section(world, { 0, -.25f, 80 }, { 20, .25f, 180 }, 1, surface);
	const auto id = world.createBody(testChassis());
	VehicleConfig config;
	config.tires = tires;
	config.brakes = brakes;
	auto& car = world.attachVehicle(id, config);
	auto& chassis = *world.body(id);
	for (int i = 0; i < 240; ++i) {
		world.step(1.f / 60);
	}
	world.setVelocity(id, { 0, 0, 10 });
	for (auto& wheel : car.state.wheels) {
		wheel.angularSpeed = 10 / config.radius;
	}
	car.brake = pedal;
	auto start = chassis.getPosition().z;
	for (int i = 0; i < 1500 && chassis.getVelocity().z > .08f; ++i) {
		world.step(1.f / 60);
	}
	check(std::abs(chassis.getVelocity().z) < .12f, "Vehicle brakes failed to stop");
	return chassis.getPosition().z - start;
}
void exerciseControls() {
	World world;
	auto id = world.createBody(testChassis());
	auto& car = world.attachVehicle(id, {});
	auto& body = *world.body(id);
	auto step = [&] {
		Vec3 force {};
		Vec3 torque {};
		stepVehicle(world, body, car, .02f, force, torque);
	};
	car.steeringMode = SteeringMode::HoldAngle;
	car.steering = 1;
	step();
	car.steering = 0;
	const float held = car.state.steeringAngle;
	step();
	check(held > 0 && car.state.steeringAngle == held, "Steering did not hold");
	car.steeringMode = SteeringMode::AutoCenter;
	step();
	check(car.state.steeringAngle < held, "Steering did not return");

	world.setVelocity(id, { 0, 0, 20 });
	auto turnAngle = [&](float assistance) {
		car.assistance = assistance;
		car.steering = 1;
		car.state = {};
		for (int i = 0; i < 25; ++i) {
			step();
		}
		return car.state.steeringAngle;
	};
	const float simulation = turnAngle(0);
	const float mixed = turnAngle(.5f);
	const float casual = turnAngle(1);
	check(simulation > mixed && mixed > casual, "Handling assistance must interpolate between profiles");
	car.throttle = 1;
	car.transmission = TransmissionMode::Manual;
	auto drivenSpeed = [&](int gear) {
		car.gear = gear;
		car.state = {};
		step();
		return car.state.wheels[2].angularSpeed;
	};
	const float first = drivenSpeed(1);
	const float fifth = drivenSpeed(5);
	check(first > fifth && fifth > 0 && drivenSpeed(0) == 0 && drivenSpeed(-1) < 0, "Manual gearbox torque");
	car.transmission = TransmissionMode::ForwardReverse;
	check(drivenSpeed(-1) < 0 && drivenSpeed(1) > 0, "Drive/reverse direction");
	car.throttle = 0;
	for (auto& wheel : car.state.wheels) {
		wheel.angularSpeed = 8;
	}
	car.handbrake = 1;
	step();
	check(car.state.wheels[0].angularSpeed == 8 && car.state.wheels[1].angularSpeed == 8 && car.state.wheels[2].angularSpeed == 0
			&& car.state.wheels[3].angularSpeed == 0,
		"Handbrake must lock only the rear wheels");
}

struct Sprint {
	float toFifty = 0;
	float toHundred = 0;
	float speedAfterThree = 0;
	float yawReversal = 0;
	float lateralTravel = 0;
};
Sprint measureArcade(float assistance, bool nitro = false) {
	World world;
	section(world, { 0, -.25f, 0 }, { 200, .25f, 1200 }, 1, RoadSurface::Asphalt);
	auto chassis = testChassis();
	chassis.linearDamping = .01f;
	const auto id = world.createBody(chassis);
	auto& car = world.attachVehicle(id);
	auto& body = *world.body(id);
	constexpr float dt = 1.f / 60;
	car.assistance = assistance;
	for (int tick = 0; tick < 180; ++tick) {
		world.step(dt);
	}
	const auto start = body.getPosition();
	car.throttle = 1;
	car.nitroRequested = nitro;
	Sprint result;
	for (int tick = 1; tick <= 1800; ++tick) {
		world.step(dt);
		const float kmh = body.getVelocity().z * 3.6f;
		if (tick == 180) {
			result.speedAfterThree = kmh;
		}
		if (!result.toFifty && kmh >= 50) {
			result.toFifty = tick * dt;
		}
		if (!result.toHundred && kmh >= 100) {
			result.toHundred = tick * dt;
		}
		if (tick >= 180 && result.toHundred) {
			break;
		}
	}
	world.teleport(id, start, { 0, 0, 0, 1 });
	world.setVelocity(id, { 0, 0, 20 });
	car.throttle = 0;
	car.nitroRequested = false;
	car.state = {};
	for (auto& wheel : car.state.wheels) {
		wheel.angularSpeed = 20 / car.config.radius;
	}
	car.steering = .55f;
	for (int tick = 0; tick < 30; ++tick) {
		world.step(dt);
	}
	result.lateralTravel = body.getPosition().x - start.x;
	check(body.getRotation().y > 0, "Car failed to start lane change");
	car.steering = -.55f;
	for (int tick = 1; tick <= 60; ++tick) {
		world.step(dt);
		if (body.getRotation().y <= 0) {
			result.yawReversal = tick * dt;
			break;
		}
	}
	std::cout << "assist=" << assistance << " nitro=" << nitro << " t50=" << result.toFifty << " t100=" << result.toHundred
			  << " kmh_3s=" << result.speedAfterThree << " lane_x=" << result.lateralTravel << " yaw_reversal_s=" << result.yawReversal << '\n';
	return result;
}

struct DriftMetrics {
	float entry;
	float held;
	float recoveryAngle;
	float exit;
	float remainingEngagement;
	float minHeld;
	float maxHeld;
	float minSpeed;
	float exitSpeed;
	float heading;
};
DriftMetrics measureDrift(float direction, bool powerExit, DriftTuning tuning = {}) {
	World world;
	section(world, { 0, -.25f, 0 }, { 300, .25f, 300 }, 1, RoadSurface::Asphalt);
	const auto id = world.createBody(testChassis());
	auto& car = world.attachVehicle(id);
	auto& body = *world.body(id);
	tuning.validate();
	car.driftTuning = tuning;
	car.assistance = .85f;
	constexpr float dt = 1.f / 60;
	for (int i = 0; i < 120; ++i) {
		world.step(dt);
	}
	world.setVelocity(id, { 0, 0, 25 });
	for (auto& wheel : car.state.wheels) {
		wheel.angularSpeed = 25 / car.config.radius;
	}
	auto slip = [&] {
		const auto v = body.getVelocity();
		return direction * std::atan2(-v.dot(body.getDirectionInWorldSpace({ 1, 0, 0 })), v.dot(body.getDirectionInWorldSpace({ 0, 0, 1 })))
			* 57.29578f;
	};
	float minimumSpeed = 25;
	float minHeld = 180;
	float maxHeld = -180;
	float entryAngle = 0;
	float heldAngle = 0;
	float recoveryAngle = 0;
	for (int tick = 0; tick < 150; ++tick) {
		car.handbrake = tick < 18 ? 1.f : 0.f;
		car.throttle = tick < 18 || (tick >= 94 && !powerExit) ? 0.f : 1.f;
		const bool countersteering = (tick >= 49 && tick < 56) || (powerExit && tick >= 94 && car.state.driftEngagement != 0);
		car.steering = tick < 18 ? direction : (countersteering ? -direction : 0.f);
		world.step(dt);
		minimumSpeed = std::min(minimumSpeed, body.getVelocity().magnitude());
		if (tick == 93) {
			heldAngle = slip();
		}
		if (tick == 111) {
			recoveryAngle = slip();
		}
		if (tick == 17) {
			entryAngle = slip();
		}
		if (tick >= 38 && tick < 94) {
			minHeld = std::min(minHeld, slip());
			maxHeld = std::max(maxHeld, slip());
		}
	}
	std::cout << "drift direction=" << direction << " entry=" << entryAngle << " held_min=" << minHeld << " held_max=" << maxHeld
			  << " exit=" << slip() << " min_kmh=" << minimumSpeed * 3.6f << " exit_kmh=" << body.getVelocity().magnitude() * 3.6f
			  << " heading=" << body.getDirectionInWorldSpace({ 0, 0, 1 }).x << '\n';
	return { entryAngle, heldAngle, recoveryAngle, slip(), car.state.driftEngagement, minHeld, maxHeld, minimumSpeed, body.getVelocity().magnitude(),
		body.getDirectionInWorldSpace({ 0, 0, 1 }).x * direction };
}
void exerciseDrift(float direction, bool powerExit = false) {
	const auto m = measureDrift(direction, powerExit);
	check(m.entry > 6 && m.minHeld > 12 && m.maxHeld < 45, "Handbrake entry or sustained drift angle failed");
	check(m.remainingEngagement == 0 && std::abs(m.exit) < 5, "Drift failed to straighten on exit");
	check(m.minSpeed > 25.f * .82f && m.exitSpeed > 25.f * .86f, "Excess speed loss during drift");
	check(m.heading > .45f, "Slide failed to turn through the corner");
}
Vehicle& prepareCornerEntry(World& world, float entryKmh) {
	section(world, { 0, -.25f, 0 }, { 300, .25f, 300 }, 1, RoadSurface::Asphalt);
	const auto id = world.createBody(testChassis());
	auto& car = world.attachVehicle(id);
	car.assistance = .85f;
	constexpr float dt = 1.f / 60.f;
	for (int tick = 0; tick < 120; ++tick) {
		world.step(dt);
	}
	const float entrySpeed = entryKmh / 3.6f;
	world.setVelocity(id, { 0, 0, entrySpeed });
	for (auto& wheel : car.state.wheels) {
		wheel.angularSpeed = entrySpeed / car.config.radius;
	}
	return car;
}
float launchOnSplitGrip(float lock) {
	World world;
	section(world, { 20, -.25f, 0 }, { 20, .25f, 100 }, 1, RoadSurface::Ice);
	section(world, { -20, -.25f, 0 }, { 20, .25f, 100 }, 1, RoadSurface::Asphalt);
	const auto id = world.createBody(testChassis());
	VehicleConfig config;
	config.differentialLock = lock;
	auto& car = world.attachVehicle(id, config);
	car.assistance = .85f;
	constexpr float dt = 1.f / 60.f;
	for (int tick = 0; tick < 120; ++tick) {
		world.step(dt);
	}
	car.throttle = 1.f;
	float peakDifference = 0;
	for (int tick = 0; tick < 60; ++tick) {
		world.step(dt);
		const auto& left = car.state.wheels[2];
		const auto& right = car.state.wheels[3];
		check(left.normalLoad > 0 && right.normalLoad > 0 && left.surface == RoadSurface::Ice && right.surface == RoadSurface::Asphalt,
			"Split launch left the test surfaces");
		peakDifference = std::max(peakDifference, std::abs(left.angularSpeed - right.angularSpeed));
	}
	const auto speed = world.body(id)->getVelocity().magnitude() * 3.6f;
	std::cout << "Split launch lock=" << lock << " kmh=" << speed << " peak_rpm_difference=" << peakDifference * 30.f / std::numbers::pi_v<float>
			  << '\n';
	if (lock == 1.f) {
		check(peakDifference < .001f, "Locked wheels diverged");
	}
	return speed;
}
void comparePoweredExit(float entryKmh, float lock) {
	World world;
	auto& car = prepareCornerEntry(world, entryKmh);
	car.config.differentialLock = lock;
	car.driftTuning.driftEnabled = false;
	constexpr float dt = 1.f / 60.f;
	car.steering = 1.f;
	car.throttle = .8f;
	for (int tick = 0; tick < 60; ++tick) {
		world.step(dt);
	}
	const float apexSpeed = car.state.speed * 3.6f;
	car.steering = 0.f;
	car.throttle = 1.f;
	float peakRearSlip = 0.f;
	float peakWheelDifference = 0.f;
	for (int tick = 0; tick < 60; ++tick) {
		world.step(dt);
		const auto slip = car.state.axleSlipAngle(VehicleAxle::Rear);
		check(slip.has_value(), "Rear axle airborne during powered exit");
		peakWheelDifference = std::max(peakWheelDifference, std::abs(car.state.wheels[2].angularSpeed - car.state.wheels[3].angularSpeed));
		peakRearSlip = std::max(peakRearSlip, std::abs(*slip) * 180.f / std::numbers::pi_v<float>);
	}
	std::cout << "Powered exit entry=" << entryKmh << " lock=" << lock << " apex_kmh=" << apexSpeed << " exit_kmh=" << car.state.speed * 3.6f
			  << " exit_peak_rpm_difference=" << peakWheelDifference * 30.f / std::numbers::pi_v<float> << " exit_peak_rear_deg=" << peakRearSlip
			  << '\n';
}
void compareCornerTelemetry(float entryKmh, const AxleGripCurve& frontGrip, const AxleGripCurve& rearGrip) {
	World world;
	auto& car = prepareCornerEntry(world, entryKmh);
	car.driftTuning.driftEnabled = false;
	car.frontGrip = frontGrip;
	car.rearGrip = rearGrip;
	constexpr float dt = 1.f / 60.f;
	car.steering = 1.f;
	car.throttle = .8f;
	for (int tick = 0; tick < 60; ++tick) {
		world.step(dt);
	}
	const auto& state = car.state;
	const auto front = state.axleSlipAngle(VehicleAxle::Front);
	const auto rear = state.axleSlipAngle(VehicleAxle::Rear);
	check(front && rear, "Axle lost contact in telemetry comparison");
	constexpr float degrees = 180.f / std::numbers::pi_v<float>;
	std::cout << "Corner telemetry entry_kmh=" << entryKmh << " frontBreakaway=" << frontGrip.breakawayDegrees
			  << " rearBreakaway=" << rearGrip.breakawayDegrees << " frontRemaining=" << frontGrip.remainingGrip
			  << " rearRemaining=" << rearGrip.remainingGrip << " steer_L=" << state.wheels[0].steer * degrees
			  << " steer_R=" << state.wheels[1].steer * degrees << " front_slip=" << *front * degrees << " rear_slip=" << *rear * degrees
			  << " yaw_deg_s=" << state.yawRate * degrees << '\n';
}
void compareHandbrakeExit(float entryKmh, float remainingGrip) {
	World world;
	auto& car = prepareCornerEntry(world, entryKmh);
	car.rearGrip = { 8.f, remainingGrip };
	constexpr float dt = 1.f / 60.f;
	constexpr int releaseBrake = 18;
	constexpr int liftThrottle = 78;
	constexpr int finish = 198;
	constexpr int stableTicks = 15;
	float peakSlip = 0.f;
	int consecutiveStable = 0;
	std::optional<float> recovery;
	for (int tick = 0; tick < finish; ++tick) {
		car.handbrake = tick < releaseBrake ? 1.f : 0.f;
		car.steering = tick < releaseBrake ? 1.f : 0.f;
		car.throttle = tick >= releaseBrake && tick < liftThrottle ? .8f : 0.f;
		world.step(dt);
		const auto rear = car.state.axleSlipAngle(VehicleAxle::Rear);
		check(rear.has_value(), "Rear axle lost contact in handbrake comparison");
		const float slip = std::abs(*rear) * 180.f / std::numbers::pi_v<float>;
		peakSlip = std::max(peakSlip, slip);
		if (tick >= liftThrottle) {
			const float bodySlip = std::abs(car.state.driftAngle) * 180.f / std::numbers::pi_v<float>;
			consecutiveStable = slip < 3.f && bodySlip < 5.f ? consecutiveStable + 1 : 0;
			if (!recovery && consecutiveStable == stableTicks) {
				recovery = (tick - liftThrottle + 2 - stableTicks) * dt;
			}
		}
	}
	check(peakSlip > car.rearGrip.breakawayDegrees, "Handbrake failed to exercise rear grip curve");
	std::cout << "Handbrake entry_kmh=" << entryKmh << " rear_remaining=" << remainingGrip << " peak_rear_deg=" << peakSlip << " recovery_s=";
	if (recovery) {
		std::cout << *recovery;
	}
	else {
		std::cout << "unrecovered";
	}
	std::cout << " exit_kmh=" << car.state.speed * 3.6f << '\n';
}
void exerciseDriftTuning() {
	DriftTuning tuning;
	tuning.breakawaySensitivity = 0;
	const auto firm = measureDrift(1, false, tuning);
	tuning.breakawaySensitivity = 1;
	const auto easy = measureDrift(1, false, tuning);
	tuning = {};
	tuning.powerAngleDegrees = DriftTuning::minAngle;
	const auto narrow = measureDrift(1, false, tuning);
	tuning.powerAngleDegrees = DriftTuning::maxAngle;
	const auto wide = measureDrift(1, false, tuning);
	tuning = {};
	tuning.recoverySeconds = DriftTuning::minRecovery;
	const auto quick = measureDrift(1, false, tuning);
	tuning.recoverySeconds = DriftTuning::maxRecovery;
	const auto slow = measureDrift(1, false, tuning);
	std::cout << "drift tuning: entry " << firm.entry << " / " << easy.entry << ", hold " << narrow.held << " / " << wide.held << ", recovering "
			  << quick.recoveryAngle << " / " << slow.recoveryAngle << '\n';
	check(easy.entry > firm.entry + 1.f, "Handbrake sensitivity did not change breakaway");
	check(wide.held > narrow.held + 12.f, "Power angle did not change sustained drift");
	check(slow.recoveryAngle > quick.recoveryAngle + 3.f, "Recovery time did not change straightening");
}

void exerciseNitro() {
	World world;
	section(world, { 0, -.25f, 0 }, { 40, .25f, 200 }, 1, RoadSurface::Asphalt);
	const auto id = world.createBody(testChassis());
	auto& car = world.attachVehicle(id);
	constexpr float dt = 1.f / 60;
	for (int i = 0; i < 180; ++i) {
		world.step(dt);
	}
	auto& body = *world.body(id);
	auto tyreForce = [&](bool boost) {
		auto copy = car;
		copy.throttle = 1;
		copy.nitroRequested = boost;
		Vec3 force {}, torque {};
		stepVehicle(world, body, copy, dt, force, torque);
		return force.z;
	};
	check(tyreForce(true) > 1.2f * tyreForce(false), "Nitro did not increase forward traction");
	car.nitroRequested = true;
	car.transmission = TransmissionMode::Manual;
	car.gear = -1;
	car.throttle = 1;
	world.step(dt);
	check(!car.state.boosting && car.state.nitroCharge == 1, "Nitro activated in reverse");
	car.gear = 1;
	for (int tick = 0; tick < 2 + static_cast<int>(car.config.shiftSeconds / dt); ++tick) {
		world.step(dt);
	}
	check(car.state.boosting && car.state.nitroCharge < 1, "Nitro did not activate");
	car.state.nitroCharge = .001f;
	world.step(dt);
	world.step(dt);
	check(!car.state.boosting && car.state.nitroCharge == 0, "Empty nitro tank kept boosting");
	car.nitroRequested = false;
	world.step(dt);
	check(car.state.nitroCharge > 0, "Nitro did not recharge");
	car.steering = 1;
	auto steeringAfterOneStep = [&](float assistance) {
		auto copy = car;
		copy.state.steeringAngle = 0;
		copy.assistance = assistance;
		Vec3 force {}, torque {};
		stepVehicle(world, body, copy, dt, force, torque);
		return copy.state.steeringAngle;
	};
	check(steeringAfterOneStep(.85f) > 2 * steeringAfterOneStep(0), "Arcade steering onset too slow");
}

void exercisePowertrain() {
	World world;
	const auto id = world.createBody(testChassis());
	auto& car = world.attachVehicle(id);
	car.transmission = TransmissionMode::Manual;
	car.throttle = .7f;
	constexpr float dt = .01f;
	auto step = [&] {
		for (auto& wheel : car.state.wheels) {
			wheel.angularSpeed = 50.f;
		}
		Vec3 force {}, torque {};
		stepVehicle(world, *world.body(id), car, dt, force, torque);
	};
	for (int i = 0; i < 100; ++i) {
		step();
	}
	const float firstRpm = car.state.engineRpm;
	car.gear = 2;
	int cutTicks = 0;
	do {
		step();
		if (car.state.engagedGear == 0) {
			check(car.state.axleDriveTorque == 0, "Clutch transmitted torque during shift");
			++cutTicks;
		}
	} while (car.state.engagedGear == 0 && cutTicks < 100);
	check(std::abs(cutTicks * dt - car.config.shiftSeconds) <= dt * 1.1f, "Wrong shift duration");
	for (int i = 0; i < 100; ++i) {
		step();
	}
	check(car.state.engagedGear == 2 && car.state.axleDriveTorque > 0
			&& std::abs(car.state.engineRpm / firstRpm - car.config.forwardRatios[1] / car.config.forwardRatios[0]) < .01f,
		"RPM did not follow the gearbox");
	std::cout << "Powertrain 1->2 rpm=" << firstRpm << " -> " << car.state.engineRpm << " cut_s=" << cutTicks * dt << '\n';
	car.gear = 0;
	for (int i = 0; i < 100; ++i) {
		step();
	}
	check(car.state.engineRpm > firstRpm * .95f && car.state.axleDriveTorque == 0, "Neutral revs or torque failed");
	car.gear = -1;
	for (int i = 0; i < 100; ++i) {
		step();
	}
	check(car.state.engagedGear == -1 && car.state.axleDriveTorque < 0, "Reverse failed to engage");
}
void exerciseSurfaces() {
	const float asphalt = brakeDistance(RoadSurface::Asphalt, TireStyle::Road);
	const float ice = brakeDistance(RoadSurface::Ice, TireStyle::Road);
	check(ice > asphalt * 3, "Ice grip too high");
	for (auto surface : { RoadSurface::WetAsphalt, RoadSurface::DirtRoad, RoadSurface::Mud, RoadSurface::Sand, RoadSurface::Snow }) {
		const float distance = brakeDistance(surface, TireStyle::Road);
		check(distance > asphalt && distance < ice, "Road braking distance outside dry/ice range");
		std::cout << "surface=" << static_cast<int>(surface) << " stopping_m=" << distance << '\n';
	}
	check(
		brakeDistance(RoadSurface::Snow, TireStyle::Winter) < brakeDistance(RoadSurface::Snow, TireStyle::Road) * .8f, "Winter tires failed on snow");
	check(brakeDistance(RoadSurface::Asphalt, TireStyle::Road, BrakeStyle::Sport, .2f)
			< brakeDistance(RoadSurface::Asphalt, TireStyle::Road, BrakeStyle::Standard, .2f) * .8f,
		"Brake kits produced identical torque");
}

}
int main() {
	try {
		compareCurbContacts(0.f);
		compareCurbContacts(30.f);
		const float openSpeed = launchOnSplitGrip(0.f);
		launchOnSplitGrip(.5f);
		check(launchOnSplitGrip(1.f) > openSpeed, "Lock failed to improve split-grip launch");
		for (float entry : { 90.f, 180.f }) {
			for (float lock : { 0.f, .5f, 1.f }) {
				comparePoweredExit(entry, lock);
			}
		}
		const auto stock = measureArcade(0);
		const auto arcade = measureArcade(.85f);
		const auto boosted = measureArcade(.85f, true);
		check(arcade.toHundred > 0 && arcade.toHundred < 4 && stock.toHundred > 2 * arcade.toHundred, "Arcade launch missed acceleration target");
		check(boosted.toHundred > 0 && boosted.toHundred < arcade.toHundred * .9f, "Nitro failed to improve arcade sprint");
		check(arcade.yawReversal > 0 && arcade.yawReversal < .15f && arcade.lateralTravel > stock.lateralTravel * 1.4f,
			"Arcade steering failed lane change");
		for (float entryKmh : { 90.f, 180.f }) {
			for (const float remaining : { 1.f, .9f, .75f, .55f }) {
				compareHandbrakeExit(entryKmh, remaining);
			}
			const AxleGripCurve baseline { 1.f, 1.f };
			const AxleGripCurve reduced { 1.f, .55f };
			compareCornerTelemetry(entryKmh, baseline, baseline);
			compareCornerTelemetry(entryKmh, reduced, baseline);
			compareCornerTelemetry(entryKmh, baseline, reduced);
			compareCornerTelemetry(entryKmh, { 8.f, reduced.remainingGrip }, baseline);
		}
		exerciseDriftTuning();
		exerciseDrift(1);
		exerciseDrift(-1);
		exerciseDrift(1, true);
		exercisePowertrain();
		exerciseNitro();
		exerciseControls();
		exerciseWorkshop();
		exerciseSurfaces();
		const auto simulation = run(VehicleProfile::Simulation);
		const auto casual = run(VehicleProfile::Casual);
		for (const auto& [name, m] : { std::pair { "Simulation", simulation }, std::pair { "Casual", casual } }) {
			std::cout << name << " sag_m=" << m.sag << " bump_max_m=" << m.bumpCompression << " asphalt_accel=" << m.dryAcceleration
					  << " ice_accel=" << m.iceAcceleration << " steering_rad=" << m.turnAngle << " lateral_m=" << m.lateralTravel
					  << " dry_turn_lateral_m=" << m.dryTurnTravel << '\n';
		}
		check(casual.dryTurnTravel > 0 && casual.dryTurnTravel > simulation.dryTurnTravel, "Dry turn did not distinguish handling profiles");
		check(casual.turnAngle < simulation.turnAngle * .85f, "Profiles did not change steering response");
	} catch (const std::exception& e) {
		std::cerr << e.what() << '\n';
		return 1;
	}
}
