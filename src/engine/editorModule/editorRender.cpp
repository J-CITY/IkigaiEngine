#define IMGUI_DEFINE_MATH_OPERATORS
#include "editorRender.h"
#if USE_EDITOR_MCP
#include "mcp/editorMcpHost.h"
#include "networkModule/networkRuntime.h"
#endif
#include "coreModule/ecs/components/environmentComponent.h"
#include "coreModule/ecs/components/waterComponent.h"
#include "coreModule/ecs/systems/environmentSystem.h"
#include "environmentWindow.h"
#include "lightingBakeWindow.h"
#include "lightingBakeViewport.h"
#include "prefabEditor.h"
#include "prefabOverrides.h"
#include "resourceModule/jsonLoader.h"
#include "surfaceBrushWindow.h"

#include "materialEditor.h"
#include "particleEditor.h"
#include "pcgEditor.h"
#include "prefabSourceEditor.h"
#include "resourceEditorWindow.h"
#include "scriptEditor.h"
#include "shaderEditor.h"
#include "shaderGraphEditor.h"
#include "timelineAnimationWindow.h"
#if USE_AI
#include "behaviorTreeEditor.h"
#endif
#if USE_JSON_VIEWS && !defined(OCULUS)
#include "buildManagerWindow.h"
#include "imguiViewsModule/viewHost.h"
#include "renderDiagnostics.h"
#include "renderPipelineEditor.h"
#include "skeletalAnimationEditor.h"
#include "spineAnimationEditor.h"
#if USE_IKIGAI_SCRIPT
#include "scriptInspector.h"
#include "scriptModule/visualScriptDebug.h"
#include "visualScriptEditor.h"
#endif
#endif

#include "utilsModule/log/loggerDefine.h"
#ifdef USE_EDITOR
#include "IconsFontAwesome5.h"
#include "audioMixerWindow.h"
#include "cameraControlWindow.h"
#include "componentInspectorWindow.h"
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
#include <magic_enum.hpp>
#include <numbers>
#endif
#include "cheatModule/cheatRender.h"
#include "profillerWindow.h"
#include "renderModule/backends/imgui/imguiTheme.h"
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/backends/interface/resourceStruct.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "renderingDemos.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/serviceManager.h"
#include "sceneEdits.h"
#include "sceneModule/sceneManager.h"
#include "sceneTransformTool.h"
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
void drawCircuitSurface(IKIGAI::SCENE_SYSTEM::Scene& scene, IKIGAI::ECS::VehicleComponent& driver) {
	using namespace IKIGAI;
	using PHYSICS::RoadSurface;
	auto circuit = driver.activeCircuit();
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
		{ "Riviera Rush / downhill", DriveLayout::Rear, TireStyle::Performance, SuspensionStyle::Sport, 2300, .58f, .11f, 1, 1, {}, downhillDrift,
		{ 12, 1 }, { 10, .88f } },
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
void drawVehicleWorkshop(IKIGAI::SCENE_SYSTEM::Scene& scene, bool& open, [[maybe_unused]] IKIGAI::CHEATS::CheatRender* cheats) {
	using namespace IKIGAI;
	using namespace PHYSICS;
	ImGui::SetNextWindowSize({ 425, 600 }, ImGuiCond_FirstUseEver);
	if (ImGui::Begin("Vehicle workshop", &open)) {
#if USE_CHEATS
		if (cheats) {
			cheats->drawCategory("Track");
		}
#endif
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
#if USE_EDITOR_MCP
	EditorMcpHost mMcp { IKIGAI::RESOURCES::ServiceManager::Get<IKIGAI::NETWORK::NetworkRuntime>(), PREFABS::Manager(), GlobalState.mCommandHistory };

	void drawMcpProfile() {
		using Profile = EditorMcpHost::Profile;
		struct Option {
			Profile profile;
			const char* label;
			const char* summary;
		};
		static constexpr Option options[] {
			{ Profile::ReadOnly, "Read Only", "Inspect the scene and selection" },
			{ Profile::EditScene, "Edit Scene", "Edit point lights and undo MCP edits" },
			{ Profile::Extended, "Extended", "Create and delete objects, inspect logs and frames" },
		};
		const auto profile = mMcp.profile();
		const char* label = "Custom";
		for (const auto& option : options) {
			if (profile == option.profile) {
				label = option.label;
			}
		}
		if (mMcp.configured() || mMcp.running()) {
			ImGui::TextUnformatted(mMcp.configured() && !mMcp.running() ? "From file" : label);
			ImGui::SetItemTooltip("%s", mMcp.configured() ? "Access is managed by IKIGAI_EDITOR_MCP_CONFIG." : "Stop MCP to change access.");
			return;
		}

		ImGui::SetNextItemWidth(ImGui::CalcTextSize("Edit Scene").x + ImGui::GetFrameHeight() + 2.f * ImGui::GetStyle().FramePadding.x);
		if (!ImGui::BeginCombo("##mcp_profile", label)) {
			ImGui::SetItemTooltip("Choose access for the next MCP session");
			return;
		}
		for (const auto& option : options) {
			const bool selected = profile == option.profile;
			if (ImGui::MenuItem(option.label, option.summary, selected)) {
				mMcp.selectProfile(option.profile);
			}
			if (selected) {
				ImGui::SetItemDefaultFocus();
			}
		}
		ImGui::EndCombo();
	}

	void drawMcpControls() {
		constexpr auto popup = "MCP server details";
		const auto& status = mMcp.status();
		if (mMcp.stopping()) {
			ImGui::TextDisabled("Stopping MCP...");
			return;
		}
		if (mMcp.running()) {
			if (ImGui::SmallButton(ICON_FA_STOP " Stop MCP###mcp_toggle")) {
				mMcp.stop();
				return;
			}
			ImGui::SetItemTooltip("Stop MCP (%zu tools)\n%s", status.toolCount, status.url.c_str());
			ImGui::SameLine(0.f, 2.f);
			if (ImGui::SmallButton("...##mcp_details")) {
				ImGui::OpenPopup(popup);
			}
			ImGui::SetItemTooltip("MCP connection details");
		}
		else {
			if (ImGui::SmallButton(ICON_FA_PLAY " Start MCP###mcp_toggle")) {
				mMcp.start();
				if (!status.error.empty()) {
					ImGui::OpenPopup(popup);
				}
			}
			ImGui::SetItemTooltip("%s", status.error.empty() ? "Start the local MCP server" : status.error.c_str());
		}
		drawMcpProfile();
		if (ImGui::BeginPopup(popup)) {
			if (mMcp.running()) {
				ImGui::Text("MCP running (%s, %zu tools)", status.access.c_str(), status.toolCount);
				ImGui::TextUnformatted(status.url.c_str());
				if (ImGui::MenuItem("Copy URL")) {
					ImGui::SetClipboardText(status.url.c_str());
				}
				if (!status.sessionToken.empty()) {
					if (ImGui::MenuItem("Copy session token")) {
						ImGui::SetClipboardText(status.sessionToken.c_str());
					}
					ImGui::SetItemTooltip("Copies a secret to the clipboard. Valid until MCP stops.");
				}
				else {
					ImGui::TextDisabled("Token from %s", status.tokenEnv.c_str());
				}
			}
			else {
				ImGui::TextUnformatted("MCP stopped");
				ImGui::TextUnformatted(status.error.c_str());
			}
			ImGui::EndPopup();
		}
	}
#endif
	void pumpEditorRequests() {
#if USE_EDITOR_MCP
		if (!mMcp.running()) {
			return;
		}
		const auto& history = GlobalState.mCommandHistory;
		const bool transient = mSceneTransform.active() || mSurfaceBrushes.isPainting() || mTimelineAnimation.isPreviewing()
			|| ImGui::IsAnyItemActive() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)
			|| mMenu->hasPendingAction() || static_cast<bool>(PREFABS::pending) || mPlayRequested
			|| (PREFABS::Manager().isAuthoring() && !canStartPlay());
		mMcp.pump({ GlobalState.mSelection, history.revision(), history.dirty(), transient });
#endif
	}
	std::unique_ptr<MenuBar> mMenu;
	ProfillerWindow mProfiler;
	SurfaceBrushWindow mSurfaceBrushes;
	EnvironmentWindow mEnvironment;
	LightingBakeWindow mLightingBake {};
	SceneTransformTool mSceneTransform;
#if USE_PHYSICS_3D
	DestructionCity mDestructionCity;
#endif
	ScreenProbeRoomControls mScreenProbeRoom;
	LayeredSpineControls mLayeredSpine;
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
	bool mPlayRequested = false;
	bool mStopRequested = false;
	std::string mPlayError;
	bool mLayoutInitialized = false;
	bool mResetLayout = false;
	ImGuiID mDockspaceId = 0;
	MaterialEditor mMaterial {};
	ShaderEditor mShaders { mMaterial };
	ShaderGraphEditor mShaderGraph {};
	ParticleEditor mParticles {};
	TimelineAnimationWindow mTimelineAnimation {};
	PrefabSourceEditor mPrefabSource {};
	ScriptEditor mScripts {};
#if USE_AI
	BehaviorTreeEditor mBehaviorTree {};
#endif
#if USE_JSON_VIEWS && !defined(OCULUS)
	BuildManagerWindow mBuildManager {};
	PcgEditor mPcg {};
#if USE_IKIGAI_SCRIPT
	VisualScriptEditor mVisualScript {};
#endif
	RenderDiagnostics mRenderDiagnostics {};
	std::shared_ptr<SkeletalAnimationEditor> mSkeletalAnimation;
	std::shared_ptr<SpineAnimationEditor> mSpineAnimation;
	std::shared_ptr<RenderPipelineEditor> mRenderPipelineEditor;
	UI::ViewHost* mViewHost = nullptr;
#endif

	bool graphBusy(bool includeDirty = false) const {
#if USE_JSON_VIEWS && !defined(OCULUS)
		auto blocked = [includeDirty](const auto& graph) { return graph && (graph->busy() || (includeDirty && graph->document().dirty())); };
		return blocked(mSkeletalAnimation) || blocked(mSpineAnimation) || blocked(mRenderPipelineEditor) || mPcg.busy()
			|| (includeDirty && mPcg.document().dirty());
#else
		(void)includeDirty;
		return false;
#endif
	}
	bool sourceEditorsBusy(bool includeDirty = false) const {
		const auto blocked = [includeDirty](const auto& editor) { return editor.busy() || (includeDirty && editor.document().dirty()); };
#if USE_AI
		if (blocked(mBehaviorTree)) {
			return true;
		}
#endif
#if USE_JSON_VIEWS && USE_IKIGAI_SCRIPT && !defined(OCULUS)
		if (blocked(mVisualScript)) {
			return true;
		}
#endif
		return blocked(mPrefabSource) || blocked(mScripts) || mShaders.documents.busy() || (includeDirty && mShaders.documents.dirty());
	}
	bool canStartPlay() const {
		const auto& manager = PREFABS::Manager();
		return manager.isAuthoring() && manager.hasCurrentScene() && !manager.isEditingLocked() && !graphBusy() && !sourceEditorsBusy()
			&& !mScripts.debugging() && !mTimelineAnimation.busy() && !mMaterial.busy() && !mParticles.busy() && !mShaderGraph.busy()
			&& !mSceneTransform.active() && !mSurfaceBrushes.isPainting()
			&& !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
	}
	TreeWindow mHierarchy;
	ComponentInspectorWindow mInspector;
	FileBrowserWindow mAssets { "/" };
	std::list<std::unique_ptr<EditorWindow>> mWindows;
	std::list<std::unique_ptr<EditorWindow>> mResWindows;

	Internal()
		: mMenu(std::make_unique<MenuBar>())
		, mSurfaceBrushes(*mMenu) {
		mProfiler.setOpen(false);
		mEnvironment.openLightingBake = [this] { mLightingBake.setOpen(true); };

		mWindows.push_back(std::make_unique<CameraControlWindow>());
		mWindows.push_back(std::make_unique<StatWindow>());
		mMenu->showParticles = [this] { mParticles.show(); };
		mMaterial.openShader = [this](std::string path) { mShaders.open(std::move(path)); };
		mShaders.inspect = [this](const std::string& path) {
			auto res = UTILS::FromJson<RENDER::ShaderResource>(path);
			if (res.isErr()) {
				LOG_ERROR << "Cannot inspect " << path << ": " << res.unwrapErr().text;
				return;
			}
			auto data = res.unwrap();
			mResWindows.push_back(std::make_unique<ResourceEditorWindow<RENDER::ShaderResource>>(path, data));
		};
		mAssets.createShaderGraph = [this](std::string path) { mShaderGraph.newGraph(std::move(path)); };
#if USE_JSON_VIEWS && !defined(OCULUS)
		mAssets.createPcgGraph = [this](std::string path) { mPcg.newGraph(std::move(path)); };
#if USE_IKIGAI_SCRIPT
		mAssets.createVisualScript = [this](std::string path) { mVisualScript.newGraph(std::move(path)); };
		mVisualScript.setAttachHandler([](const std::string& path) {
			auto& manager = PREFABS::Manager();
			const auto object = GlobalState.mSelectObject;
			if (!manager.isAuthoring() || manager.isEditingLocked() || !manager.hasCurrentScene() || !object || GlobalState.mSelection.size() > 1
				|| manager.getCurrentScene().findObjectByID(object->getID()) != object) {
				throw std::runtime_error("Select a single object in the editable scene.");
			}
			AssignIkigaiScript(*object, path);
		});
#endif
		mAssets.inspectImport = [this](std::string path) { mBuildManager.inspectAsset(std::move(path)); };
#endif
		mMenu->beforeSceneWrite = [this] {
			mSceneTransform.cancelComponentGesture();
			mTimelineAnimation.stopPreview();
		};
		mWindows.push_back(std::make_unique<TextureWatcherWindow>());

		// RENDER::ShaderResource res;
		// mWindows.push_back(std::make_unique<ResourceEditorWindow<RENDER::ShaderResource>>(res));
	}
};

void EditorRender::beginShutdown() noexcept {
	mData->mLightingBake.shutdown();
#if USE_EDITOR_MCP
	mData->mMcp.stop();
#endif
}

EditorRender::~EditorRender() {
	beginShutdown();
	PREFABS::SetTimelinePreviewCallbacks({}, {});
	if (IKIGAI::RESOURCES::ServiceManager::Check<IKIGAI::INPUT_SYSTEM::InputManager>()) {
		auto& input = IKIGAI::RESOURCES::ServiceManager::Get<IKIGAI::INPUT_SYSTEM::InputManager>();
		input.setUiCaptureProvider(nullptr);
		input.setMousePositionTransform({});
		input.clearGameViewport();
	}
}
namespace {
constexpr auto HierarchyPath = "/ui/windows/scene-hierarchy.json";
constexpr auto InspectorPath = "/ui/windows/component-inspector.json";
constexpr auto BrowserPath = "/ui/windows/asset-browser.json";
constexpr auto PlayControlsPath = "/ui/windows/play-controls.json";
}
void EditorRender::registerViews(UI::ViewHost& host) {
#if USE_JSON_VIEWS && !defined(OCULUS)
	mData->mViewHost = &host;
	mData->mMaterial.registerView(host);
	mData->mShaderGraph.registerView(host);
	mData->mPcg.registerView(host);
#if USE_IKIGAI_SCRIPT
	mData->mVisualScript.registerView(host);
#else
	host.excludeView("/ui/windows/visual-script-editor.json");
#endif
	mData->mBuildManager.registerView(host);
	mData->mParticles.registerView(host);
	mData->mSceneTransform.registerView(host);
	mData->mTimelineAnimation.registerView(host);
	mData->mPrefabSource.registerView(host);
#if USE_AI
	mData->mBehaviorTree.registerView(host);
#else
	host.excludeView("/ui/windows/behavior-tree-editor.json");
#endif
	mData->mRenderDiagnostics.registerViews(host);
	host.manageInlineView(PlayControlsPath);
	auto play = std::make_shared<UI::Controller>();
	host.store.scriptHosts["play_controls"] = UI::ViewScope::Editor;
	host.store.factories["play_controls"] = [play] { return play; };
	play->properties["play.editing"] = { UI::ValueType::Boolean, [] { return !PREFABS::Manager().isPlaying(); }, {}, {} };
	play->properties["play.canStart"] = { UI::ValueType::Boolean, [this] { return mData->canStartPlay(); }, {}, {} };
	play->properties["play.running"] = { UI::ValueType::Boolean, [] { return PREFABS::Manager().isPlaying(); }, {}, {} };
	play->properties["play.canPause"] = { UI::ValueType::Boolean,
		[] {
			const auto& manager = PREFABS::Manager();
			return manager.isPlaying() && !manager.isPlayPaused() && !manager.isEditingLocked();
		},
		{}, {} };
	play->properties["play.canResume"] = { UI::ValueType::Boolean,
		[] {
			const auto& manager = PREFABS::Manager();
			return manager.isPlayPaused() && !manager.isEditingLocked();
		},
		{}, {} };
	play->properties["play.canStop"] = { UI::ValueType::Boolean,
		[] {
			const auto& manager = PREFABS::Manager();
			return !manager.isEditingLocked() || manager.getTransitionState() == SCENE_SYSTEM::SceneTransitionState::Failed;
		},
		{}, {} };
	play->commands["play.start"] = { {}, [this](const UI::Json&) { mData->mPlayRequested = true; } };
	play->commands["play.stop"] = { {}, [this](const UI::Json&) { mData->mStopRequested = true; } };
	play->commands["play.pause"] = { {}, [](const UI::Json&) { PREFABS::Manager().setPlayPaused(true); } };
	play->commands["play.resume"] = { {}, [this](const UI::Json&) {
										 mData->mScripts.clearSceneBreakpoint();
#if USE_IKIGAI_SCRIPT
										 SCRIPTING::VISUAL_DEBUG::resume();
#endif
										 PREFABS::Manager().setPlayPaused(false);
									 } };
	play->commands["play.step"] = { {}, [this](const UI::Json&) {
									   mData->mScripts.clearSceneBreakpoint();
#if USE_IKIGAI_SCRIPT
									   SCRIPTING::VISUAL_DEBUG::resume();
#endif
									   PREFABS::Manager().requestPlayStep();
								   } };
	// Keep the filter and selection in the panel across JSON reloads.
	auto panel = [&host](const char* path, const char* id, auto& window, std::string& query) {
		host.manageWindow(path);
		auto controller = std::make_shared<UI::Controller>();
		controller->properties["filter"]
			= { UI::ValueType::String, [&query] { return query; }, [&query](const UI::Json& value) { query = value.get<std::string>(); }, {} };
		host.store.factories[id] = [controller] { return controller; };
		host.registerWidget(std::string(id) + ".contents", [&window](const UI::Node&, UI::Controller&) { window.drawContents(); });
		return controller;
	};
	auto hierarchy = panel(HierarchyPath, "scene_hierarchy", mData->mHierarchy, mData->mHierarchy.query);
	hierarchy->commands["create"] = { {}, [this](const UI::Json&) { mData->mHierarchy.createRoot(); } };
	panel(InspectorPath, "component_inspector", mData->mInspector, mData->mInspector.filter);
	auto browser = panel(BrowserPath, "asset_browser", mData->mAssets, mData->mAssets.searchInFolder);
	browser->commands["refresh"] = { {}, [this](const UI::Json&) { mData->mAssets.refresh(); } };
	mData->mSkeletalAnimation = std::make_shared<SkeletalAnimationEditor>();
	mData->mRenderPipelineEditor = RenderPipelineEditor::registerView(host);
	mData->mAssets.createRenderGraph = [this](std::string path) {
		mData->mRenderPipelineEditor->newGraph(std::move(path));
		mData->mViewHost->open("/ui/windows/render-pipeline.json");
	};
	host.manageWindow("/ui/windows/skeletal-animation.json");
	host.manageWindow("/ui/windows/spine-animation.json");
	auto controller = mData->mSkeletalAnimation;
	host.store.factories["skeletal_animation"] = [controller] { return controller; };
	host.registerWidget(
		"animation.assets", [](const UI::Node&, UI::Controller& binding) { static_cast<SkeletalAnimationEditor&>(binding).drawAssets(); },
		"skeletal_animation");
	host.registerWidget(
		"animation.graph", [](const UI::Node&, UI::Controller& binding) { static_cast<SkeletalAnimationEditor&>(binding).drawGraph(); },
		"skeletal_animation");
	host.registerWidget(
		"animation.details", [](const UI::Node&, UI::Controller& binding) { static_cast<SkeletalAnimationEditor&>(binding).drawDetails(); },
		"skeletal_animation");
	host.registerWidget(
		"animation.preview", [](const UI::Node&, UI::Controller& binding) { static_cast<SkeletalAnimationEditor&>(binding).drawPreview(); },
		"skeletal_animation");
	mData->mSpineAnimation = std::make_shared<SpineAnimationEditor>();
	auto spineController = mData->mSpineAnimation;
	host.store.factories["spine_animation"] = [spineController] { return spineController; };
	host.registerWidget(
		"spine.assets", [](const UI::Node&, UI::Controller& binding) { static_cast<SpineAnimationEditor&>(binding).drawAssets(); },
		"spine_animation");
	host.registerWidget(
		"spine.graph", [](const UI::Node&, UI::Controller& binding) { static_cast<SpineAnimationEditor&>(binding).drawGraph(); }, "spine_animation");
	host.registerWidget(
		"spine.details", [](const UI::Node&, UI::Controller& binding) { static_cast<SpineAnimationEditor&>(binding).drawDetails(); },
		"spine_animation");
	host.registerWidget(
		"spine.preview", [](const UI::Node&, UI::Controller& binding) { static_cast<SpineAnimationEditor&>(binding).drawPreview(); },
		"spine_animation");
#else
	(void)host;
#endif
}
void EditorRender::openSurfaceBrushes() {
	mData->mSurfaceBrushes.setOpen(true);
}

EditorRender::EditorRender() {
	mData = std::make_unique<Internal>();

	ImGuiIO& io = ImGui::GetIO();
	constexpr float baseFontSize = IKIGAI::IMGUI::BaseFontSize;
	constexpr float iconFontSize = baseFontSize;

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
	PREFABS::SetTimelinePreviewCallbacks(
		[this] { return mData->mTimelineAnimation.isPreviewing(); }, [this] { mData->mTimelineAnimation.stopPreview(); });
}

bool EditorRender::deferClose() {
	mData->mShaderGraph.finishEdits();
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (mData->mRenderPipelineEditor && !mData->mRenderPipelineEditor->finishEdits()) {
		mData->mViewHost->open("/ui/windows/render-pipeline.json");
		return true;
	}
#endif
	if (!mData->graphBusy(true) && !mData->sourceEditorsBusy(true) && !GlobalState.mCommandHistory.dirty()
		&& !mData->mTimelineAnimation.document().dirty() && !mData->mTimelineAnimation.busy() && !mData->mParticles.document().dirty()
		&& !mData->mParticles.busy() && !mData->mMaterial.document().dirty() && !mData->mMaterial.busy() && !mData->mShaderGraph.document().dirty()
		&& !mData->mShaderGraph.busy()) {
		return false;
	}
	mData->mStopRequested = PREFABS::Manager().isPlaying();
	mData->mTimelineAnimation.stopPreview();
	auto closeEditors = [this] {
		auto closeOtherEditors = [this] {
			mData->mTimelineAnimation.requestReplace([this] {
				mData->mMaterial.requestReplace([this] {
					mData->mParticles.requestReplace([this] { mData->mShaderGraph.requestReplace([this] { mData->mMenu->requestClose(); }); });
				});
			});
		};
		auto closeSource = [this, closeOtherEditors] {
			mData->mScripts.requestReplace([this, closeOtherEditors] { mData->mShaders.documents.requestClose(closeOtherEditors); });
		};
		auto closeScripts = [this, closeSource] {
#if USE_JSON_VIEWS && USE_IKIGAI_SCRIPT && !defined(OCULUS)
			mData->mVisualScript.requestReplace(closeSource);
#else
			closeSource();
#endif
		};
		mData->mPrefabSource.requestReplace([this, closeScripts] {
#if USE_AI
			mData->mBehaviorTree.requestReplace(closeScripts);
#else
			closeScripts();
#endif
		});
	};
#if USE_JSON_VIEWS && !defined(OCULUS)
	mData->mPcg.requestReplace([this, closeEditors] {
		if (!mData->mSkeletalAnimation || !mData->mSpineAnimation || !mData->mRenderPipelineEditor) {
			closeEditors();
			return;
		}
		mData->mSkeletalAnimation->requestReplace([this, closeEditors] {
			mData->mSpineAnimation->requestReplace([this, closeEditors] { mData->mRenderPipelineEditor->requestReplace(closeEditors); });
		});
	});
#else
	closeEditors();
#endif
	return true;
}

void EditorRender::beginFrame(bool viewportMode) {
	mData->mLightingBake.update();
#if USE_EDITOR_MCP
	mData->mMcp.beginFrame();
#endif
	mData->mMaterial.beginFrame();
	mData->mShaders.beginFrame();
	mData->mShaderGraph.beginFrame();
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (mData->mRenderPipelineEditor) {
		mData->mRenderPipelineEditor->beginFrame();
	}
#endif
	mData->mParticles.beginFrame();
	(void)viewportMode;
	mData->mDockspaceId = 0;
}

void EditorRender::applyShaderEdits(RENDER::Renderer& renderer, RENDER::GameRendererInterface& game) {
	const auto& manager = PREFABS::Manager();
	mData->mShaders.applyPending(
		renderer, game, manager.hasCurrentScene() && !manager.isEditingLocked() && !manager.isPreparingLoadingScene() && !mData->mStopRequested);
}

void EditorRender::renderPreviews(RENDER::Renderer& renderer) {
	mData->mMaterial.renderPreview(renderer);
	mData->mShaders.renderPreview(renderer);
	mData->mShaderGraph.renderPreview(renderer);
	mData->mParticles.renderPreview(renderer);
	mData->mLightingBake.beginPreview();
}

void EditorRender::endScenePreview() noexcept {
	mData->mLightingBake.endPreview();
}

void EditorRender::drawPlayControls() {
	auto& manager = PREFABS::Manager();
	const bool playing = manager.isPlaying();
	const bool locked = manager.isEditingLocked();
	const bool canStop = !locked || manager.getTransitionState() == SCENE_SYSTEM::SceneTransitionState::Failed;
	if (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
		if (playing && canStop) {
			mData->mStopRequested = true;
		}
		else if (mData->canStartPlay()) {
			mData->mPlayRequested = true;
		}
	}
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (mData->mViewHost && mData->mViewHost->drawContents(PlayControlsPath)) {
		return;
	}
#endif
	if (!playing) {
		ImGui::BeginDisabled(!mData->canStartPlay());
		if (ImGui::Button(ICON_FA_PLAY "  Play")) {
			mData->mPlayRequested = true;
		}
		ImGui::SetItemTooltip("Play a temporary copy of the scene (F5)");
		ImGui::EndDisabled();
		return;
	}
	ImGui::BeginDisabled(!canStop);
	if (ImGui::Button(ICON_FA_STOP "  Stop")) {
		mData->mStopRequested = true;
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	const bool paused = manager.isPlayPaused();
	ImGui::BeginDisabled(locked);
	if (ImGui::Button(paused ? ICON_FA_PLAY "  Resume" : ICON_FA_PAUSE "  Pause")) {
		if (paused) {
			mData->mScripts.clearSceneBreakpoint();
#if USE_JSON_VIEWS && USE_IKIGAI_SCRIPT && !defined(OCULUS)
			SCRIPTING::VISUAL_DEBUG::resume();
#endif
		}
		manager.setPlayPaused(!paused);
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(!paused);
	if (ImGui::Button("Step")) {
		mData->mScripts.clearSceneBreakpoint();
#if USE_JSON_VIEWS && USE_IKIGAI_SCRIPT && !defined(OCULUS)
		SCRIPTING::VISUAL_DEBUG::resume();
#endif
		manager.requestPlayStep();
	}
	ImGui::EndDisabled();
	ImGui::EndDisabled();
}

void EditorRender::drawToolbar(bool viewportMode, IKIGAI::CORE::EditorFrameResult& result) {
	constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking;
	const auto& style = ImGui::GetStyle();
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { style.WindowPadding.x, style.FramePadding.y });
	ImGui::PushStyleColor(ImGuiCol_WindowBg, style.Colors[ImGuiCol_TitleBg]);
	if (ImGui::BeginViewportSideBar("##EditorToolbar", ImGui::GetMainViewport(), ImGuiDir_Up, 42.0f, flags)) {
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(style.Colors[ImGuiCol_CheckMark], "IKIGAI");
		ImGui::SameLine(0.0f, 20.0f);

		auto& manager = PREFABS::Manager();
		drawPlayControls();
		ImGui::SameLine(0.f, 12.f);
		ImGui::BeginDisabled(!manager.hasCurrentScene() || mData->mSceneTransform.components.active());
		if (ImGui::Button(GlobalState.mCommandHistory.dirty() ? ICON_FA_SAVE "  Save *###save_scene" : ICON_FA_SAVE "  Save###save_scene")) {
			mData->mMenu->requestSave();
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

		if (ModeButton(ICON_FA_MOUSE_POINTER "  Edit scene", mData->mSceneTransform.enabled)) {
			mData->mSceneTransform.enabled = !mData->mSceneTransform.enabled;
		}
		ImGui::SetItemTooltip("Drag empty space to select. W/E/R: move, rotate, scale. F: focus. Hold RMB: look and fly with WASD + Q/E.");
		ImGui::SameLine();
		if (ModeButton(ICON_FA_BARS "  Panels", mData->mWorkspaceVisible)) {
			mData->mWorkspaceVisible = !mData->mWorkspaceVisible;
		}
		ImGui::SameLine();
		if (ModeButton(ICON_FA_EYE "  Viewport", viewportMode)) {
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
	else {
		// A graph can occupy the Game dock. Do not draw gizmos over the active tab.
		GlobalState.mViewportExtent = {};
		GlobalState.mViewportPlatform = nullptr;
	}
	ImGui::End();
}

IKIGAI::CORE::EditorFrameResult EditorRender::draw(const IKIGAI::CORE::EditorFrame& frame) {
	IKIGAI::CORE::EditorFrameResult frameResult {};
#if USE_JSON_VIEWS && !defined(OCULUS)
	mData->mBuildManager.poll();
#endif
	GlobalState.mViewportMode = frame.viewportMode;
	GlobalState.mViewportHovered = false;
	GlobalState.mViewportFocused = false;
	if (IKIGAI::RESOURCES::ServiceManager::Check<IKIGAI::INPUT_SYSTEM::InputManager>()) {
		IKIGAI::RESOURCES::ServiceManager::Get<IKIGAI::INPUT_SYSTEM::InputManager>().clearGameViewport();
	}
	static std::weak_ptr<void> historyScene;
	auto& manager = PREFABS::Manager();
	if (manager.isPlaying() || manager.isEditingLocked()) {
		mData->pumpEditorRequests();
	}
#if USE_PHYSICS_3D
	mData->mDestructionCity.releaseExpired();
#endif
	if (manager.isPlaying()) {
		if (!manager.isEditingLocked() && mData->mScripts.takeSceneBreakpoint()) {
			manager.setPlayPaused(true);
		}
#if USE_JSON_VIEWS && USE_IKIGAI_SCRIPT && !defined(OCULUS)
		if (!manager.isEditingLocked() && SCRIPTING::VISUAL_DEBUG::consumePauseRequest()) {
			manager.setPlayPaused(true);
			mData->mVisualScript.showBreakpoint();
		}
#endif
		mData->mSceneTransform.cancelComponentGesture();
		const bool canStop = !manager.isEditingLocked() || manager.getTransitionState() == SCENE_SYSTEM::SceneTransitionState::Failed;
		if (ImGui::BeginMainMenuBar()) {
			drawPlayControls();
			ImGui::SameLine();
			ImGui::TextDisabled("%s   Changes are temporary", manager.isPlayPaused() ? "Paused" : "Playing");
#if USE_CHEATS
			if (frame.cheats) {
				frame.cheats->drawMenu();
			}
#endif
#if USE_EDITOR_MCP
			mData->drawMcpControls();
#endif
			if (ImGui::MenuItem("Script Editor")) {
				mData->mScripts.show();
			}
			if (ImGui::MenuItem("Shader Editor")) {
				mData->mShaders.show();
			}
#if USE_AI
			if (ImGui::MenuItem("Behavior Tree Editor")) {
				mData->mBehaviorTree.setVisible(true);
			}
#endif
#if USE_JSON_VIEWS && !defined(OCULUS)
#if USE_IKIGAI_SCRIPT
			if (ImGui::MenuItem("Visual Scripting Editor")) {
				mData->mVisualScript.setVisible(true);
			}
#endif
			if (ImGui::BeginMenu("Render Diagnostics")) {
				if (ImGui::MenuItem("Render Pass Inspector")) {
					mData->mRenderDiagnostics.showPassInspector();
				}
				if (ImGui::MenuItem("Frame Debugger")) {
					mData->mRenderDiagnostics.showFrameDebugger();
				}
				ImGui::EndMenu();
			}
#endif
			ImGui::EndMainMenuBar();
		}
		if (frame.viewportMode) {
			mData->mDockspaceId = ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);
		}
		drawGameViewport(frame, frameResult);
		if (!mData->mStopRequested) {
			mData->mScripts.draw();
			mData->mShaders.draw();
		}
#if USE_AI
		if (!mData->mStopRequested) {
			mData->mBehaviorTree.draw();
		}
#endif
#if USE_JSON_VIEWS && !defined(OCULUS)
#if USE_IKIGAI_SCRIPT
		if (!mData->mStopRequested) {
			mData->mVisualScript.draw();
		}
#endif
		mData->mRenderDiagnostics.draw();
#endif
		if (canStop && mData->mStopRequested) {
			mData->mStopRequested = false;
			manager.stopPlay();
			mData->mScripts.setPlaying(false);
#if USE_JSON_VIEWS && USE_IKIGAI_SCRIPT && !defined(OCULUS)
			SCRIPTING::VISUAL_DEBUG::setSessionActive(false);
#endif
		}
		return frameResult;
	}
	if (manager.isEditingLocked()) {
		mData->mSceneTransform.cancelComponentGesture();
		mData->mTimelineAnimation.stopPreview();
		mData->mDockspaceId
			= frame.viewportMode ? ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode) : 0;
		drawGameViewport(frame, frameResult);
		return frameResult;
	}
	if (!manager.hasCurrentScene()) {
		mData->mSceneTransform.cancelComponentGesture();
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
		SetSelection({});
		GlobalState.mSelectMaterial.reset();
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
	if (manager.hasCurrentScene()) {
		SyncSelection();
	}
	PREFABS::CompletePending();
	mData->pumpEditorRequests();
	if (!manager.isAuthoring() && !frame.viewportMode && path == std::string_view(DirectionalSpinePath).substr(1) && manager.hasCurrentScene()
		&& mData->mSpineShowcase.clean()) {
		mData->mSpineShowcase.draw(manager.getCurrentScene(), false);
		frameResult.confirmClose = mData->mMenu->finishFrame();
		return frameResult;
	}
	// A focused resource owns its shortcuts even when it does not support an action.
	const auto shortcut = resourceShortcut();
	const auto* nav = ImGui::GetCurrentContext()->NavWindow;
	bool resourceFocus = mData->mShaders.focused() || mData->mShaders.documents.busy() || mData->mScripts.focused() || mData->mScripts.busy()
		|| resourceWindowFocused("GUI Animation Graph") || resourceWindowFocused("Stats")
		|| (nav && std::string_view(nav->RootWindow->Name).starts_with("Resource: ")) || resourceWindowFocused("###json-view/render_pass_inspector")
		|| resourceWindowFocused("###json-view/frame_debugger");
	if (mData->mTimelineAnimation.focused() || mData->mTimelineAnimation.busy()) {
		resourceFocus = true;
		if (shortcut) {
			mData->mTimelineAnimation.dispatch(*shortcut);
		}
	}
	else if (mData->mParticles.focused() || mData->mParticles.busy()) {
		resourceFocus = true;
		if (shortcut) {
			mData->mParticles.dispatch(*shortcut);
		}
	}
	else if (mData->mShaderGraph.focused() || mData->mShaderGraph.busy()) {
		resourceFocus = true;
		if (shortcut) {
			mData->mShaderGraph.dispatch(*shortcut);
		}
	}
	else if (mData->mMaterial.focused() || mData->mMaterial.busy()) {
		resourceFocus = true;
		if (shortcut) {
			mData->mMaterial.dispatch(*shortcut);
		}
	}
	else if (mData->mPrefabSource.focused() || mData->mPrefabSource.busy()) {
		resourceFocus = true;
		if (shortcut) {
			mData->mPrefabSource.dispatch(*shortcut);
		}
	}
#if USE_AI
	else if (mData->mBehaviorTree.focused() || mData->mBehaviorTree.busy()) {
		resourceFocus = true;
		if (shortcut) {
			mData->mBehaviorTree.dispatch(*shortcut);
		}
	}
#endif
#if USE_JSON_VIEWS && !defined(OCULUS)
	else if (mData->mPcg.focused() || mData->mPcg.busy()) {
		resourceFocus = true;
		if (shortcut) {
			mData->mPcg.dispatch(*shortcut);
		}
	}
#if USE_IKIGAI_SCRIPT
	else if (mData->mVisualScript.focused() || mData->mVisualScript.busy()) {
		resourceFocus = true;
		if (shortcut) {
			mData->mVisualScript.dispatch(*shortcut);
		}
	}
#endif
	const auto route = [&](const char* id, const auto& controller, const char* prefix) {
		if (!controller || !resourceWindowFocused(id)) {
			return;
		}
		resourceFocus = true;
		if (!shortcut) {
			return;
		}
		const char* command = *shortcut == ResourceAction::SaveAs ? "saveAs"
			: *shortcut == ResourceAction::Undo					  ? "undo"
			: *shortcut == ResourceAction::Redo					  ? "redo"
																  : "save";
		PREFABS::Try([&] { controller->invoke(std::string(prefix) + command, UI::Json::object()); });
	};
	route("###json-view/skeletal_animation", mData->mSkeletalAnimation, "animation.");
	route("###json-view/spine_animation", mData->mSpineAnimation, "spine.");
	route("###json-view/render_pipeline_editor", mData->mRenderPipelineEditor, "pipeline.");
#endif
	if (!resourceFocus && !mData->mSceneTransform.active() && !mData->mSurfaceBrushes.isPainting()) {
		if (shortcut == ResourceAction::Undo) {
			PREFABS::Try([] { GlobalState.mCommandHistory.undo(); });
		}
		if (shortcut == ResourceAction::Redo) {
			PREFABS::Try([] { GlobalState.mCommandHistory.redo(); });
		}
	}

	// Timeline and asset windows have their own Delete semantics.
	const auto* focused = ImGui::GetCurrentContext()->NavWindow;
	const auto focusId = focused ? focused->RootWindow->ID : 0;
	const bool sceneFocus = (!focused && !frame.viewportMode) || focusId == ImHashStr("Game") || focusId == ImHashStr("###json-view/scene_editing")
		|| focusId == ImHashStr("###json-view/scene_hierarchy") || focusId == ImHashStr("###json-view/component_inspector");
	const auto& io = ImGui::GetIO();
	const bool sceneShortcuts = sceneFocus && manager.hasCurrentScene() && !io.WantTextInput && !io.AppFocusLost && !ImGui::IsAnyItemActive()
		&& !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) && !mData->mSceneTransform.active()
		&& !mData->mSurfaceBrushes.isPainting() && !ImGui::IsMouseDown(ImGuiMouseButton_Right) && !io.KeyAlt && !io.KeyShift && !io.KeySuper;
	if (sceneShortcuts) {
		if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false) && CanPasteSelection()) {
			PREFABS::Try(PasteSelection);
		}
		else if (!GlobalState.mSelection.empty()) {
			if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
				PREFABS::Try(CopySelection);
			}
			else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) {
				PREFABS::Try(DuplicateSelection);
			}
			else if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
				PREFABS::Try(DeleteSelection);
			}
		}
	}
	mData->mMenu->draw();
	if (ImGui::BeginMainMenuBar()) {
#if USE_EDITOR_MCP
		mData->drawMcpControls();
#endif
#if USE_CHEATS
		if (frame.cheats) {
			frame.cheats->drawMenu();
		}
#endif
		if (ImGui::BeginMenu("Window")) {
			if (ImGui::MenuItem("Editor Viewport", "F10", frame.viewportMode)) {
				frameResult.toggleMode = true;
			}
			if (ImGui::MenuItem("Reset editor layout", nullptr, false, frame.viewportMode)) {
				mData->mResetLayout = true;
				mData->mWorkspaceVisible = true;
				mData->mHierarchy.setOpen(true);
				mData->mInspector.setOpen(true);
				mData->mAssets.setOpen(true);
#if USE_JSON_VIEWS && !defined(OCULUS)
				if (mData->mViewHost) {
					for (const auto path : { HierarchyPath, InspectorPath, BrowserPath }) {
						auto& windows = mData->mViewHost->store.windows;
						if (auto found = windows.find(path); found != windows.end() && found->second.instance) {
							found->second.instance->open = true;
						}
					}
				}
#endif
			}
			ImGui::Separator();
			ImGui::MenuItem("Scene Editing", nullptr, &mData->mSceneTransform.enabled);
			ImGui::MenuItem("Object Markers", nullptr, &mData->mSceneTransform.showMarkers);
#if USE_JSON_VIEWS && !defined(OCULUS)
			if (mData->mViewHost) {
				if (ImGui::MenuItem("Animation Graph Editor")) {
					mData->mViewHost->open("/ui/windows/skeletal-animation.json");
				}
				if (ImGui::MenuItem("Spine Graph Editor")) {
					mData->mViewHost->open("/ui/windows/spine-animation.json");
				}
			}
#endif
			if (ImGui::MenuItem("Animation Editor")) {
				mData->mTimelineAnimation.show();
			}
			if (ImGui::MenuItem("Prefab Editor")) {
				mData->mPrefabSource.setVisible(true);
			}
			if (ImGui::MenuItem("Script Editor")) {
				mData->mScripts.show();
			}
#if USE_AI
			if (ImGui::MenuItem("Behavior Tree Editor")) {
				mData->mBehaviorTree.setVisible(true);
			}
#endif
			if (ImGui::MenuItem("Material Editor")) {
				mData->mMaterial.show();
			}
			if (ImGui::MenuItem("Shader Editor")) {
				mData->mShaders.show();
			}
			if (ImGui::MenuItem("Shader Graph Editor")) {
				mData->mShaderGraph.show();
			}
#if USE_JSON_VIEWS && !defined(OCULUS)
			if (ImGui::MenuItem("Procedural Content Graph")) {
				mData->mPcg.setVisible(true);
			}
#if USE_IKIGAI_SCRIPT
			if (ImGui::MenuItem("Visual Scripting Editor")) {
				mData->mVisualScript.setVisible(true);
			}
#endif
			if (ImGui::MenuItem("Build Manager")) {
				mData->mBuildManager.show();
			}
#endif
			if (ImGui::MenuItem("Particle Editor")) {
				mData->mParticles.show();
			}
			ImGui::MenuItem("Editor Panels", nullptr, &mData->mWorkspaceVisible);
			auto panelMenu = [this](const char* label, const char* path, EditorWindow& window) {
				bool open = window.isOpen();
#if USE_JSON_VIEWS && !defined(OCULUS)
				if (mData->mViewHost) {
					auto& windows = mData->mViewHost->store.windows;
					if (auto it = windows.find(path); it != windows.end() && it->second.instance) {
						auto& visible = it->second.instance->open;
						if (ImGui::MenuItem(label, nullptr, &visible) && visible)
							mData->mWorkspaceVisible = true;
						return;
					}
				}
#else
				(void)path;
#endif
				if (ImGui::MenuItem(label, nullptr, &open)) {
					window.setOpen(open);
					if (open)
						mData->mWorkspaceVisible = true;
				}
			};
			panelMenu("Scene Hierarchy", HierarchyPath, mData->mHierarchy);
			panelMenu("Component Inspector", InspectorPath, mData->mInspector);
			panelMenu("Asset Browser", BrowserPath, mData->mAssets);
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
			bool bakeOpen = mData->mLightingBake.isOpen();
			if (ImGui::MenuItem("Lighting Bake", nullptr, &bakeOpen)) {
				mData->mLightingBake.setOpen(bakeOpen);
			}
#if USE_JSON_VIEWS && !defined(OCULUS)
			if (ImGui::MenuItem("Render Graph Editor") && mData->mViewHost && !mData->mViewHost->open("/ui/windows/render-pipeline.json")) {
				LOG_ERROR << "Cannot open render pipeline JSON view";
			}
			if (ImGui::MenuItem("Render Pass Inspector")) {
				mData->mRenderDiagnostics.showPassInspector();
			}
			if (ImGui::MenuItem("Frame Debugger")) {
				mData->mRenderDiagnostics.showFrameDebugger();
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
			DrawPhysicsDebug(manager.getCurrentScene(), cloth2D, frame.cheats);
		}
	}
#if USE_PHYSICS_3D
	if (mData->mVehicleOpen && manager.hasCurrentScene()) {
		drawVehicleWorkshop(manager.getCurrentScene(), mData->mVehicleOpen, frame.cheats);
	}
#endif
	if (mData->mWaterOpen && manager.hasCurrentScene()) {
		drawWaterWindow(manager.getCurrentScene(), mData->mWaterOpen);
	}
	if (mData->mWorkspaceVisible || weatherDemo) {
		mData->mEnvironment.draw();
	}
	mData->mLightingBake.draw();
	const bool editingBake = mData->mLightingBake.isOpen() && LightingBakeViewportCapturesMouse();
	if (mData->mWorkspaceVisible) {
		mData->mProfiler.draw();
		mData->mSurfaceBrushes.draw();
		auto drawPanel = [this](const char* path, EditorWindow& panel) {
#if USE_JSON_VIEWS && !defined(OCULUS)
			if (mData->mViewHost && mData->mViewHost->drawWindow(path))
				return;
#else
			(void)path;
#endif
			if (panel.isOpen())
				panel.draw();
		};
		drawPanel(HierarchyPath, mData->mHierarchy);
		drawPanel(InspectorPath, mData->mInspector);
		drawPanel(BrowserPath, mData->mAssets);
		for (auto& win : mData->mWindows) {
			win->draw();
		}
		drawGuiAnimationGraphEditor();
	}
	if (manager.hasCurrentScene()) {
		if ((!navigationDemo && !rocketLander && !facialPlayground && !destructionPlayground && !weatheredCar && !vfxDemo && !flexDemo)
			|| mData->mWorkspaceVisible || mData->mSceneTransform.enabled || mData->mSceneTransform.active()) {
			SceneTransformTool::Viewport viewport { { GlobalState.mViewportOrigin.x, GlobalState.mViewportOrigin.y },
				{ GlobalState.mViewportExtent.x, GlobalState.mViewportExtent.y }, GlobalState.mViewportPixels, GlobalState.mViewportHovered,
				GlobalState.mViewportPlatform, GlobalState.mViewportFocused };
			if (!editingBake && (!frame.viewportMode || (viewport.size.x > 0 && viewport.size.y > 0) || mData->mSceneTransform.active())) {
				mData->mSceneTransform.draw(
					manager.getCurrentScene(), destructionPlayground, frame.viewportMode ? &viewport : nullptr, sceneShortcuts && !io.KeyCtrl);
			}
		}
#if USE_PHYSICS_3D
		if (city) {
			const auto* screen = ImGui::GetMainViewport();
			mData->mDestructionCity.draw(manager.getCurrentScene(),
				frame.viewportMode ? GlobalState.mViewportOrigin : MATH::Vector2f { screen->Pos.x, screen->Pos.y },
				frame.viewportMode ? GlobalState.mViewportExtent : MATH::Vector2f { screen->Size.x, screen->Size.y },
				!editingBake && !mData->mSceneTransform.capturesMouse()
					&& (frame.viewportMode ? GlobalState.mViewportHovered : !ImGui::GetIO().WantCaptureMouse));
		}
		else if (destructionPlayground) {
			DrawDestructionPlayground(manager.getCurrentScene(), !editingBake && !mData->mSceneTransform.capturesMouse());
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
		bool inspectorOpen = false;
#if USE_CHEATS
		inspectorOpen = frame.cheats && frame.cheats->spineOpen();
#endif
		if (layeredSpine && (!showcase || !mData->mSpineShowcase.draw(manager.getCurrentScene(), inspectorOpen))) {
			mData->mLayeredSpine.draw(
				manager.getCurrentScene(), directionalRig, showcase && inspectorOpen, showcase ? mData->mSpineShowcase.studioActor() : "Actor");
		}
	}
	GlobalState.mSceneEditing = editingBake || mData->mSceneTransform.capturesMouse();

	if (auto selected = std::exchange(GlobalState.mSelectMaterial, {})) {
		mData->mMaterial.open(selected->getPath(), selected);
	}
	mData->mMaterial.draw();
	mData->mShaders.draw();
	mData->mShaderGraph.draw();
	mData->mParticles.draw();
	mData->mTimelineAnimation.draw();
	mData->mPrefabSource.draw();
	mData->mScripts.draw();
#if USE_AI
	mData->mBehaviorTree.draw();
#endif
#if USE_JSON_VIEWS && !defined(OCULUS)
	mData->mPcg.draw();
#if USE_IKIGAI_SCRIPT
	mData->mVisualScript.draw();
#endif
	mData->mBuildManager.draw();
	mData->mRenderDiagnostics.draw();
	if (mData->mViewHost) {
		mData->mSkeletalAnimation->drawWindow(*mData->mViewHost, "/ui/windows/skeletal-animation.json");
		mData->mRenderPipelineEditor->drawWindow(*mData->mViewHost);
		mData->mSpineAnimation->drawWindow(*mData->mViewHost, "/ui/windows/spine-animation.json");
	}
#endif
	if (!GlobalState.mResPath.empty()) {
		switch (GlobalState.mResType) {
		case File::FileType::SCRIPT:
			mData->mScripts.open(GlobalState.mResPath);
			break;
		case File::FileType::SCENE:
			mData->mMenu->requestOpen(GlobalState.mResPath);
			break;
		case File::FileType::PARTICLE:
			mData->mParticles.open(GlobalState.mResPath);
			break;
		case File::FileType::SHADER_GRAPH:
			mData->mShaderGraph.open(GlobalState.mResPath);
			break;
#if USE_JSON_VIEWS && !defined(OCULUS)
		case File::FileType::PCG_GRAPH:
			mData->mPcg.open(GlobalState.mResPath);
			break;
#if USE_IKIGAI_SCRIPT
		case File::FileType::VISUAL_SCRIPT:
			mData->mVisualScript.open(GlobalState.mResPath);
			break;
#endif
#endif
		case File::FileType::PREFAB:
			mData->mPrefabSource.open(GlobalState.mResPath);
			break;
#if USE_AI
		case File::FileType::BEHAVIOR_TREE:
			mData->mBehaviorTree.open(GlobalState.mResPath);
			break;
#endif
		case File::FileType::MATERIAL: {
			mData->mMaterial.open(GlobalState.mResPath);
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
		case File::FileType::SHADER_SOURCE:
		case File::FileType::SHADER_RES:
			mData->mShaders.open(GlobalState.mResPath);
			break;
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
			mData->mTimelineAnimation.openResource(GlobalState.mResPath);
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
	frameResult.confirmClose = mData->mMenu->finishFrame(!resourceFocus && !mData->graphBusy() && !mData->sourceEditorsBusy()
		&& !mData->mMaterial.busy() && !mData->mParticles.busy() && !mData->mShaderGraph.busy() && !mData->mTimelineAnimation.busy()
		&& !mData->mSceneTransform.components.active());
	if (std::exchange(mData->mPlayRequested, false) && !frameResult.confirmClose && !manager.isEditingLocked()
		&& !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
		try {
			mData->mTimelineAnimation.stopPreview();
			GlobalState.mSceneEditing = false;
#if USE_JSON_VIEWS && USE_IKIGAI_SCRIPT && !defined(OCULUS)
			SCRIPTING::VISUAL_DEBUG::setSessionActive(true);
#endif
			mData->mScripts.setPlaying(true);
			manager.startPlay();
		} catch (const std::exception& e) {
			mData->mScripts.setPlaying(false);
#if USE_JSON_VIEWS && USE_IKIGAI_SCRIPT && !defined(OCULUS)
			SCRIPTING::VISUAL_DEBUG::setSessionActive(false);
#endif
			mData->mPlayError = e.what();
			ImGui::OpenPopup("Cannot play scene");
		}
	}
	if (ImGui::BeginPopupModal("Cannot play scene", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::TextWrapped("%s", mData->mPlayError.c_str());
		if (ImGui::Button("Close")) {
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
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
			mData->mMenu->requestNew();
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
