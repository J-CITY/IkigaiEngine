#pragma once
#include "collisionModule/collision3d.h"
#include "mathModule/math.h"
#include <array>
#include <cstddef>
#include <optional>
#include <random>
#include <vector>

namespace IKIGAI::PHYSICS {
class PhysicWorld;
struct Body;
enum class VehicleProfile { Simulation, Casual };
enum class SteeringMode { AutoCenter, HoldAngle };
enum class TransmissionMode { Direct, Manual, ForwardReverse };
enum class ChassisStyle { Authored, Sport, Crossover, Truck };
enum class WheelContactMode { Raycast, SphereSweep };
enum class SuspensionStyle { Authored, Sport, Touring, HeavyDuty };
enum class TireStyle { Road, Performance, AllTerrain, Winter };
enum class BrakeStyle { Standard, Sport, HeavyDuty };
enum class EngineStyle { Authored, Sport, Utility, Diesel };
enum class DriveLayout { Rear, Front, All };
enum class RoadSurface { Collider, Asphalt, Ice, Mud, Sand, Snow, WetAsphalt, DirtRoad };
struct ChassisDimensions {
	float mass = 0;
	MATH::Vector3f halfSize {};
};
ChassisDimensions chassisDimensions(ChassisStyle style);
struct RoadResponse {
	float grip = 1;
	float rollingResistance = 0;
};
RoadResponse tireResponse(TireStyle tire, RoadSurface surface, float colliderFriction);
struct VehicleConfig {
	ChassisStyle chassis = ChassisStyle::Authored;
	float massOverrideKg = 0; // Zero uses the selected chassis mass.
	WheelContactMode wheelContact = WheelContactMode::Raycast;
	SuspensionStyle suspension = SuspensionStyle::Authored;
	TireStyle tires = TireStyle::Road;
	BrakeStyle brakes = BrakeStyle::Standard;
	EngineStyle engine = EngineStyle::Authored;
	DriveLayout drive = DriveLayout::Rear;
	float differentialLock = 0.f;
	MATH::Vector3f centerOfMass {};
	bool operator==(const VehicleConfig&) const = default;
	VehicleConfig resolved() const;
	float wheelBase = 2.7f;
	float trackWidth = 1.6f;
	float radius = .33f;
	float restLength = .35f;
	float maxCompression = .15f;
	float maxDroop = .15f;
	float stiffness = 35000;
	float compressionDamping = 3000;
	float reboundDamping = 4500;
	float antiRollStiffness = 15000;
	float maxSuspensionForce = 15000;
	float driveTorque = 1200; // Legacy peak axle torque at the reference reduction (10.85:1).
	static constexpr float referenceReduction = 10.85f;
	float idleRpm = 850.f;
	float redlineRpm = 7000.f;
	float finalDrive = 3.5f;
	float reverseRatio = 2.85f;
	float shiftSeconds = .16f;
	std::vector<float> forwardRatios { 3.1f, 2.15f, 1.58f, 1.17f, .87f };
	// Equally spaced from idle to redline, as fractions of the rated crankshaft torque.
	std::vector<float> torqueCurve { .85f, .96f, 1.f, .98f, .82f };
	float engineTorqueAt(float rpm) const;
	void validate() const;
	MATH::Vector3f mount(std::size_t wheel) const;
};
VehicleConfig vehiclePreset(ChassisStyle style);
struct WheelState {
	float length = 0;
	float normalLoad = 0;
	float slipSpeed = 0;
	float longitudinalSlipSpeed = 0; // Signed tread speed minus road speed (m/s).
	float slipAngle = 0; // Wheel heading minus contact velocity direction, radians (forward travel).
	float angularSpeed = 0;
	float rotation = 0;
	float steer = 0;
	RoadSurface surface = RoadSurface::Collider;
};
enum class VehicleAxle { Front, Rear };
enum class TrackAction { Boost, Backflip, Frontflip, RollLeft, RollRight, Spin, Random };
struct TrackPad {
	TrackAction action = TrackAction::Boost;
	MATH::Vector3f center {};
	MATH::Vector3f forward { 0, 0, 1 };
	float halfWidth = 3;
	float halfLength = 2;
	float speed = 12;
};
struct VehicleState {
	std::size_t occupiedPad = 0;
	float flipDuration = 0;
	float flipElapsed = 0;
	float flipDegrees = 0;
	int flipTurns = 1;
	MATH::Vector3f flipAxis {};
	std::optional<TrackAction> lastTrick {};
	std::minstd_rand trickRandom {};
	std::optional<float> axleSlipAngle(VehicleAxle axle) const;
	float engineRpm = 0; // Zero until the first drivetrain step.
	float axleDriveTorque = 0; // Before arcade assists and traction limits.
	int engagedGear = 1;
	int targetGear = 1;
	float shiftRemaining = 0;
	float yawRate = 0; // Radians per second around the chassis up axis.
	std::array<WheelState, 4> wheels {};
	float steeringAngle = 0;
	float speed = 0;
	float driftEngagement = 0; // Signed by the direction of the initiating turn.
	float driftAngle = 0; // Signed body heading relative to planar travel, radians.
	float nitroCharge = 1;
	bool boosting = false;
};
struct DriftTuning {
	bool driftEnabled = true;
	float antiSkidStrength = 1.f;
	float breakawaySensitivity = .5f;
	float powerAngleDegrees = 26.929f;
	float recoverySeconds = 1.f / 1.8f;
	static constexpr float minAngle = 12.f;
	static constexpr float maxAngle = 45.f;
	static constexpr float minRecovery = .2f;
	static constexpr float maxRecovery = 1.5f;
	void validate() const;
};
inline constexpr DriftTuning downhillDrift { true, 1.f, .72f, 24.f, .23f };
struct SteeringSpeedRange {
	static constexpr float maxKmh = 500.f;
	float startKmh = 36.f;
	float fullKmh = 108.f;
	void validate() const;
};
struct AxleGripCurve {
	static constexpr float minAngleDegrees = .5f;
	static constexpr float maxAngleDegrees = 35.f;
	float breakawayDegrees = 8.f;
	float remainingGrip = 1.f;
	void validate() const;
	float gripAt(float absoluteDegrees) const;
};
struct Vehicle {
	std::vector<TrackPad> pads {};
	std::optional<TrackAction> requestedTrick {};
	AxleGripCurve frontGrip {};
	AxleGripCurve rearGrip {};
	SteeringSpeedRange steeringSpeedRange {};
	DriftTuning driftTuning {};
	VehicleConfig config {};
	VehicleConfig authored {};
	COLLISION::Shape3D originalShape {};
	MATH::Matrix3f originalInverseInertia {};
	float originalMass = 1;
	VehicleProfile profile = VehicleProfile::Simulation;
	float assistance = 0;
	static constexpr float minHighSpeedSteering = .5f;
	static constexpr float maxHighSpeedSteering = 2.f;
	float highSpeedSteering = 1.f;
	SteeringMode steeringMode = SteeringMode::AutoCenter;
	TransmissionMode transmission = TransmissionMode::Direct;
	int gear = 1;
	float handbrake = 0;
	bool nitroRequested = false;
	float throttle = 0;
	float brake = 0;
	float steering = 0;
	VehicleState state {};
};
// Shared by the proving ground and the downhill time trial. Feed the current
// wheel loads and measured drift angle before advancing the slide.
struct SteeringResponse {
	float fraction = 0;
	float scale = 1;
};
SteeringResponse advanceSteering(Vehicle& vehicle, float speed, float assist, float dt);
void updateDriftEngagement(Vehicle& vehicle, float longitudinalSpeed, float steerFraction, bool forwardGear, float assist, float dt);
float driftYawCorrection(const Vehicle& vehicle, float steerFraction);
void stepVehicle(const PhysicWorld& world, const Body& chassis, Vehicle& vehicle, float dt, MATH::Vector3f& force, MATH::Vector3f& torque);
void stepTrackPads(Body& chassis, Vehicle& vehicle, float gravity, float dt);
}
