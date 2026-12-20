#define IMGUI_DEFINE_MATH_OPERATORS
#include "editorRender.h"
#include "coreModule/ecs/components/environmentComponent.h"
#include "coreModule/ecs/components/waterComponent.h"
#include "coreModule/ecs/systems/environmentSystem.h"
#include "environmentWindow.h"
#include "prefabEditor.h"
#include "resourceModule/jsonLoader.h"
#include "surfaceBrushWindow.h"

#include "resourceEditorWindow.h"
#include "timelineAnimationWindow.h"
#if USE_JSON_VIEWS && !defined(OCULUS)
#include "imguiViewsModule/viewHost.h"
#include "renderPipelineEditor.h"
#include "skeletalAnimationEditor.h"
#include "spineAnimationEditor.h"
#endif

#include "utilsModule/log/loggerDefine.h"
#ifdef USE_EDITOR
#include "IconsFontAwesome5.h"
#include "audioMixerWindow.h"
#include "cameraControlWindow.h"
#include "componentManagerWindow.h"
#include "coreModule/config.h"
#include "coreModule/ecs/components/facialAnimationComponent.h"
#include "coreModule/ecs/components/modelRenderer.h"
#include "coreModule/ecs/components/speechComponent.h"
#include "destructionCity.h"
#include "destructionEditor.h"
#include "editorLayout.h"
#include "editorModule/imguiHelper/ImGuiFileBrowser.h"
#include "editorTheme.h"
#include "facialSpeech.h"
#include "fileBrowser.h"
#include "guiAnimationGraphEditor.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "meleeSettingsWindow.h"
#include "menuBar.h"
#include "misc/cpp/imgui_stdlib.h"
#include "pbrMaterialEditor.h"
#include "physicsDebugWindow.h"
#include "tilePainter.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/arenaCombatComponent.h"
#include "coreModule/ecs/components/materialRenderer.h"
#include "coreModule/ecs/components/meleeComponent.h"
#include "coreModule/ecs/components/physics3dComponent.h"
#include "coreModule/ecs/components/vehicleComponent.h"
#include "resourceModule/materialManager.h"
#include <magic_enum.hpp>
#include <numbers>
#endif
#include "profillerWindow.h"
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/backends/interface/resourceStruct.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "renderingDemos.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/sceneManager.h"
#include "sceneTransformTool.h"
#include "spineInspector.h"
#include "spineShowcase.h"
#include "statWindow.h"
#include "textureWatcher.h"
#include "treeWindow.h"
#include "windowModule/inputManager/inputActions.h"
#include "windowModule/inputManager/inputManager.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <list>

using namespace IKIGAI::EDITOR;

namespace {
#if USE_PHYSICS_3D
template <class E> bool selectVehiclePart(const char* label, E& current) {
	bool changed = false;
	if (ImGui::BeginCombo(label, magic_enum::enum_name(current).data())) {
		for (auto option : magic_enum::enum_values<E>()) {
			const bool selected = option == current;
			if (ImGui::Selectable(magic_enum::enum_name(option).data(), selected)) {
				current = option;
				changed = true;
			}
			if (selected) {
				ImGui::SetItemDefaultFocus();
			}
		}
		ImGui::EndCombo();
	}
	return changed;
}
void drawCircuitChoices(IKIGAI::ECS::VehicleComponent& driver) {
	const auto current = driver.activeCircuit();
	if (!current) {
		return;
	}
	const auto& circuits = driver.getDescriptor().Circuits;
	for (size_t i = 0; i < circuits.size(); ++i) {
		const bool selected = current->getName() == circuits[i].Name;
		if (ImGui::Selectable(circuits[i].Name.c_str(), selected)) {
			driver.selectCircuit(i);
		}
		if (selected) {
			ImGui::SetItemDefaultFocus();
		}
	}
}
void drawCircuitSurface(IKIGAI::SCENE_SYSTEM::Scene& scene, IKIGAI::ECS::VehicleComponent& driver) {
	using namespace IKIGAI;
	using PHYSICS::RoadSurface;
	auto circuit = driver.activeCircuit();
	if (circuit && ImGui::BeginCombo("Track", circuit->getName().c_str())) {
		drawCircuitChoices(driver);
		ImGui::EndCombo();
		circuit = driver.activeCircuit();
	}
	const auto track = circuit ? circuit->findUniqueChild("Circuit road") : scene.findObjectByName("Circuit road");
	if (!track) {
		return;
	}
	auto collider = track->getComponent<ECS::Physics3DComponent>();
	auto renderer = track->getComponent<ECS::MaterialRenderer>();
	if (!collider || !renderer) {
		return;
	}
	struct SurfaceOption {
		RoadSurface surface;
		const char* name;
		const char* material;
	};
	static constexpr SurfaceOption options[] { { RoadSurface::Asphalt, "Asphalt", "/materials/vehicle/Asphalt.mat" },
		{ RoadSurface::WetAsphalt, "Wet asphalt", "/materials/vehicle/WetAsphalt.mat" }, { RoadSurface::Ice, "Ice", "/materials/vehicle/Ice.mat" },
		{ RoadSurface::Mud, "Mud", "/materials/vehicle/Mud.mat" }, { RoadSurface::Sand, "Sand", "/materials/vehicle/Sand.mat" },
		{ RoadSurface::Snow, "Snow", "/materials/vehicle/Snow.mat" }, { RoadSurface::DirtRoad, "Dirt road", "/materials/vehicle/DirtRoad.mat" } };
	const auto current = std::ranges::find(options, collider->settings.Surface, &SurfaceOption::surface);
	if (ImGui::BeginCombo("Track surface", current == std::end(options) ? "Collider" : current->name)) {
		for (const auto& option : options) {
			const bool selected = option.surface == collider->settings.Surface;
			if (ImGui::Selectable(option.name, selected) && !selected) {
				if (auto material = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().loadResource(option.material)) {
					renderer->setMaterial(0, material);
					collider->settings.Surface = option.surface;
					collider->settings.Friction = PHYSICS::tireResponse(PHYSICS::TireStyle::Road, option.surface, 1.f).grip;
				}
			}
			if (selected) {
				ImGui::SetItemDefaultFocus();
			}
		}
		ImGui::EndCombo();
	}
}
void drawCornerHistory(const IKIGAI::ECS::VehicleComponent& driver) {
	using Driver = IKIGAI::ECS::VehicleComponent;
	const auto& samples = driver.cornerHistory();
	if (samples.empty()) {
		return;
	}
	const ImVec4 steerColor { .95f, .84f, .35f, 1.f };
	const ImVec4 frontColor { .30f, .78f, 1.f, 1.f };
	const ImVec4 rearColor { 1.f, .47f, .36f, 1.f };
	const ImVec4 yawColor { .63f, .9f, .55f, 1.f };
	ImGui::TextColored(steerColor, "Mean steer");
	ImGui::SameLine();
	ImGui::TextColored(frontColor, "Front slip");
	ImGui::SameLine();
	ImGui::TextColored(rearColor, "Rear slip");
	constexpr float degrees = 180.f / std::numbers::pi_v<float>;
	auto plot = [&](bool rate) {
		float extent = rate ? 30.f : 10.f;
		for (const auto& s : samples) {
			const float magnitude = rate ? std::abs(s.yawRate)
										 : std::max({ std::abs(s.steering), std::abs(s.frontSlip.value_or(0)), std::abs(s.rearSlip.value_or(0)) });
			extent = std::max(extent, std::ceil(magnitude * degrees / 10.f) * 10.f);
		}
		ImGui::TextDisabled(rate ? "+/-%.0f deg/s" : "+/-%.0f deg", extent);
		const auto pos = ImGui::GetCursorScreenPos();
		const float width = std::max(1.f, ImGui::GetContentRegionAvail().x);
		constexpr float height = 64.f;
		ImGui::Dummy({ width, height });
		auto* draw = ImGui::GetWindowDrawList();
		draw->AddRectFilled(pos, { pos.x + width, pos.y + height }, ImGui::GetColorU32(ImGuiCol_FrameBg));
		const float middle = pos.y + height * .5f;
		draw->AddLine({ pos.x, middle }, { pos.x + width, middle }, ImGui::GetColorU32(ImGuiCol_Border));
		auto trace = [&](auto member, ImVec4 color) {
			std::optional<ImVec2> previous;
			for (const auto& sample : samples) {
				const std::optional<float> value = sample.*member;
				if (!value) {
					previous.reset();
					continue;
				}
				const auto age = samples.back().time - sample.time;
				const ImVec2 point { pos.x + width * static_cast<float>(1. - age / Driver::historySeconds),
					middle - *value * degrees / extent * (height * .5f - 1.f) };
				if (previous) {
					draw->AddLine(*previous, point, ImGui::GetColorU32(color));
				}
				previous = point;
			}
		};
		if (rate) {
			trace(&Driver::CornerSample::yawRate, yawColor);
		}
		else {
			trace(&Driver::CornerSample::steering, steerColor);
			trace(&Driver::CornerSample::frontSlip, frontColor);
			trace(&Driver::CornerSample::rearSlip, rearColor);
		}
	};
	plot(false);
	ImGui::TextColored(yawColor, "Body yaw rate");
	plot(true);
}
void drawHandlingPresets(IKIGAI::ECS::VehicleComponent& driver) {
	using namespace IKIGAI::PHYSICS;
	if (!ImGui::BeginCombo("Handling preset", "Apply tuning...")) {
		return;
	}
	struct Tune {
		const char* label;
		DriveLayout drive;
		TireStyle tires;
		SuspensionStyle springs;
		float torque;
		float differential;
		float shift;
		float assist;
		float steering;
		SteeringSpeedRange range;
		DriftTuning drift;
		AxleGripCurve front;
		AxleGripCurve rear;
	};
	static constexpr Tune tunes[] { { "Underground 2 / street drift", DriveLayout::Rear, TireStyle::Performance, SuspensionStyle::Sport, 2450, .72f,
									.11f, .96f, 1.65f, { 45, 135 }, { true, 1, .85f, 32, .39f }, { 13, .94f }, { 10, .78f } },
		{ "Burnout Paradise / high speed", DriveLayout::All, TireStyle::Performance, SuspensionStyle::Sport, 3400, .48f, .07f, 1, 1.48f, { 65, 190 },
		{ true, 1, .65f, 20, .24f }, { 16, 1 }, { 14, .95f } },
		{ "MotorStorm / off-road", DriveLayout::All, TireStyle::AllTerrain, SuspensionStyle::Touring, 2900, .84f, .14f, .82f, 1.32f, { 35, 115 },
		{ true, 1, .6f, 28, .65f }, { 12, .84f }, { 11, .76f } },
		{ "Grip / party", DriveLayout::All, TireStyle::Performance, SuspensionStyle::Authored, 2350, .55f, .1f, 1, 1.85f, { 30, 110 },
		{ false, 1, .5f, 24, .3f }, { 16, 1 }, { 16, 1 } },
		{ "Proving ground / original", DriveLayout::Rear, TireStyle::Road, SuspensionStyle::Authored, 1200, 0, .16f, .85f, 1, {}, {}, {}, {} } };
	for (const auto& tune : tunes) {
		if (!ImGui::Selectable(tune.label)) {
			continue;
		}
		auto parts = driver.config();
		parts.drive = tune.drive;
		parts.tires = tune.tires;
		parts.suspension = tune.springs;
		parts.engine = EngineStyle::Authored;
		parts.driveTorque = tune.torque;
		parts.differentialLock = tune.differential;
		parts.shiftSeconds = tune.shift;
		driver.configure(parts);
		const auto& settings = driver.getDescriptor();
		driver.setControls(tune.assist, settings.Steering, settings.Transmission);
		driver.setHighSpeedSteering(tune.steering);
		driver.setSteeringSpeedRange(tune.range);
		driver.setDriftTuning(tune.drift);
		driver.setAxleGrip(VehicleAxle::Front, { tune.front });
		driver.setAxleGrip(VehicleAxle::Rear, { tune.rear });
	}
	ImGui::EndCombo();
}
void drawVehicleWorkshop(IKIGAI::SCENE_SYSTEM::Scene& scene, bool& open) {
	using namespace IKIGAI;
	using namespace PHYSICS;
	ImGui::SetNextWindowSize({ 425, 600 }, ImGuiCond_FirstUseEver);
	if (ImGui::Begin("Vehicle workshop", &open)) {
		bool found = false;
		for (auto& driver : scene.getWorld().getComponentManager()->getComponentsArray<ECS::VehicleComponent>()) {
			if (!scene.getObjectIndex(driver.obj.get())) {
				continue;
			}
			found = true;
			ImGui::PushID(&driver);
			drawCircuitSurface(scene, driver);
			ImGui::TextUnformatted(driver.obj->getName().c_str());
			drawHandlingPresets(driver);
			const auto& settings = driver.getDescriptor();
			float assistPercent = settings.Assistance * 100.f;
			auto steering = settings.Steering;
			auto transmission = settings.Transmission;
			ImGui::TextUnformatted("Handling assist: Simulation to Arcade");
			ImGui::SetNextItemWidth(-1.f);
			bool controlsChanged = ImGui::SliderFloat("##HandlingAssist", &assistPercent, 0.f, 100.f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp);
			if (ImGui::IsItemHovered()) {
				ImGui::SetTooltip("Arcade increases launch torque, cornering grip and steering response.");
			}
			float highSpeedSteering = settings.HighSpeedSteering * 100.f;
			ImGui::SetNextItemWidth(-150.f);
			if (ImGui::SliderFloat("High-speed steering", &highSpeedSteering, Vehicle::minHighSpeedSteering * 100.f,
					Vehicle::maxHighSpeedSteering * 100.f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp)) {
				driver.setHighSpeedSteering(highSpeedSteering / 100.f);
			}
			if (ImGui::IsItemHovered()) {
				ImGui::SetTooltip("Higher values tighten fast turns. 100%% uses the original steering.");
			}
			SteeringSpeedRange range = settings;
			ImGui::SetNextItemWidth(-150.f);
			bool rangeEdited
				= ImGui::SliderFloat("Steering starts at", &range.startKmh, 0.f, range.fullKmh - 1.f, "%.0f km/h", ImGuiSliderFlags_AlwaysClamp);
			ImGui::SetNextItemWidth(-150.f);
			rangeEdited |= ImGui::SliderFloat(
				"Full steering at", &range.fullKmh, range.startKmh + 1.f, SteeringSpeedRange::maxKmh, "%.0f km/h", ImGuiSliderFlags_AlwaysClamp);
			if (rangeEdited) {
				driver.setSteeringSpeedRange(range);
			}
			if (ImGui::TreeNode("Axle grip curves")) {
				for (auto axle : { VehicleAxle::Front, VehicleAxle::Rear }) {
					const char* label = axle == VehicleAxle::Front ? "Front axle" : "Rear axle";
					ImGui::PushID(label);
					ImGui::TextUnformatted(label);
					auto curve = axle == VehicleAxle::Front ? settings.FrontGrip : settings.RearGrip;
					bool edited = ImGui::SliderFloat("Breakaway angle", &curve.breakawayDegrees, AxleGripCurve::minAngleDegrees,
						AxleGripCurve::maxAngleDegrees, "%.1f deg", ImGuiSliderFlags_AlwaysClamp);
					float percent = curve.remainingGrip * 100.f;
					if (ImGui::SliderFloat("Remaining grip", &percent, 0.f, 100.f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp)) {
						curve.remainingGrip = percent / 100.f;
						edited = true;
					}
					if (edited) {
						driver.setAxleGrip(axle, curve);
					}
					std::array<float, 91> grip {};
					for (size_t i = 0; i < grip.size(); ++i) {
						grip[i] = curve.gripAt(static_cast<float>(i)) * 100.f;
					}
					ImGui::PlotLines(
						"##grip", grip.data(), static_cast<int>(grip.size()), 0, "Lateral grip (%) / slip 0-90 deg", 0.f, 100.f, { 0, 48 });
					ImGui::PopID();
				}
				ImGui::TreePop();
			}
			DriftTuning tuning = settings;
			if (ImGui::Checkbox("Arcade drift", &tuning.driftEnabled)) {
				driver.setDriftTuning(tuning);
			}
			if (!tuning.driftEnabled) {
				float strength = tuning.antiSkidStrength * 100.f;
				if (ImGui::SliderFloat("Anti-skid assist", &strength, 0.f, 100.f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp)) {
					tuning.antiSkidStrength = strength / 100.f;
					driver.setDriftTuning(tuning);
				}
			}
			if (tuning.driftEnabled && ImGui::TreeNode("Drift tuning")) {
				ImGui::PushItemWidth(-165.f);
				float sensitivity = tuning.breakawaySensitivity * 100.f;
				bool edited = ImGui::SliderFloat("Handbrake sensitivity", &sensitivity, 0.f, 100.f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp);
				if (edited) {
					tuning.breakawaySensitivity = sensitivity / 100.f;
				}
				if (ImGui::IsItemHovered()) {
					ImGui::SetTooltip("Higher values start a slide with less steering and a shorter handbrake tap.");
				}
				edited |= ImGui::SliderFloat(
					"Power angle", &tuning.powerAngleDegrees, DriftTuning::minAngle, DriftTuning::maxAngle, "%.0f deg", ImGuiSliderFlags_AlwaysClamp);
				if (ImGui::IsItemHovered()) {
					ImGui::SetTooltip("Target slip angle at full throttle with centred steering.");
				}
				edited |= ImGui::SliderFloat("Recovery time", &tuning.recoverySeconds, DriftTuning::minRecovery, DriftTuning::maxRecovery, "%.2f s",
					ImGuiSliderFlags_AlwaysClamp);
				if (ImGui::IsItemHovered()) {
					ImGui::SetTooltip("Time for drift assistance to fade after lifting the throttle.");
				}
				if (edited) {
					driver.setDriftTuning(tuning);
				}
				ImGui::PopItemWidth();
				ImGui::TreePop();
			}
			controlsChanged |= selectVehiclePart("Steering", steering);
			controlsChanged |= selectVehiclePart("Transmission", transmission);
			if (controlsChanged) {
				driver.setControls(assistPercent / 100.f, steering, transmission);
			}
			if (transmission == TransmissionMode::Direct) {
				ImGui::TextUnformatted("W forward / S reverse");
			}
			else {
				const int gear = driver.gear();
				if (transmission == TransmissionMode::ForwardReverse) {
					ImGui::Text("W throttle   Q reverse / E drive   [%s]", gear < 0 ? "R" : "D");
				}
				else {
					ImGui::Text("W throttle   Q down / E up   [%s]", gear < 0 ? "R" : gear == 0 ? "N" : std::to_string(gear).c_str());
				}
			}
			ImGui::TextUnformatted("A/D steer   Space handbrake   LCtrl brake");
			if (!settings.Pads.empty() || !settings.Circuits.empty()) {
				ImGui::TextUnformatted("? ramp: random, or hold J left / K spin / L right");
				ImGui::TextDisabled("Banked ramp: follow the arrow, single or double roll.");
			}
			if (tuning.driftEnabled && assistPercent > 0.f) {
				ImGui::TextDisabled("Drift: tap Space in a turn, then hold W.");
			}
			if (auto rigidBody = driver.obj->getComponent<ECS::Physics3DComponent>(); rigidBody && rigidBody->runtime) {
				if (auto world = rigidBody->runtime->world.lock()) {
					if (auto* car = world->vehicle(rigidBody->simulationId())) {
						ImGui::Text("%.0f km/h    Nitro (LShift + W)   %.0f%%", car->state.speed * 3.6f, car->state.nitroCharge * 100.f);
						if (ImGui::CollapsingHeader("Corner telemetry", ImGuiTreeNodeFlags_DefaultOpen)) {
							const auto& state = car->state;
							constexpr float degrees = 180.f / std::numbers::pi_v<float>;
							ImGui::Text("Wheel steer   L %+.1f   R %+.1f deg", state.wheels[0].steer * degrees, state.wheels[1].steer * degrees);
							for (auto axle : { VehicleAxle::Front, VehicleAxle::Rear }) {
								const char* label = axle == VehicleAxle::Front ? "Front slip" : "Rear slip";
								if (auto slip = state.axleSlipAngle(axle)) {
									ImGui::Text("%s   %+.1f deg", label, *slip * degrees);
								}
								else {
									ImGui::Text("%s   No contact", label);
								}
							}
							for (size_t i = 0; i < state.wheels.size(); ++i) {
								if ((i < 2 && car->config.drive == DriveLayout::Rear) || (i >= 2 && car->config.drive == DriveLayout::Front)) {
									continue;
								}
								constexpr std::array names { "FL", "FR", "RL", "RR" };
								const auto& wheel = state.wheels[i];
								const float rpm = wheel.angularSpeed * 30.f / std::numbers::pi_v<float>;
								if (wheel.normalLoad > 0) {
									ImGui::Text("%s  %+.0f rpm   slip %+.1f m/s", names[i], rpm, wheel.longitudinalSlipSpeed);
								}
								else {
									ImGui::Text("%s  %+.0f rpm   No contact", names[i], rpm);
								}
							}
							ImGui::Text("Body yaw rate   %+.1f deg/s", state.yawRate * degrees);
							if (ImGui::TreeNode("History (last 5 s)")) {
								drawCornerHistory(driver);
								ImGui::TreePop();
							}
						}
						if (std::abs(car->state.driftEngagement) > .05f) {
							ImGui::Text("Drift angle   %.0f deg", std::abs(car->state.driftAngle) * 180.f / std::numbers::pi_v<float>);
						}
					}
				}
			}
			ImGui::Separator();
			auto parts = driver.config();
			bool changed = false;
			if (ImGui::Button("Sports car")) {
				parts = vehiclePreset(ChassisStyle::Sport);
				changed = true;
			}
			ImGui::SameLine();
			if (ImGui::Button("Crossover")) {
				parts = vehiclePreset(ChassisStyle::Crossover);
				changed = true;
			}
			ImGui::SameLine();
			if (ImGui::Button("Truck")) {
				parts = vehiclePreset(ChassisStyle::Truck);
				changed = true;
			}
			changed |= selectVehiclePart("Chassis", parts.chassis);
			auto rigid = driver.obj->getComponent<ECS::Physics3DComponent>();
			if (rigid) {
				const float chassisMass = parts.chassis == ChassisStyle::Authored ? rigid->settings.Mass : chassisDimensions(parts.chassis).mass;
				float mass = parts.massOverrideKg > 0 ? parts.massOverrideKg : chassisMass;
				if (ImGui::DragFloat("Mass (kg)", &mass, 5.f, 1.f, 100000.f, "%.0f", ImGuiSliderFlags_AlwaysClamp)) {
					parts.massOverrideKg = mass;
					changed = true;
				}
				if (parts.massOverrideKg > 0 && ImGui::SmallButton("Use chassis mass")) {
					parts.massOverrideKg = 0;
					changed = true;
				}
			}
			changed |= selectVehiclePart("Suspension", parts.suspension);
			changed |= selectVehiclePart("Wheel contact", parts.wheelContact);
			if (ImGui::IsItemHovered()) {
				ImGui::SetTooltip("Raycast samples under the hub. SphereSweep uses the tire radius at edges and curbs.");
			}
			changed |= selectVehiclePart("Tires", parts.tires);
			changed |= selectVehiclePart("Brakes", parts.brakes);
			changed |= selectVehiclePart("Engine", parts.engine);
			changed |= selectVehiclePart("Drive", parts.drive);
			float lockPercent = parts.differentialLock * 100.f;
			if (ImGui::SliderFloat("Differential lock", &lockPercent, 0.f, 100.f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp)) {
				parts.differentialLock = lockPercent / 100.f;
				changed = true;
			}
			if (ImGui::IsItemHovered()) {
				ImGui::SetTooltip("0%%: open axle. 100%%: driven wheels on each axle rotate together.");
			}
			ImGui::Separator();
			if (ImGui::TreeNode("Engine and gearbox")) {
				const auto effective = parts.resolved();
				if (rigid && rigid->runtime) {
					if (auto world = rigid->runtime->world.lock()) {
						if (auto* car = world->vehicle(rigid->simulationId())) {
							ImGui::Text("%.0f RPM   Gear %d%s", car->state.engineRpm, car->state.engagedGear,
								car->state.shiftRemaining > 0 ? " (shifting)" : "");
						}
					}
				}
				changed |= ImGui::SliderFloat(
					"Idle RPM", &parts.idleRpm, 300.f, std::min(3000.f, parts.redlineRpm - 500.f), "%.0f", ImGuiSliderFlags_AlwaysClamp);
				changed |= ImGui::SliderFloat("Redline RPM", &parts.redlineRpm, parts.idleRpm + 500.f, 16000.f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
				ImGui::PlotLines(
					"Torque curve", parts.torqueCurve.data(), static_cast<int>(parts.torqueCurve.size()), 0, "Idle to redline", 0.f, 1.f, { 0, 48 });
				for (size_t i = 0; i < parts.torqueCurve.size(); ++i) {
					char label[48];
					std::snprintf(label, sizeof(label), "Torque at %.0f RPM",
						std::lerp(parts.idleRpm, parts.redlineRpm, float(i) / (parts.torqueCurve.size() - 1)));
					float torque = effective.driveTorque / VehicleConfig::referenceReduction * parts.torqueCurve[i];
					if (effective.driveTorque > 0
						&& ImGui::SliderFloat(label, &torque, 0.f, effective.driveTorque / VehicleConfig::referenceReduction, "%.1f Nm",
							ImGuiSliderFlags_AlwaysClamp)) {
						parts.torqueCurve[i] = std::clamp(torque * VehicleConfig::referenceReduction / effective.driveTorque, 0.f, 1.f);
						changed = true;
					}
				}
				changed |= ImGui::SliderFloat("Final drive", &parts.finalDrive, 1.f, 8.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
				changed |= ImGui::SliderFloat("Reverse ratio", &parts.reverseRatio, .25f, 8.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
				for (size_t i = 0; i < parts.forwardRatios.size(); ++i) {
					const auto label = "Gear " + std::to_string(i + 1) + " ratio";
					const float low = i + 1 < parts.forwardRatios.size() ? parts.forwardRatios[i + 1] + .01f : .25f;
					const float high = i > 0 ? parts.forwardRatios[i - 1] - .01f : 8.f;
					if (high > low) {
						changed |= ImGui::SliderFloat(label.c_str(), &parts.forwardRatios[i], low, high, "%.2f", ImGuiSliderFlags_AlwaysClamp);
					}
				}
				changed |= ImGui::SliderFloat("Shift time", &parts.shiftSeconds, 0.f, 2.f, "%.2f s", ImGuiSliderFlags_AlwaysClamp);
				ImGui::TreePop();
			}
			if (ImGui::TreeNode("Fine tuning")) {
				auto effective = parts.resolved();
				if (ImGui::SliderFloat("Drive torque", &effective.driveTorque, 200, 6000, "%.0f Nm")) {
					parts.engine = EngineStyle::Authored;
					parts.driveTorque = effective.driveTorque;
					changed = true;
				}
				bool adjustSpring = ImGui::SliderFloat("Spring rate", &effective.stiffness, 15000, 140000, "%.0f N/m");
				adjustSpring |= ImGui::SliderFloat("Compression damping", &effective.compressionDamping, 500, 15000, "%.0f Ns/m");
				adjustSpring |= ImGui::SliderFloat("Rebound damping", &effective.reboundDamping, 500, 20000, "%.0f Ns/m");
				if (adjustSpring) {
					parts.suspension = SuspensionStyle::Authored;
					parts.restLength = effective.restLength;
					parts.maxCompression = effective.maxCompression;
					parts.maxDroop = effective.maxDroop;
					parts.antiRollStiffness = effective.antiRollStiffness;
					parts.maxSuspensionForce = effective.maxSuspensionForce;
					parts.stiffness = effective.stiffness;
					parts.compressionDamping = effective.compressionDamping;
					parts.reboundDamping = effective.reboundDamping;
					changed = true;
				}
				ImGui::TreePop();
			}
			ImGui::TextUnformatted("Centre of mass (metres)");
			changed |= ImGui::SliderFloat("Lateral X", &parts.centerOfMass.x, -.65f, .65f, "%.2f");
			changed |= ImGui::SliderFloat("Height Y", &parts.centerOfMass.y, -.45f, .65f, "%.2f");
			changed |= ImGui::SliderFloat("Forward Z", &parts.centerOfMass.z, -1.f, 1.f, "%.2f");
			if (ImGui::Button("Centre on chassis")) {
				parts.centerOfMass = {};
				changed = true;
			}
			if (changed) {
				driver.configure(parts);
			}
			if (rigid && rigid->runtime) {
				if (auto world = rigid->runtime->world.lock()) {
					if (auto* car = world->vehicle(rigid->simulationId())) {
						ImGui::Text("Mass %.0f kg   Drive torque %.0f Nm", rigid->body()->getMass(), car->config.driveTorque);
						constexpr std::array names { "Front left", "Front right", "Rear left", "Rear right" };
						for (size_t i = 0; i < names.size(); ++i) {
							const auto& wheel = car->state.wheels[i];
							ImGui::Text("%s: %s   %.0f N", names[i], wheel.normalLoad > 0 ? magic_enum::enum_name(wheel.surface).data() : "Air",
								wheel.normalLoad);
						}
					}
				}
			}
			ImGui::PopID();
		}
		if (!found) {
			ImGui::TextUnformatted("Open a scene with a VehicleComponent.");
		}
		// The workshop stays open while driving. An idle window can hold ImGui navigation
		// focus even when no widget consumes the driving keys.
		const auto& io = ImGui::GetIO();
		if (found && ImGui::IsWindowFocused() && !ImGui::IsAnyItemActive() && !io.WantTextInput && !io.NavVisible
			&& !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
			ImGui::SetNextFrameWantCaptureKeyboard(false);
		}
	}
	ImGui::End();
}
#endif
void drawWaterWindow(IKIGAI::SCENE_SYSTEM::Scene& scene, bool& open) {
	using namespace IKIGAI;
	const auto* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos({ viewport->WorkPos.x + 10, viewport->WorkPos.y + 10 }, ImGuiCond_FirstUseEver);
	if (ImGui::Begin("Water and Wind", &open, ImGuiWindowFlags_AlwaysAutoResize)) {
		bool found = false;
		for (auto& water : scene.getWorld().getComponentManager()->getComponentsArray<ECS::WaterComponent>()) {
			if (!scene.getObjectIndex(water.obj.get())) {
				continue;
			}
			found = true;
			ImGui::PushItemWidth(138.f);
			ImGui::PushID(&water);
			ImGui::TextUnformatted(water.obj->getName().c_str());
			auto settings = water.getDescriptor();
			auto preset = ENVIRONMENT::Preset::Custom;
			bool changed = false;
			if (ImGui::Button("Calm")) {
				settings.Amplitude = .012f;
				settings.Wavelength = 8;
				settings.WindSpeed = .3f;
				settings.Current = 0;
				settings.Foam = 0;
				settings.Roughness = .06f;
				preset = ENVIRONMENT::Preset::Clear;
			}
			ImGui::SameLine();
			if (ImGui::Button("Breeze")) {
				settings.Amplitude = .16f;
				settings.Wavelength = 7;
				settings.WindSpeed = 4;
				settings.Current = .12f;
				settings.Foam = .35f;
				settings.Roughness = .14f;
				preset = ENVIRONMENT::Preset::WhiteClouds;
			}
			ImGui::SameLine();
			if (ImGui::Button("Storm")) {
				settings.Amplitude = 1.05f;
				settings.Wavelength = 11;
				settings.WindSpeed = 19;
				settings.Current = .35f;
				settings.Foam = .9f;
				settings.Roughness = .25f;
				preset = ENVIRONMENT::Preset::Storm;
			}
			changed |= ImGui::SliderFloat("Amplitude (m)", &settings.Amplitude, 0, 2);
			changed |= ImGui::SliderFloat("Wavelength (m)", &settings.Wavelength, 2, 40);
			bool windChanged = ImGui::SliderFloat("Wind (m/s)", &settings.WindSpeed, 0, 40);
			windChanged |= ImGui::SliderFloat("Heading (deg)", &settings.Heading, -180, 180);
			changed |= ImGui::SliderFloat("Current (m/s)", &settings.Current, -3, 3);
			changed |= ImGui::ColorEdit3("Water color", &settings.Color.x);
			changed |= ImGui::SliderFloat("Roughness", &settings.Roughness, .04f, 1);
			changed |= ImGui::SliderFloat("Whitecaps", &settings.Foam, 0, 1);
			changed |= ImGui::SliderFloat("Hull foam", &settings.HullFoam, 0, 1);
			changed |= ImGui::SliderFloat("Gerstner steepness", &settings.GerstnerSteepness, 0, .6f);
			changed |= ImGui::SliderFloat("Crest foam", &settings.CrestFoam, 0, 1);
			changed |= ImGui::Checkbox("Underwater", &settings.Underwater);
			if (settings.Underwater) {
				changed |= ImGui::SliderFloat("Attenuation per metre", &settings.UnderwaterDensity, 0, 5);
				changed |= ImGui::SliderFloat("Distortion", &settings.UnderwaterDistortion, 0, .02f, "%.4f");
				changed |= ImGui::ColorEdit3("Scattering color", &settings.UnderwaterColor.x);
			}
			changed |= ImGui::Checkbox("Water caustics", &settings.Caustics);
			if (settings.Caustics) {
				changed |= ImGui::SliderFloat("Caustic intensity", &settings.CausticsIntensity, 0, 5);
			}
			if (changed || windChanged || preset != ENVIRONMENT::Preset::Custom) {
				water.configure(settings);
			}
			if (windChanged || preset != ENVIRONMENT::Preset::Custom) {
				if (auto* env = ECS::EnvironmentSystem::active(scene)) {
					auto weather = env->settings();
					if (preset != ENVIRONMENT::Preset::Custom) {
						weather = ENVIRONMENT::presetSettings(preset, weather);
					}
					const float angle = settings.Heading * .01745329252f;
					weather.WindDirection = { std::cos(angle), std::sin(angle) };
					weather.WindSpeed = settings.WindSpeed;
					env->apply(weather);
				}
			}
			ImGui::PopItemWidth();
			ImGui::PopID();
		}
		if (!found) {
			ImGui::TextUnformatted("Add a WaterComponent to this scene.");
		}
	}
	ImGui::End();
}
struct FaceControls {
	IKIGAI::AUDIO::SpeechSettings settings {};
	bool voiceLoaded = false;
	std::unique_ptr<FacialSpeech> speech {};
	char text[1024] = "Hello! It is good to see you.";
	std::string error {};
};

void drawHeadPad(IKIGAI::ECS::TransformComponent& transform) {
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const float size = ImGui::GetFrameHeight() * 3.5f;
	auto rotation = transform.getLocalRotationDeg();
	ImGui::InvisibleButton("Head direction", { size, size });
	if (ImGui::IsItemActive()) {
		const auto mouse = ImGui::GetMousePos();
		rotation.y = -35.f * std::clamp(2.f * (mouse.x - origin.x) / size - 1.f, -1.f, 1.f);
		rotation.x = -22.f * std::clamp(2.f * (mouse.y - origin.y) / size - 1.f, -1.f, 1.f);
		transform.setLocalRotationDeg(rotation);
	}
	const ImVec2 center { origin.x + size / 2, origin.y + size / 2 };
	auto* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(origin, { origin.x + size, origin.y + size }, ImGui::GetColorU32(ImGuiCol_FrameBg), 4);
	const auto guide = ImGui::GetColorU32(ImGuiCol_Border);
	draw->AddLine({ origin.x, center.y }, { origin.x + size, center.y }, guide);
	draw->AddLine({ center.x, origin.y }, { center.x, origin.y + size }, guide);
	draw->AddCircleFilled(
		{ center.x - rotation.y / 35.f * size / 2, center.y - rotation.x / 22.f * size / 2 }, 4.f, ImGui::GetColorU32(ImGuiCol_SliderGrabActive));
	ImGui::SetItemTooltip("Drag to turn the head");
}

void drawFacialExpressions(IKIGAI::SCENE_SYSTEM::Scene& scene, FaceControls& controls) {
	using namespace IKIGAI;
	const auto object = scene.findObjectByName("Ceramic face");
	if (!object) {
		controls.speech.reset();
		return;
	}
	const auto facial = object->getComponent<ECS::FacialAnimationComponent>();
	const auto renderer = object->getComponent<ECS::ModelRenderer>();
	if (!facial || !renderer || !renderer->getModel()) {
		controls.speech.reset();
		return;
	}
	const auto* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(
		{ viewport->WorkPos.x + viewport->WorkSize.x - 12, viewport->WorkPos.y + ImGui::GetFrameHeight() + 8 }, ImGuiCond_FirstUseEver, { 1.f, 0.f });
	const bool expanded = ImGui::Begin("Facial Expressions", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
	try {
		facial->bind(*renderer->getModel());
		const auto speaker = object->getComponent<ECS::SpeechComponent>();
		if (speaker && !controls.voiceLoaded) {
			controls.settings = speaker->getDescriptor().Voice;
			controls.voiceLoaded = true;
		}
		const bool hadSpeech = static_cast<bool>(controls.speech);
		const bool playing = speaker ? speaker->playing() : hadSpeech;
		if (expanded) {
			drawSpeechSettings(controls.settings);
			ImGui::TextUnformatted("Phrase");
			ImGui::SetNextItemWidth(ImGui::GetFontSize() * 17);
			const bool submit = ImGui::InputText("##Phrase", controls.text, sizeof(controls.text), ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::BeginDisabled(controls.text[0] == '\0');
			if (ImGui::Button(playing ? "Restart" : "Speak") || submit) {
				controls.error.clear();
				try {
					if (speaker) {
						if (!speaker->speak(controls.text, controls.settings)) {
							controls.error = "Audio output is unavailable.";
						}
					}
					else {
						controls.speech = std::make_unique<FacialSpeech>(controls.text, controls.settings);
					}
				} catch (const std::exception& error) {
					controls.error = error.what();
				}
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(!playing);
			if (ImGui::Button("Stop")) {
				if (speaker) {
					speaker->stop();
				}
				controls.speech.reset();
			}
			ImGui::EndDisabled();
			if (!controls.error.empty()) {
				ImGui::TextWrapped("%s", controls.error.c_str());
			}
			ImGui::SeparatorText("Expression");
			if (ImGui::Button("Neutral")) {
				facial->clearWeights();
			}
			for (const auto& clip : facial->availableClips()) {
				ImGui::SameLine();
				if (ImGui::Button(clip.c_str())) {
					facial->clearWeights();
					facial->play(clip);
				}
			}
			drawHeadPad(*object->getTransform());
			ImGui::SameLine();
			ImGui::BeginGroup();
			ImGui::PushItemWidth(ImGui::GetFontSize() * 6);
			for (const auto& target : facial->availableTargets()) {
				float value = facial->weight(target);
				if (ImGui::SliderFloat(target.c_str(), &value, 0.f, 1.f)) {
					facial->setWeight(target, value);
				}
			}
			ImGui::PopItemWidth();
			ImGui::EndGroup();
		}
		if (speaker) {
			speaker->syncMouth();
		}
		if (controls.speech) {
			const auto pose = controls.speech->sample();
			if (pose) {
				facial->setWeightOverride("Jaw open", pose->jaw);
				facial->setWeightOverride("Lip round", pose->round);
			}
			else {
				controls.speech.reset();
			}
		}
		if (hadSpeech && !controls.speech) {
			facial->setWeightOverride("Jaw open", std::nullopt);
			facial->setWeightOverride("Lip round", std::nullopt);
		}
	} catch (const std::exception& error) {
		ImGui::TextWrapped("%s", error.what());
	}
	ImGui::End();
}
}

struct EditorRender::Internal {
	std::unique_ptr<MenuBar> mMenu;
	ProfillerWindow mProfiler;
	SurfaceBrushWindow mSurfaceBrushes;
	EnvironmentWindow mEnvironment;
	SceneTransformTool mSceneTransform;
#if USE_PHYSICS_3D
	DestructionCity mDestructionCity;
#endif
	ScreenProbeRoomControls mScreenProbeRoom;
	LayeredSpineControls mLayeredSpine;
	SpineInspector mSpineInspector;
	SpineShowcase mSpineShowcase;
	FaceControls mFaceControls {};
	AudioMixerWindow mAudioMixer {};
	TilePainter mTilePainter {};
	bool mWaterOpen = false;
	bool mVehicleOpen = false;
#if USE_PHYSICS_3D
	IKIGAI::UTILS::WeakPtr<IKIGAI::ECS::MeleeComponent> mMelee {};
#endif
	bool mWorkspaceVisible = true;
	bool mLayoutInitialized = false;
	bool mResetLayout = false;
	ImGuiID mDockspaceId = 0;
	TimelineAnimationWindow* mTimelineAnimation = nullptr;
#if USE_JSON_VIEWS && !defined(OCULUS)
	std::shared_ptr<SkeletalAnimationEditor> mSkeletalAnimation;
	std::shared_ptr<SpineAnimationEditor> mSpineAnimation;
	std::shared_ptr<RenderPipelineEditor> mRenderPipelineEditor;
	UI::ViewHost* mViewHost = nullptr;
#endif

	std::list<std::unique_ptr<EditorWindow>> mWindows;
	std::list<std::unique_ptr<EditorWindow>> mResWindows;

	Internal() {
		mMenu = std::make_unique<MenuBar>();
		mProfiler.setOpen(false);

		mWindows.push_back(std::make_unique<CameraControlWindow>());
		mWindows.push_back(std::make_unique<ComponentManagerWindow>());
		mWindows.push_back(std::make_unique<ComponentInspectorWindow>());
		mWindows.push_back(std::make_unique<TreeWindow>());
		mWindows.push_back(std::make_unique<StatWindow>());
		{
			auto timeline = std::make_unique<TimelineAnimationWindow>();
			mTimelineAnimation = timeline.get();
			mWindows.push_back(std::move(timeline));
		}
		mWindows.push_back(std::make_unique<FileBrowserWindow>("/"));
		mWindows.push_back(std::make_unique<TextureWatcherWindow>());

		// RENDER::ShaderResource res;
		// mWindows.push_back(std::make_unique<ResourceEditorWindow<RENDER::ShaderResource>>(res));
	}
};

EditorRender::~EditorRender() {
	if (IKIGAI::RESOURCES::ServiceManager::Check<IKIGAI::INPUT_SYSTEM::InputManager>()) {
		auto& input = IKIGAI::RESOURCES::ServiceManager::Get<IKIGAI::INPUT_SYSTEM::InputManager>();
		input.setUiCaptureProvider(nullptr);
		input.setMousePositionTransform({});
		input.clearGameViewport();
	}
}
void EditorRender::registerViews(UI::ViewHost& host) {
#if USE_JSON_VIEWS && !defined(OCULUS)
	mData->mViewHost = &host;
	mData->mSkeletalAnimation = std::make_shared<SkeletalAnimationEditor>();
	mData->mRenderPipelineEditor = std::make_shared<RenderPipelineEditor>();
	auto pipelineController = mData->mRenderPipelineEditor;
	host.store.factories["render_pipeline_editor"] = [pipelineController] { return pipelineController; };
	host.registerWidget(
		"pipeline.sections", [](const UI::Node&, UI::Controller& binding) { static_cast<RenderPipelineEditor&>(binding).drawSections(); });
	host.registerWidget(
		"pipeline.details", [](const UI::Node&, UI::Controller& binding) { static_cast<RenderPipelineEditor&>(binding).drawDetails(); });
	host.registerWidget(
		"pipeline.schedule", [](const UI::Node&, UI::Controller& binding) { static_cast<RenderPipelineEditor&>(binding).drawSchedule(); });
	auto controller = mData->mSkeletalAnimation;
	host.store.factories["skeletal_animation"] = [controller] { return controller; };
	host.registerWidget(
		"animation.assets", [](const UI::Node&, UI::Controller& binding) { static_cast<SkeletalAnimationEditor&>(binding).drawAssets(); });
	host.registerWidget(
		"animation.graph", [](const UI::Node&, UI::Controller& binding) { static_cast<SkeletalAnimationEditor&>(binding).drawGraph(); });
	host.registerWidget(
		"animation.details", [](const UI::Node&, UI::Controller& binding) { static_cast<SkeletalAnimationEditor&>(binding).drawDetails(); });
	host.registerWidget(
		"animation.preview", [](const UI::Node&, UI::Controller& binding) { static_cast<SkeletalAnimationEditor&>(binding).drawPreview(); });
	mData->mSpineAnimation = std::make_shared<SpineAnimationEditor>();
	auto spineController = mData->mSpineAnimation;
	host.store.factories["spine_animation"] = [spineController] { return spineController; };
	host.registerWidget("spine.assets", [](const UI::Node&, UI::Controller& binding) { static_cast<SpineAnimationEditor&>(binding).drawAssets(); });
	host.registerWidget("spine.graph", [](const UI::Node&, UI::Controller& binding) { static_cast<SpineAnimationEditor&>(binding).drawGraph(); });
	host.registerWidget("spine.details", [](const UI::Node&, UI::Controller& binding) { static_cast<SpineAnimationEditor&>(binding).drawDetails(); });
	host.registerWidget("spine.preview", [](const UI::Node&, UI::Controller& binding) { static_cast<SpineAnimationEditor&>(binding).drawPreview(); });
#else
	(void)host;
#endif
}
void EditorRender::openSurfaceBrushes() {
	mData->mSurfaceBrushes.setOpen(true);
}

EditorRender::EditorRender() {
	mData = std::make_unique<Internal>();
	ApplyEditorTheme();

	// Init imgui style

	ImGuiIO& io = ImGui::GetIO();
	(void)io;

	const float baseFontSize = 15.0f;
	ImFontConfig config;
	config.SizePixels = baseFontSize;
	io.Fonts->AddFontDefault(&config);

	const float iconFontSize = baseFontSize;

	// merge in icons from Font Awesome
	static const ImWchar icons_ranges[] = { ICON_MIN_FA, ICON_MAX_16_FA, 0 };
	ImFontConfig icons_config;
	icons_config.MergeMode = true;
	icons_config.PixelSnapH = true;
	icons_config.GlyphMinAdvanceX = iconFontSize;

	const std::string fontPath = std::string("/fonts/") + FONT_ICON_FILE_NAME_FAS;
	auto& fs = IKIGAI::RESOURCES::ServiceManager::Get<IKIGAI::RESOURCES::FileSystem>();
	if (auto cyrillic = fs.getFile("/fonts/a_AlternaSw.TTF", IKIGAI::RESOURCES::FileMode::READ); cyrillic && cyrillic->isValid()) {
		auto bytes = cyrillic->read();
		if (!bytes.empty()) {
			ImFontConfig merge {};
			merge.MergeMode = true;
			static constexpr ImWchar range[] { 0x0400, 0x04FF, 0 };
			void* data = IM_ALLOC(bytes.size());
			std::memcpy(data, bytes.data(), bytes.size());
			io.Fonts->AddFontFromMemoryTTF(data, static_cast<int>(bytes.size()), baseFontSize, &merge, range);
		}
	}
	auto fontFile = fs.getFile(fontPath, IKIGAI::RESOURCES::FileMode::READ);
	if (!fontFile || !fontFile->isValid()) {
		LOG_ERROR << "Icon font not found: " << fontPath;
	}
	else {
		auto bytes = fontFile->read();
		if (bytes.empty()) {
			LOG_ERROR << "Icon font is empty: " << fontPath;
		}
		else {
			void* fontData = IM_ALLOC(bytes.size());
			std::memcpy(fontData, bytes.data(), bytes.size());
			io.Fonts->AddFontFromMemoryTTF(fontData, static_cast<int>(bytes.size()), iconFontSize, &icons_config, icons_ranges);
		}
	}

	// ImGui_ImplVulkan_CreateFontsTexture();
	// #ifdef VULKAN_BACKEND
	//	auto& render =
	// reinterpret_cast<IKIGAI::RENDER::GameRendererVk&>(IKIGAI::RESOURCES::ServiceManager::Get<IKIGAI::RENDER::GameRendererInterface>());
	//	render.initForVk();
	// #endif

	// #ifdef DX12_BACKEND
	//	auto& render =
	// reinterpret_cast<IKIGAI::RENDER::GameRendererDx12&>(IKIGAI::RESOURCES::ServiceManager::Get<IKIGAI::RENDER::GameRendererInterface>()); #endif
	if (IKIGAI::RESOURCES::ServiceManager::Check<IKIGAI::INPUT_SYSTEM::InputManager>()) {
		auto& input = IKIGAI::RESOURCES::ServiceManager::Get<IKIGAI::INPUT_SYSTEM::InputManager>();
		input.setUiCaptureProvider([] {
			if (ImGui::GetCurrentContext()) {
				const auto& io = ImGui::GetIO();
				if (GlobalState.mViewportMode) {
					return IKIGAI::INPUT_SYSTEM::InputManager::UiCapture { !GlobalState.mViewportFocused || io.WantTextInput,
						!GlobalState.mViewportHovered || GlobalState.mSceneEditing };
				}
				return IKIGAI::INPUT_SYSTEM::InputManager::UiCapture { io.WantCaptureKeyboard, io.WantCaptureMouse || GlobalState.mSceneEditing };
			}
			return IKIGAI::INPUT_SYSTEM::InputManager::UiCapture {};
		});
		input.setMousePositionTransform([](IKIGAI::MATH::Vector2i raw) {
			if (!GlobalState.mViewportMode || !ImGui::GetCurrentContext() || GlobalState.mViewportExtent.x <= 0
				|| GlobalState.mViewportExtent.y <= 0) {
				return raw;
			}
			const auto mainViewport = ImGui::GetMainViewport();
			const IKIGAI::MATH::Vector2f mouse { float(raw.x) + mainViewport->Pos.x, float(raw.y) + mainViewport->Pos.y };
			return IKIGAI::MATH::Vector2i { std::clamp(
												int(mouse.x - GlobalState.mViewportOrigin.x), 0, std::max(0, int(GlobalState.mViewportExtent.x) - 1)),
				std::clamp(int(mouse.y - GlobalState.mViewportOrigin.y), 0, std::max(0, int(GlobalState.mViewportExtent.y) - 1)) };
		});
	}
}

void EditorRender::beginFrame(bool viewportMode) {
	(void)viewportMode;
	mData->mDockspaceId = 0;
}

void EditorRender::drawToolbar(bool viewportMode, IKIGAI::CORE::EditorFrameResult& result) {
	constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking;
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 12.0f, 5.0f });
	ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(32, 37, 44, 255));
	if (ImGui::BeginViewportSideBar("##EditorToolbar", ImGui::GetMainViewport(), ImGuiDir_Up, 42.0f, flags)) {
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored({ 0.39f, 0.71f, 1.0f, 1.0f }, "IKIGAI");
		ImGui::SameLine(0.0f, 20.0f);

		auto& manager = PREFABS::Manager();
		ImGui::BeginDisabled(!manager.hasCurrentScene());
		if (ImGui::Button(ICON_FA_SAVE "  Save")) {
			PREFABS::Try([] { PREFABS::Manager().saveToFile(); });
		}
		ImGui::SetItemTooltip("Save current scene");
		ImGui::EndDisabled();
		ImGui::SameLine(0.0f, 12.0f);

		auto& history = GlobalState.mCommandHistory;
		ImGui::BeginDisabled(history.getCurrentIndex() < 0 || mData->mSceneTransform.active() || mData->mSurfaceBrushes.isPainting());
		if (ImGui::Button(ICON_FA_UNDO "  Undo")) {
			PREFABS::Try([] { GlobalState.mCommandHistory.undo(); });
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(history.getCurrentIndex() + 1 >= static_cast<int>(history.getCommands().size()) || mData->mSceneTransform.active()
			|| mData->mSurfaceBrushes.isPainting());
		if (ImGui::Button(ICON_FA_REDO "  Redo")) {
			PREFABS::Try([] { GlobalState.mCommandHistory.redo(); });
		}
		ImGui::EndDisabled();
		ImGui::SameLine(0.0f, 20.0f);

		const auto toggleButton = [](const char* label, bool active) {
			if (active) {
				ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(36, 104, 161, 255));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(48, 126, 190, 255));
			}
			const bool pressed = ImGui::Button(label);
			if (active) {
				ImGui::PopStyleColor(2);
			}
			return pressed;
		};
		if (toggleButton(ICON_FA_MOUSE_POINTER "  Edit scene", mData->mSceneTransform.enabled)) {
			mData->mSceneTransform.enabled = !mData->mSceneTransform.enabled;
		}
		ImGui::SameLine();
		if (toggleButton(ICON_FA_BARS "  Panels", mData->mWorkspaceVisible)) {
			mData->mWorkspaceVisible = !mData->mWorkspaceVisible;
		}
		ImGui::SameLine();
		if (toggleButton(ICON_FA_EYE "  Viewport", viewportMode)) {
			result.toggleMode = true;
		}
		ImGui::SetItemTooltip("Toggle editor viewport  F10");
	}
	ImGui::End();
	ImGui::PopStyleColor();
	ImGui::PopStyleVar();
}

void EditorRender::drawGameViewport(const IKIGAI::CORE::EditorFrame& frame, IKIGAI::CORE::EditorFrameResult& result) {
	if (!frame.viewportMode) {
		return;
	}
	if (mData->mDockspaceId != 0) {
		ImGui::SetNextWindowDockID(mData->mDockspaceId, ImGuiCond_FirstUseEver);
	}
	const bool visible = ImGui::Begin("Game", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
	if (visible) {
		const ImVec2 available = ImGui::GetContentRegionAvail();
		const ImVec2 imageSize { std::max(1.0f, available.x), std::max(1.0f, available.y) };
		const auto& scale = ImGui::GetIO().DisplayFramebufferScale;
		result.viewportSize = { std::max(1, int(std::lround(imageSize.x * scale.x))), std::max(1, int(std::lround(imageSize.y * scale.y))) };
		if (frame.viewportTexture) {
			const bool flipY = IKIGAI::RENDER::DriverInterface::settings.backend == IKIGAI::RENDER::RenderSettings::Backend::OPENGL;
			ImGui::Image(reinterpret_cast<ImTextureID>(frame.viewportTexture->getImguiId()), imageSize, flipY ? ImVec2 { 0, 1 } : ImVec2 { 0, 0 },
				flipY ? ImVec2 { 1, 0 } : ImVec2 { 1, 1 });
		}
		else {
			ImGui::Dummy(imageSize);
		}
		const auto minimum = ImGui::GetItemRectMin();
		const auto maximum = ImGui::GetItemRectMax();
		GlobalState.mViewportOrigin = { minimum.x, minimum.y };
		GlobalState.mViewportExtent = { maximum.x - minimum.x, maximum.y - minimum.y };
		GlobalState.mViewportPixels = result.viewportSize;
		GlobalState.mViewportHovered = ImGui::IsItemHovered();
		GlobalState.mViewportFocused = ImGui::IsWindowFocused();
		GlobalState.mViewportPlatform = ImGui::GetWindowViewport();
		if (IKIGAI::RESOURCES::ServiceManager::Check<IKIGAI::INPUT_SYSTEM::InputManager>()) {
			IKIGAI::RESOURCES::ServiceManager::Get<IKIGAI::INPUT_SYSTEM::InputManager>().setGameViewport(
				{ imageSize.x, imageSize.y }, result.viewportSize);
		}
	}
	ImGui::End();
}

IKIGAI::CORE::EditorFrameResult EditorRender::draw(const IKIGAI::CORE::EditorFrame& frame) {
	IKIGAI::CORE::EditorFrameResult frameResult {};
	GlobalState.mViewportMode = frame.viewportMode;
	GlobalState.mViewportHovered = false;
	GlobalState.mViewportFocused = false;
	if (IKIGAI::RESOURCES::ServiceManager::Check<IKIGAI::INPUT_SYSTEM::InputManager>()) {
		IKIGAI::RESOURCES::ServiceManager::Get<IKIGAI::INPUT_SYSTEM::InputManager>().clearGameViewport();
	}
	static std::weak_ptr<void> historyScene;
	auto& manager = PREFABS::Manager();
#if USE_PHYSICS_3D
	mData->mDestructionCity.releaseExpired();
#endif
	if (manager.isEditingLocked()) {
		mData->mTimelineAnimation->stopPreview();
		mData->mDockspaceId
			= frame.viewportMode ? ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode) : 0;
		drawGameViewport(frame, frameResult);
		return frameResult;
	}
	const auto sourcePath = manager.getCurrentSceneSourcePath();
	const std::string_view path = sourcePath.starts_with('/') ? std::string_view(sourcePath).substr(1) : std::string_view(sourcePath);
	const bool city = path == "scenes/destruction-city.json";
	const bool destructionPlayground = path == "scenes/destruction-playground.json" || city;
	const bool layeredPlayground = path == "scenes/layered-materials.json";
	const bool weatheredCar = path == "scenes/weathered-car.json";
	const bool facialPlayground = path == "scenes/facial-expressions.json";
	const bool screenProbeRoom = path == std::string_view(ScreenProbeRoomPath).substr(1);
	const bool virtualGeometryGallery = path == std::string_view(VirtualGeometryGalleryPath).substr(1);
	const bool furRabbit = path == std::string_view(FurRabbitPath).substr(1);
	const bool cloth2D = path == std::string_view(Cloth2DPath).substr(1);
	const bool cloth3D = path == std::string_view(Cloth3DPath).substr(1);
	const bool softBody = path == std::string_view(SoftBodyPath).substr(1);
	const bool particleEvents = path == std::string_view(ParticleEventPath).substr(1);
	const bool vfxDemo = path == std::string_view(VfxDemoPath).substr(1);
	const bool directionalSprite = path == std::string_view(DirectionalSpritePath).substr(1);
	const bool directionalRig = path == std::string_view(DirectionalRigPath).substr(1);
	const bool layeredSpine
		= directionalRig || path == std::string_view(LayeredSpinePath).substr(1) || path == std::string_view(DirectionalSpinePath).substr(1);
	const bool weatherDemo = path == "scenes/environment-demo.json";
	const bool rocketLander = path == "scenes/rocket-lander.json";
	const bool vehicleDemo = path == "scenes/vehicle-proving-ground.json";
	const bool boatDemo = path == "scenes/drifting-boat.json";
	const bool flexDemo = path == "scenes/gui-flex.json" || path == "scenes/gui-inventory.json" || path == "scenes/gui-world.json";
	const bool navigationDemo = path == "scenes/navigation-gate.json" || path == "scenes/navigation-flight.json";
	const bool motionMatchingDemo = path == "third-person/game-animation-sample/mannequin/preview.json";
	const bool focusedDemo = motionMatchingDemo || navigationDemo || facialPlayground || weatheredCar || screenProbeRoom || virtualGeometryGallery
		|| furRabbit || cloth2D || cloth3D || softBody || particleEvents || vfxDemo || weatherDemo || boatDemo || vehicleDemo || rocketLander
		|| directionalSprite || layeredSpine || path == "scenes/lantern-terrace.json" || path == std::string_view(SpineboyMixerPath).substr(1)
		|| path == std::string_view(SponzaLightShaftsPath).substr(1) || flexDemo;
	if (manager.hasCurrentScene() && historyScene.lock() != manager.getCurrentScene().lifetime) {
		GlobalState.mCommandHistory.clear();
		GlobalState.mSelectObject.reset();
		historyScene = manager.getCurrentScene().lifetime;
		mData->mScreenProbeRoom.reset();
		mData->mFaceControls.speech.reset();
		mData->mFaceControls.voiceLoaded = false;
		mData->mFaceControls.error.clear();
		mData->mWaterOpen = boatDemo;
		mData->mVehicleOpen = vehicleDemo;
		bool focusGame = focusedDemo || destructionPlayground;
#if USE_PHYSICS_3D
		mData->mMelee = nullptr;
		for (const auto& object : manager.getCurrentScene().getObjects()) {
			if (auto melee = object->getComponent<IKIGAI::ECS::MeleeComponent>(); melee && object->getIsActive()) {
				mData->mMelee = melee;
				focusGame = true;
				const auto* screen = ImGui::GetMainViewport();
				ImGui::SetWindowPos("Camera Tools###json-view/camera_tools", { screen->Pos.x + screen->Size.x - 378.f, screen->WorkPos.y + 12.f });
				break;
			}
		}
#endif
		mData->mWorkspaceVisible = path != "scenes/gui-widgets.json" && !layeredPlayground && !focusGame;
		if (focusGame) {
			ImGui::SetWindowCollapsed("Camera Tools###json-view/camera_tools", true);
		}
		if (city || vfxDemo || flexDemo) {
			const auto* screen = ImGui::GetMainViewport();
			ImGui::SetWindowPos(
				"Camera Tools###json-view/camera_tools", { screen->Pos.x + 15, screen->Pos.y + screen->Size.y - 2.f * ImGui::GetFrameHeight() });
		}
		if (!mData->mWorkspaceVisible) {
			mData->mSceneTransform.enabled = false;
		}
	}
	if (GlobalState.mSelectObject && !GlobalState.mSelectObject->isAlive()) {
		GlobalState.mSelectObject.reset();
	}
	PREFABS::CompletePending();
	if (!frame.viewportMode && path == std::string_view(DirectionalSpinePath).substr(1) && manager.hasCurrentScene()
		&& mData->mSpineShowcase.clean()) {
		mData->mSpineShowcase.draw(manager.getCurrentScene(), false);
		return frameResult;
	}
	if (!mData->mSceneTransform.active() && !mData->mSurfaceBrushes.isPainting() && ImGui::IsKeyPressed(ImGuiKey_Z, false) && ImGui::GetIO().KeyCtrl
		&& !ImGui::GetIO().KeyShift) {
		PREFABS::Try([] { GlobalState.mCommandHistory.undo(); });
	}
	if (!mData->mSceneTransform.active() && !mData->mSurfaceBrushes.isPainting()
		&& ((ImGui::IsKeyPressed(ImGuiKey_Y, false) && ImGui::GetIO().KeyCtrl)
			|| (ImGui::IsKeyPressed(ImGuiKey_Z, false) && ImGui::GetIO().KeyCtrl && ImGui::GetIO().KeyShift))) {
		PREFABS::Try([] { GlobalState.mCommandHistory.redo(); });
	}

	mData->mMenu->draw();
	if (ImGui::BeginMainMenuBar()) {
		if (manager.hasCurrentScene() && ImGui::BeginMenu("Cheats")) {
			mData->mSpineInspector.menu();
			if (weatheredCar && ImGui::BeginMenu("Car layers")) {
				DrawCarLayerCheats(manager.getCurrentScene());
				ImGui::EndMenu();
			}
#if USE_PHYSICS_3D
#if USE_AI
			for (const auto& object : manager.getCurrentScene().getObjects()) {
				auto player = object->getComponent<IKIGAI::ECS::ArenaCombatComponent>();
				if (player && !player->guard() && object->getIsActive()) {
					ImGui::MenuItem("Disable guard attacks", "F7", &player->pacifist);
					break;
				}
			}
#endif
			if (vehicleDemo && ImGui::BeginMenu("Track")) {
				auto& scene = manager.getCurrentScene();
				for (auto& driver : scene.getWorld().getComponentManager()->getComponentsArray<IKIGAI::ECS::VehicleComponent>()) {
					if (scene.getObjectIndex(driver.obj.get())) {
						drawCircuitChoices(driver);
					}
				}
				ImGui::EndMenu();
			}
#endif
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("Window")) {
			if (ImGui::MenuItem("Editor Viewport", "F10", frame.viewportMode)) {
				frameResult.toggleMode = true;
			}
			if (ImGui::MenuItem("Reset editor layout", nullptr, false, frame.viewportMode)) {
				mData->mResetLayout = true;
			}
			ImGui::Separator();
			ImGui::MenuItem("Scene Editing", nullptr, &mData->mSceneTransform.enabled);
			ImGui::MenuItem("Object Markers", nullptr, &mData->mSceneTransform.showMarkers);
			ImGui::MenuItem("Editor Panels", nullptr, &mData->mWorkspaceVisible);
			ImGui::MenuItem("Audio mixer", nullptr, &mData->mAudioMixer.open);
			ImGui::MenuItem("Tile painter", nullptr, &mData->mTilePainter.open);
			bool profilerOpen = mData->mProfiler.isOpen();
			if (ImGui::MenuItem("Profiler", nullptr, &profilerOpen)) {
				mData->mProfiler.setOpen(profilerOpen);
			}
			bool surfaceOpen = mData->mSurfaceBrushes.isOpen();
			if (ImGui::MenuItem("Surface Brushes", nullptr, &surfaceOpen)) {
				mData->mSurfaceBrushes.setOpen(surfaceOpen);
			}
#if USE_PHYSICS_3D
			ImGui::MenuItem("Vehicle workshop", nullptr, &mData->mVehicleOpen);
#endif
			ImGui::MenuItem("Water and Wind", nullptr, &mData->mWaterOpen);
			bool environmentOpen = mData->mEnvironment.isOpen();
			if (ImGui::MenuItem("Environment", nullptr, &environmentOpen)) {
				mData->mEnvironment.setOpen(environmentOpen);
			}
#if USE_JSON_VIEWS && !defined(OCULUS)
			if (ImGui::MenuItem("Render Pipeline") && mData->mViewHost && !mData->mViewHost->open("/ui/windows/render-pipeline.json")) {
				LOG_ERROR << "Cannot open render pipeline JSON view";
			}
#endif
			ImGui::EndMenu();
		}
		ImGui::Separator();
#if USE_PHYSICS_3D
		if (mData->mMelee && ImGui::MenuItem("Combat  [F4]", nullptr, mData->mMelee->settingsOpen)) {
			mData->mMelee->settingsOpen = !mData->mMelee->settingsOpen;
		}
#endif
		const auto fps = ImGui::GetIO().Framerate;
		ImGui::Text("%.1f FPS | %.1f ms", fps, fps > 0 ? 1000.0f / fps : 0.0f);
		ImGui::EndMainMenuBar();
	}
	drawToolbar(frame.viewportMode, frameResult);
	mData->mAudioMixer.draw();
	if (manager.hasCurrentScene()) {
		mData->mTilePainter.draw(manager.getCurrentScene());
	}
	mData->mDockspaceId = frame.viewportMode ? ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode) : 0;
	if (mData->mDockspaceId != 0 && (mData->mWorkspaceVisible || mData->mResetLayout) && (!mData->mLayoutInitialized || mData->mResetLayout)) {
		auto* dockNode = ImGui::DockBuilderGetNode(mData->mDockspaceId);
		if (mData->mResetLayout || (dockNode && !dockNode->IsSplitNode() && dockNode->Windows.Size <= 1)) {
			ApplyDefaultEditorLayout(mData->mDockspaceId, ImGui::GetMainViewport()->WorkSize);
		}
		mData->mLayoutInitialized = true;
		mData->mResetLayout = false;
	}
	drawGameViewport(frame, frameResult);
	if (manager.hasCurrentScene()) {
		DrawArenaPrompt(manager.getCurrentScene());
#if USE_PHYSICS_3D
		if (mData->mMelee) {
			DrawMeleeSettings(*mData->mMelee);
		}
#endif
		if (mData->mWorkspaceVisible || cloth2D) {
			DrawPhysicsDebug(manager.getCurrentScene(), cloth2D);
		}
	}
#if USE_PHYSICS_3D
	if (mData->mVehicleOpen && manager.hasCurrentScene()) {
		drawVehicleWorkshop(manager.getCurrentScene(), mData->mVehicleOpen);
	}
#endif
	if (mData->mWaterOpen && manager.hasCurrentScene()) {
		drawWaterWindow(manager.getCurrentScene(), mData->mWaterOpen);
	}
	if (mData->mWorkspaceVisible || weatherDemo) {
		mData->mEnvironment.draw();
	}
	if (mData->mWorkspaceVisible) {
		mData->mProfiler.draw();
		mData->mSurfaceBrushes.draw();
		for (auto& win : mData->mWindows) {
			win->draw();
		}
		drawGuiAnimationGraphEditor();
	}
	else {
		mData->mTimelineAnimation->stopPreview();
	}
	if (manager.hasCurrentScene()) {
		if ((!navigationDemo && !rocketLander && !facialPlayground && !destructionPlayground && !weatheredCar && !vfxDemo && !flexDemo)
			|| mData->mWorkspaceVisible || mData->mSceneTransform.enabled) {
			SceneTransformTool::Viewport viewport { { GlobalState.mViewportOrigin.x, GlobalState.mViewportOrigin.y },
				{ GlobalState.mViewportExtent.x, GlobalState.mViewportExtent.y }, GlobalState.mViewportPixels, GlobalState.mViewportHovered,
				GlobalState.mViewportPlatform };
			if (!frame.viewportMode || (viewport.size.x > 0 && viewport.size.y > 0)) {
				mData->mSceneTransform.draw(manager.getCurrentScene(), destructionPlayground, frame.viewportMode ? &viewport : nullptr);
			}
		}
#if USE_PHYSICS_3D
		if (city) {
			const auto* screen = ImGui::GetMainViewport();
			mData->mDestructionCity.draw(manager.getCurrentScene(),
				frame.viewportMode ? GlobalState.mViewportOrigin : MATH::Vector2f { screen->Pos.x, screen->Pos.y },
				frame.viewportMode ? GlobalState.mViewportExtent : MATH::Vector2f { screen->Size.x, screen->Size.y },
				!mData->mSceneTransform.capturesMouse() && (frame.viewportMode ? GlobalState.mViewportHovered : !ImGui::GetIO().WantCaptureMouse));
		}
		else if (destructionPlayground) {
			DrawDestructionPlayground(manager.getCurrentScene(), !mData->mSceneTransform.capturesMouse());
		}
#endif
		if (layeredPlayground) {
			DrawLayeredMaterialPlayground(manager.getCurrentScene());
		}
		if (facialPlayground) {
			drawFacialExpressions(manager.getCurrentScene(), mData->mFaceControls);
		}
		if (screenProbeRoom) {
			mData->mScreenProbeRoom.draw(manager.getCurrentScene());
		}
		if (virtualGeometryGallery) {
			DrawVirtualGeometryGallery(manager.getCurrentScene());
		}
		if (furRabbit) {
			DrawFurRabbit(manager.getCurrentScene());
		}
		if (cloth2D || cloth3D) {
			DrawClothWind(manager.getCurrentScene(), cloth2D);
		}
		if (softBody) {
			DrawSoftBodyDemo();
		}
		if (particleEvents) {
			DrawParticleEvents(manager.getCurrentScene());
		}
		if (directionalSprite) {
			DrawDirectionalSprite(manager.getCurrentScene());
		}
		const bool showcase = path == std::string_view(DirectionalSpinePath).substr(1);
		if (layeredSpine && (!showcase || !mData->mSpineShowcase.draw(manager.getCurrentScene(), mData->mSpineInspector.open))) {
			mData->mLayeredSpine.draw(manager.getCurrentScene(), directionalRig, showcase && mData->mSpineInspector.open,
				showcase ? mData->mSpineShowcase.studioActor() : "Actor");
		}
		mData->mSpineInspector.draw(manager.getCurrentScene());
	}
	GlobalState.mSceneEditing = mData->mSceneTransform.capturesMouse();

	if (!GlobalState.mResPath.empty()) {
		switch (GlobalState.mResType) {
		case File::FileType::MATERIAL: {
			auto res = UTILS::FromJson<RENDER::MaterialResource>(GlobalState.mResPath);
			if (res.isErr()) {
				LOG_ERROR << "Cant open: " << GlobalState.mResType;
				break;
			}
			auto data = res.unwrap();
			mData->mResWindows.push_back(std::make_unique<ResourceEditorWindow<RENDER::MaterialResource>>(GlobalState.mResPath, data));
			break;
		}
		case File::FileType::TEXTURE_RES: {
			auto res = UTILS::FromJson<RENDER::TextureResource>(GlobalState.mResPath);
			if (res.isErr()) {
				LOG_ERROR << "Cant open: " << GlobalState.mResType;
				break;
			}
			auto data = res.unwrap();
			mData->mResWindows.push_back(std::make_unique<ResourceEditorWindow<RENDER::TextureResource>>(GlobalState.mResPath, data));
			break;
		}
		case File::FileType::SHADER_RES: {
			auto res = UTILS::FromJson<RENDER::ShaderResource>(GlobalState.mResPath);
			if (res.isErr()) {
				LOG_ERROR << "Cant open: " << GlobalState.mResType;
				break;
			}
			auto data = res.unwrap();
			mData->mResWindows.push_back(std::make_unique<ResourceEditorWindow<RENDER::ShaderResource>>(GlobalState.mResPath, data));
			break;
		}
		case File::FileType::AUDIO_RES: {
			auto res = UTILS::FromJson<AUDIO::SoundConfig>(GlobalState.mResPath);
			if (res.isErr()) {
				LOG_ERROR << "Cant open: " << GlobalState.mResType;
				break;
			}
			auto data = res.unwrap();
			mData->mResWindows.push_back(std::make_unique<ResourceEditorWindow<AUDIO::SoundConfig>>(GlobalState.mResPath, data));
			break;
		}
		case File::FileType::MODEL_RES: {
			auto res = UTILS::FromJson<RENDER::ModelResource>(GlobalState.mResPath);
			if (res.isErr()) {
				LOG_ERROR << "Cant open: " << GlobalState.mResType;
				break;
			}
			auto data = res.unwrap();
			mData->mResWindows.push_back(std::make_unique<ResourceEditorWindow<RENDER::ModelResource>>(GlobalState.mResPath, data));
			break;
		}
		case File::FileType::INPUT_RES: {
			auto res = UTILS::FromJson<INPUT_SYSTEM::InputConfig>(GlobalState.mResPath);
			if (res.isErr()) {
				LOG_ERROR << "Cant open: " << GlobalState.mResType;
				break;
			}
			auto data = res.unwrap();
			mData->mResWindows.push_back(std::make_unique<ResourceEditorWindow<INPUT_SYSTEM::InputConfig>>(GlobalState.mResPath, data));
			break;
		}
		case File::FileType::TRACK_ANIM: {
			if (mData->mTimelineAnimation) {
				mData->mTimelineAnimation->openResource(GlobalState.mResPath);
				mData->mTimelineAnimation->setOpen(true);
			}
			break;
		}
		case File::FileType::STATE_GRAPH: {
#if USE_JSON_VIEWS && !defined(OCULUS)
			if (mData->mSkeletalAnimation && mData->mViewHost) {
				mData->mSkeletalAnimation->openResource(GlobalState.mResPath);
				if (!mData->mViewHost->open("/ui/windows/skeletal-animation.json")) {
					LOG_ERROR << "Cannot open skeletal animation JSON view";
				}
			}
#endif
			break;
		}
		case File::FileType::SPINE_GRAPH: {
#if USE_JSON_VIEWS && !defined(OCULUS)
			if (mData->mSpineAnimation && mData->mViewHost) {
				mData->mSpineAnimation->openResource(GlobalState.mResPath);
				if (!mData->mViewHost->open("/ui/windows/spine-animation.json")) {
					LOG_ERROR << "Cannot open Spine animation JSON view";
				}
			}
#endif
			break;
		}
		case File::FileType::RENDER_PIPELINE: {
#if USE_JSON_VIEWS && !defined(OCULUS)
			if (mData->mRenderPipelineEditor && mData->mViewHost) {
				mData->mRenderPipelineEditor->openResource(GlobalState.mResPath);
				if (!mData->mViewHost->open("/ui/windows/render-pipeline.json")) {
					LOG_ERROR << "Cannot open render pipeline JSON view";
				}
			}
#endif
			break;
		}
		default:;
		}
		GlobalState.mResPath = "";
	}
	std::erase_if(mData->mResWindows, [](auto& win) { return !win->isOpen(); });
	for (auto& win : mData->mResWindows) {
		win->draw();
	}

	drawPopup();
	return frameResult;
}

imgui_addons::ImGuiFileBrowser file_dialog;

void EditorRender::drawPopup() {
	// TODO: move to init
	// file_dialog.current_path = Config::ROOT + Config::ASSETS_PATH;

	bool open = true;
	if (GlobalState.mPopupStates.contains("create_new_scene") && GlobalState.mPopupStates["create_new_scene"]) {
		ImGui::OpenPopup("create_new_scene");
		GlobalState.mPopupStates["create_new_scene"] = false;
	}
	if (ImGui::BeginPopupModal("create_new_scene", &open)) {
		ImGui::TextWrapped("Write name for scene");
		static std::string name;
		if (ImGui::InputText("Scene name", &name)) { }

		if (ImGui::Button("OK", ImVec2(120, 0))) {
			RESOURCES::ServiceManager::Get<SCENE_SYSTEM::SceneManager>().loadEmptyScene();
			RESOURCES::ServiceManager::Get<SCENE_SYSTEM::SceneManager>().setCurrentSceneSourcePath(name);
			name = "";
			ImGui::CloseCurrentPopup();
		}
		ImGui::SetItemDefaultFocus();
		ImGui::SameLine();
		if (ImGui::Button("Cancel", ImVec2(120, 0))) {
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}

	if (GlobalState.mPopupStates.contains("create_new_material") && GlobalState.mPopupStates["create_new_material"]) {
		ImGui::OpenPopup("create_new_material");
		GlobalState.mPopupStates["create_new_material"] = false;
	}
	if (ImGui::BeginPopupModal("create_new_material", &open)) {
		ImGui::TextWrapped("Write name for material");
		static std::string name;
		if (ImGui::InputText("Material name", &name, ImGuiInputTextFlags_EnterReturnsTrue)) {
			auto path = Config::ROOT + Config::USER_ASSETS_PATH + "Materials/" + name + ".mat";
			std::ofstream outfile(path);
			const static std::string materialConf = R"(
{
	"shaderFragment": "Shaders/gl/deferredGBuffer.fs.glsl",
	"shaderVertex": "Shaders/gl/deferredGBuffer.vs.glsl",
	"blendable": false,
	"backfaceCulling": true,
	"frontfaceCulling": false,
	"depthTest": true,
	"depthWriting": true,
	"colorWriting": true,
	"gpuInstances": 1,
	"isDeferred": true,
	"uniforms": {
		"u_AlbedoMap": "textures\\brick_albedo.jpg",
		"u_NormalMap": "textures\\brick_normal.jpg",
		"u_TextureTiling": [ 1.0, 1.0 ],
		"u_TextureOffset": [ 0.0, 0.0 ],
		"u_Albedo": [ 1.0, 0.0, 0.0, 1.0 ],
		"u_Specular": [ 1.0, 1.0, 1.0 ],
		"u_Shininess": 100.0,
		"u_HeightScale": 0.0,
		"u_EnableNormalMapping": true
	}
}
)";
			outfile << materialConf << std::endl;
			outfile.close();
		}

		if (ImGui::Button("OK", ImVec2(120, 0))) {
			RESOURCES::ServiceManager::Get<SCENE_SYSTEM::SceneManager>().loadEmptyScene();
			RESOURCES::ServiceManager::Get<SCENE_SYSTEM::SceneManager>().setCurrentSceneSourcePath(name);
			name = "";
			ImGui::CloseCurrentPopup();
		}
		ImGui::SetItemDefaultFocus();
		ImGui::SameLine();
		if (ImGui::Button("Cancel", ImVec2(120, 0))) {
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}

	if (GlobalState.mPopupStates.contains("file_chooser") && GlobalState.mPopupStates["file_chooser"]) {
		ImGui::OpenPopup("Open File");
		GlobalState.mPopupStates["file_chooser"] = false;
	}
	if (GlobalState.mFileFormatsCb
		&& file_dialog.showFileDialog(
			"Open File", imgui_addons::ImGuiFileBrowser::DialogMode::OPEN, ImVec2(700, 310), GlobalState.mFileFormatsCb())) {
		GlobalState.mFileChooserCb(file_dialog.selected_path);
		std::cout << file_dialog.selected_fn << std::endl; // The name of the selected file or directory in case of Select Directory dialog mode
		std::cout << file_dialog.selected_path << std::endl; // The absolute path to the selected file
		GlobalState.mFileFormatsCb = nullptr;
		GlobalState.mFileChooserCb = nullptr;
	}
}
#endif
