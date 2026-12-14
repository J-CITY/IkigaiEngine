#pragma once
#if USE_PHYSICS_3D
#include "component.h"
#ifdef USE_EDITOR
#include <deque>
#endif
#include "physicsModule/vehicle.h"

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::ECS {
class VehicleComponent : public ComponentBase {
public:
	struct GripDescriptor : PHYSICS::AxleGripCurve {
		template <class C> static void serde(C& context, GripDescriptor& value) {
			const PHYSICS::AxleGripCurve defaults;
			serde::serde_struct(context, value)
				.field(&GripDescriptor::breakawayDegrees, "BreakawayDegrees", serde::attribute::default_ { defaults.breakawayDegrees })
				.field(&GripDescriptor::remainingGrip, "RemainingGrip", serde::attribute::default_ { defaults.remainingGrip });
		}
	};
	struct PadDescriptor : PHYSICS::TrackPad {
		template <class C> static void serde(C& context, PadDescriptor& value) {
			serde::serde_struct(context, value)
				.field(&PadDescriptor::action, "Action")
				.field(&PadDescriptor::center, "Center")
				.field(&PadDescriptor::forward, "Forward")
				.field(&PadDescriptor::halfWidth, "HalfWidth")
				.field(&PadDescriptor::halfLength, "HalfLength")
				.field(&PadDescriptor::speed, "Speed");
		}
	};
	struct CircuitDescriptor {
		std::string Name {};
		std::vector<PadDescriptor> Pads {};
		template <class C> static void serde(C& context, CircuitDescriptor& value) {
			serde::serde_struct(context, value).field(&CircuitDescriptor::Name, "Name").field(&CircuitDescriptor::Pads, "Pads");
		}
	};
	struct Descriptor : ComponentBase::Descriptor, PHYSICS::VehicleConfig, PHYSICS::DriftTuning, PHYSICS::SteeringSpeedRange {
		std::vector<CircuitDescriptor> Circuits {};
		std::vector<PadDescriptor> Pads {};
		std::string Type = "VehicleComponent";
		std::string Profile = "Simulation";
		float Assistance = -1.f; // Legacy scenes select an endpoint through Profile.
		GripDescriptor FrontGrip {};
		GripDescriptor RearGrip {};
		float HighSpeedSteering = 1.f;
		PHYSICS::SteeringMode Steering = PHYSICS::SteeringMode::AutoCenter;
		PHYSICS::TransmissionMode Transmission = PHYSICS::TransmissionMode::Direct;
		bool Keyboard = false;
		bool FitProvingGroundMeshes = false;
		template <class C> static void serde(C& context, Descriptor& value) {
			const PHYSICS::VehicleConfig defaults;
			if constexpr (!C::is_serialize) {
				// serdepp appends sequence elements to the destination.
				value.forwardRatios.clear();
				value.Pads.clear();
				value.Circuits.clear();
				value.torqueCurve.clear();
			}
			const PHYSICS::DriftTuning driftDefaults;
			const PHYSICS::SteeringSpeedRange speedDefaults;
			serde::serde_struct(context, value)
				.field(&Descriptor::Type, "VehicleComponentType")
				.field(&Descriptor::Pads, "Pads", serde::attribute::default_ { std::vector<PadDescriptor> {} })
				.field(&Descriptor::Circuits, "Circuits", serde::attribute::default_ { std::vector<CircuitDescriptor> {} })
				.field(&Descriptor::Profile, "Profile", serde::attribute::default_ { std::string("Simulation") })
				.field(&Descriptor::FitProvingGroundMeshes, "FitProvingGroundMeshes", serde::attribute::default_ { false })
				.field(&Descriptor::antiSkidStrength, "AntiSkidStrength", serde::attribute::default_ { driftDefaults.antiSkidStrength })
				.field(&Descriptor::driftEnabled, "DriftEnabled", serde::attribute::default_ { driftDefaults.driftEnabled })
				.field(
					&Descriptor::breakawaySensitivity, "DriftBreakawaySensitivity", serde::attribute::default_ { driftDefaults.breakawaySensitivity })
				.field(&Descriptor::powerAngleDegrees, "DriftPowerAngleDegrees", serde::attribute::default_ { driftDefaults.powerAngleDegrees })
				.field(&Descriptor::recoverySeconds, "DriftRecoverySeconds", serde::attribute::default_ { driftDefaults.recoverySeconds })
				.field(&Descriptor::Assistance, "Assistance", serde::attribute::default_ { -1.f })
				.field(&Descriptor::startKmh, "HighSpeedSteeringStartKmh", serde::attribute::default_ { speedDefaults.startKmh })
				.field(&Descriptor::fullKmh, "HighSpeedSteeringFullKmh", serde::attribute::default_ { speedDefaults.fullKmh })
				.field(&Descriptor::FrontGrip, "FrontGrip", serde::attribute::default_ { GripDescriptor {} })
				.field(&Descriptor::RearGrip, "RearGrip", serde::attribute::default_ { GripDescriptor {} })
				.field(&Descriptor::HighSpeedSteering, "HighSpeedSteering", serde::attribute::default_ { 1.f })
				.field(&Descriptor::Steering, "Steering", serde::attribute::default_ { PHYSICS::SteeringMode::AutoCenter })
				.field(&Descriptor::Transmission, "Transmission", serde::attribute::default_ { PHYSICS::TransmissionMode::Direct })
				.field(&Descriptor::Keyboard, "Keyboard", serde::attribute::default_ { false })
				.field(&Descriptor::massOverrideKg, "MassOverrideKg", serde::attribute::default_ { defaults.massOverrideKg })
				.field(&Descriptor::chassis, "Chassis", serde::attribute::default_ { defaults.chassis })
				.field(&Descriptor::wheelContact, "WheelContact", serde::attribute::default_ { defaults.wheelContact })
				.field(&Descriptor::suspension, "Suspension", serde::attribute::default_ { defaults.suspension })
				.field(&Descriptor::tires, "Tires", serde::attribute::default_ { defaults.tires })
				.field(&Descriptor::brakes, "Brakes", serde::attribute::default_ { defaults.brakes })
				.field(&Descriptor::engine, "Engine", serde::attribute::default_ { defaults.engine })
				.field(&Descriptor::differentialLock, "DifferentialLock", serde::attribute::default_ { defaults.differentialLock })
				.field(&Descriptor::drive, "Drive", serde::attribute::default_ { defaults.drive })
				.field(&Descriptor::centerOfMass, "CenterOfMass", serde::attribute::default_ { defaults.centerOfMass })
				.field(&Descriptor::wheelBase, "WheelBase", serde::attribute::default_ { defaults.wheelBase })
				.field(&Descriptor::trackWidth, "TrackWidth", serde::attribute::default_ { defaults.trackWidth })
				.field(&Descriptor::radius, "Radius", serde::attribute::default_ { defaults.radius })
				.field(&Descriptor::restLength, "RestLength", serde::attribute::default_ { defaults.restLength })
				.field(&Descriptor::maxCompression, "MaxCompression", serde::attribute::default_ { defaults.maxCompression })
				.field(&Descriptor::maxDroop, "MaxDroop", serde::attribute::default_ { defaults.maxDroop })
				.field(&Descriptor::stiffness, "Stiffness", serde::attribute::default_ { defaults.stiffness })
				.field(&Descriptor::compressionDamping, "CompressionDamping", serde::attribute::default_ { defaults.compressionDamping })
				.field(&Descriptor::reboundDamping, "ReboundDamping", serde::attribute::default_ { defaults.reboundDamping })
				.field(&Descriptor::antiRollStiffness, "AntiRollStiffness", serde::attribute::default_ { defaults.antiRollStiffness })
				.field(&Descriptor::maxSuspensionForce, "MaxSuspensionForce", serde::attribute::default_ { defaults.maxSuspensionForce })
				.field(&Descriptor::idleRpm, "IdleRpm", serde::attribute::default_ { defaults.idleRpm })
				.field(&Descriptor::redlineRpm, "RedlineRpm", serde::attribute::default_ { defaults.redlineRpm })
				.field(&Descriptor::finalDrive, "FinalDrive", serde::attribute::default_ { defaults.finalDrive })
				.field(&Descriptor::reverseRatio, "ReverseRatio", serde::attribute::default_ { defaults.reverseRatio })
				.field(&Descriptor::shiftSeconds, "ShiftSeconds", serde::attribute::default_ { defaults.shiftSeconds })
				.field(&Descriptor::forwardRatios, "ForwardRatios", serde::attribute::default_ { defaults.forwardRatios })
				.field(&Descriptor::torqueCurve, "TorqueCurve", serde::attribute::default_ { defaults.torqueCurve })
				.field(&Descriptor::driveTorque, "DriveTorque", serde::attribute::default_ { defaults.driveTorque });
		}
	};
	explicit VehicleComponent(UTILS::Ref<Object> owner);
	VehicleComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor);
	const Descriptor& getDescriptor() const;
	void configure(const PHYSICS::VehicleConfig& settings);
	void onStart() override;
	void onUpdate(std::chrono::duration<double>) override;
#ifdef USE_EDITOR
	struct CornerSample {
		double time = 0;
		float steering = 0;
		std::optional<float> frontSlip {};
		std::optional<float> rearSlip {};
		float yawRate = 0;
	};
	static constexpr double historySeconds = 5.;
	void recordCornerSample(const PHYSICS::VehicleState& state, double dt);
	const std::deque<CornerSample>& cornerHistory() const {
		return mCornerHistory;
	}
#endif
	void present(const PHYSICS::Vehicle& vehicle);
	const std::vector<PadDescriptor>& trackPads(SCENE_SYSTEM::Scene& scene);
	std::shared_ptr<Object> activeCircuit() const;
	void selectCircuit(size_t index);
	void updateChaseCamera(const MATH::Vector3f& velocity, float dt);
	const PHYSICS::VehicleConfig& config() const;
	void setAxleGrip(PHYSICS::VehicleAxle axle, const GripDescriptor& curve);
	void setSteeringSpeedRange(const PHYSICS::SteeringSpeedRange& range);
	void setHighSpeedSteering(float multiplier);
	void setDriftTuning(const PHYSICS::DriftTuning& tuning);
	void setControls(float assistance, PHYSICS::SteeringMode steeringMode, PHYSICS::TransmissionMode transmission);
	int gear() const {
		return mGear;
	}
	bool nitroRequested = false;
	std::optional<PHYSICS::TrackAction> requestedTrick {};
	float handbrake = 0;
	float throttle = 0;
	float brake = 0;
	float steering = 0;
	static auto GetMembers() {
		return std::tuple {};
	}

private:
#ifdef USE_EDITOR
	std::deque<CornerSample> mCornerHistory {};
#endif
	Descriptor mSettings {};
	std::vector<std::weak_ptr<Object>> mCircuits {};
	size_t mActiveCircuit = 0;
	int mGear = 1;
	std::weak_ptr<Object> mChassisVisual {};
	std::weak_ptr<Object> mStuntPivot {};
	std::weak_ptr<Object> mChaseRig {};
	std::optional<MATH::Vector3f> mPreviousCameraTarget {};
	float mCameraHeading = 0;
	float mCameraYawRate = 0;
	float mCameraHeight = 0;
	std::weak_ptr<Object> mCabinVisual {};
	std::array<std::weak_ptr<Object>, 4> mTireEffects {};
	std::array<std::weak_ptr<Object>, 2> mExhaustEffects {};
	std::optional<size_t> mRpmParameter {};
	std::optional<size_t> mLoadParameter {};
	std::array<std::weak_ptr<Object>, 4> mWheelVisuals {};
	std::array<std::weak_ptr<Object>, 4> mRollingVisuals {};
};
template <> inline std::string GetType<VehicleComponent>() {
	return "class IKIGAI::ECS::VehicleComponent";
}
template <> inline std::string GetComponentName<VehicleComponent>() {
	return "VehicleComponent";
}
}
#endif
