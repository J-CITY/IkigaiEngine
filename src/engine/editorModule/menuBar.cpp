#include "menuBar.h"
#include "captureModule/screenshot.h"
#include "prefabEditor.h"
#ifdef USE_EDITOR
#include "imgui.h"
#include "particleEditor.h"
#include "renderModule/backends/driverFactory.h"
#include "renderModule/backends/interface/driverInterface.h"
#include "renderingDemos.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/sceneManager.h"
#include "taskModule/taskSystem.h"

using namespace IKIGAI::EDITOR;

namespace {
struct OptionalDemo {
	const char* label;
	const char* scene;
	const char* requiredAsset = nullptr;
	bool enabled = true;
	const char* rtPipeline = nullptr;
};
constexpr OptionalDemo optionalDemos[] {
	{ "ADAM - Airlock", "/scenes/adam-airlock.json", "/animations/airlock/adam/Passage.json" },
	{ "Time Ghost - Battle (Soldiers)", "/scenes/time-ghost-battle.json", "/animations/time-ghost/Battle.json" },
	{ "Time Ghost - Landscape Flyover", "/scenes/time-ghost-landscape.json", "/animations/time-ghost/Landscape.json" },
	{ "ADAM - Airlock + RT Reflections", "/scenes/adam-airlock-rt.json", "/animations/airlock/adam/Passage.json", true,
	"/renderPipeline/adam-airlock-cinematic-high-rt.json" },
	{ "Time Ghost - Battle + RT Reflections", "/scenes/time-ghost-battle-rt.json", "/animations/time-ghost/Battle.json", true,
	"/renderPipeline/time-ghost-battle-high-rt.json" },
	{ "Time Ghost - Landscape Flyover + RT Reflections", "/scenes/time-ghost-landscape-rt.json", "/animations/time-ghost/Landscape.json", true,
	"/renderPipeline/time-ghost-high-rt.json" },
#if USE_AI
	{ "AI - Dynamic NavMesh", "/scenes/navigation-gate.json", "/models/physics-demo/unit-box.gltf" },
	{ "AI - 3D Flight", "/scenes/navigation-flight.json", "/models/physics-demo/unit-box.gltf" },
#endif
	{ "Rocket Lander", "/scenes/rocket-lander.json", "/models/lander/landing-platform.gltf", USE_LUA },
	{ "Ragdoll", "/scenes/ragdoll-demo.json", "/models/physics-demo/mannequin.gltf", USE_PHYSICS_3D },
	{ "Environment - Landscape and Weather", "/scenes/environment-demo.json", "/models/surface/pine.obj" },
	{ "Drifting Boat", "/scenes/drifting-boat.json", "/models/rowboat/rowboat.glb", USE_PHYSICS_3D },
	{ "Vehicle proving ground", "/scenes/vehicle-proving-ground.json", "/models/vehicle/r32/body.glb", USE_PHYSICS_3D },
	{ "3D Physics", "/scenes/physics-3d-demo.json", "/models/physics-demo/unit-box.gltf", USE_PHYSICS_3D },
	{ "Destruction Playground", "/scenes/destruction-playground.json", "/models/destruction-demo/column.gltf", USE_PHYSICS_3D },
	{ "Layered Materials", "/scenes/layered-materials.json", "/textures/layered-demo/edge-wear.ppm" },
	{ "Layered Materials - Weathered Car", "/scenes/weathered-car.json", "/models/layered-demo/strada-weathered.glb" },
	{ "Facial Expressions", "/scenes/facial-expressions.json", "/models/face-demo/talking-bust.glb" },
	{ "2D Physics", "/scenes/physics-2d-demo.json", "/models/physics-demo/unit-box.gltf", USE_PHYSICS_2D },
	{ "2D Cloth - Wind", Cloth2DPath, nullptr, USE_PHYSICS_2D },
	{ "3D Cloth - Wind", Cloth3DPath, "/models/physics-demo/unit-box.gltf", USE_PHYSICS_3D },
	{ "3D Soft Body", SoftBodyPath, "/models/physics-demo/unit-box.gltf", USE_PHYSICS_3D },
	{ "Voxel Landscape", "/scenes/voxel-coast.json" },
	{ "GUI - Widget Playground", "/scenes/gui-widgets.json" },
	{ "GUI - Responsive Settings", "/scenes/gui-flex.json" },
	{ "GUI - Inventory Grid", "/scenes/gui-inventory.json" },
	{ "GUI - World and Masks", "/scenes/gui-world.json" },
	{ "GUI - Widgets and Curves", "/scenes/gui-demo.json" },
	{ "Particles - 2D and 3D", "/scenes/particles-demo.json" },
	{ "Particles - Events", ParticleEventPath },
	{ "VFX - Flame, Smoke, Explosion and Lightning", VfxDemoPath },
	{ "Destruction City", "/scenes/destruction-city.json", "/models/city/road-0.glb", USE_PHYSICS_3D },
	{ "Spruce Impostor", "/scenes/spruce-impostor.json", "/models/impostors/spruce.glb", USE_IKIGAI_SCRIPT },
	{ "Spruce Forest LOD", "/scenes/spruce-forest.json", "/models/impostors/spruce.glb" },
	{ "Summer Meadow", "/scenes/summer-meadow.json", "/models/meadow/beech.glb" },
	{ "Sponza - Light Shafts", SponzaLightShaftsPath, "/models/sponza/sponza.obj", USE_IKIGAI_SCRIPT },
	{ "Directional Sprite", DirectionalSpritePath, "/textures/locomotion/locomotion.png", USE_IKIGAI_SCRIPT },
	{ "Layered Spine", LayeredSpinePath, "/spine/layered_robot/layered_robot.png" },
	{ "Spineboy - Animation Mixer", SpineboyMixerPath, "/spine/spineboy/spineboy-pma.png", USE_IKIGAI_SCRIPT },
	{ "Spineboy - State Graph", SpineboyGraphPath, "/spine/spineboy/spineboy-pma.png" },
	{ "Directional Rig", DirectionalRigPath, "/spine/robot_rig/robot_rig.png" },
	{ "Directional Spine", DirectionalSpinePath, "/spine/robot_motion/robot_motion.png" },
	{ "Lumen-style - Screen Probe GI", ScreenProbeRoomPath, "/models/physics-demo/unit-box.gltf" },
	{ "Nanite-style - Virtual Geometry", VirtualGeometryGalleryPath, "/models/geometry-gallery/engraved-ring.vmesh" },
	{ "Fur - Rabbit", FurRabbitPath, "/models/fur-rabbit/rabbit.glb" },
	{ "Third Person - Parkour Playground", "/third-person-traversal-demo.json", "/third-person/guy.fbx", USE_PHYSICS_3D },
	{ "Third Person - UE Motion Matching", "/third-person/game-animation-sample/mannequin/preview.json",
	"/third-person/game-animation-sample/mannequin/motion.json", USE_PHYSICS_3D },
	{ "Third Person - Active Ragdoll", "/third-person/game-animation-sample/mannequin/active-ragdoll.json",
	"/third-person/game-animation-sample/mannequin/active-ragdoll.json", USE_PHYSICS_3D },
	{ "Knockdown - First Person", "/third-person/game-animation-sample/mannequin/knockdown.json",
	"/third-person/game-animation-sample/mannequin/knockdown.json", USE_PHYSICS_3D },
	{ "Pica Pica - Hybrid PBR", "/scenes/pica-pica-demo.json", "/models/pica_pica/scene.bin" },
};
}

void MenuBar::updateDemoAvailability(bool opened) {
	const auto& content = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
	const auto generation = content.generation();
	if (mContentGeneration != generation) {
		mAvailable.clear();
	}
	if (mScan) {
		if (!mScan->ready()) {
			return;
		}
		if (mScan->get().Outcome == TASK::BackgroundOutcome::Succeeded && mContentGeneration == generation) {
			mAvailable = std::move(*mPending);
		}
		mScan.reset();
		mPending.reset();
	}
	if (!opened && mContentGeneration == generation) {
		return;
	}
	// Access the driver on the owner thread, never in the background file scan.
	const auto* driver = RENDER::DriverInterface::Get();
	mRayTracingAvailable = driver && driver->rayTracingCapabilities().Pipeline && !RENDER::HasCliRenderPipelineOverride();
	auto result = std::make_shared<std::vector<bool>>(std::size(optionalDemos), false);
	auto scan = [&content, result](std::stop_token stop) {
		for (size_t i = 0; i < std::size(optionalDemos) && !stop.stop_requested(); ++i) {
			const auto& demo = optionalDemos[i];
			(*result)[i] = demo.enabled && content.isFileExist(demo.scene) && (!demo.requiredAsset || content.isFileExist(demo.requiredAsset))
				&& (!demo.rtPipeline || content.isFileExist(demo.rtPipeline));
		}
	};
	auto& tasks = RESOURCES::ServiceManager::Get<TASK::TaskSystem>();
	if (tasks.isIoReady()) {
		auto ticket = tasks.dispatchIo("Check optional demo scenes", scan);
		if (!ticket.accepted()) {
			mContentGeneration.reset();
			return;
		}
		mScan = std::move(ticket);
		mPending = std::move(result);
	}
	else {
		// Single-threaded builds refresh once when the menu opens.
		scan({});
		mAvailable = std::move(*result);
	}
	mContentGeneration = generation;
}

void MenuBar::draw() {

	if (ImGui::BeginMainMenuBar()) {
		if (ImGui::BeginMenu("Capture")) {
			auto& screenshots = CAPTURE::ScreenshotService::Get();
			if (ImGui::MenuItem("Save screenshot", "F12", false, !screenshots.busy())) {
				screenshots.request();
			}
			const auto& status = screenshots.status();
			if (status.state == CAPTURE::ScreenshotService::State::PENDING) {
				ImGui::TextUnformatted("Waiting for frame...");
			}
			if (status.state == CAPTURE::ScreenshotService::State::SAVING) {
				ImGui::TextUnformatted("Saving PNG...");
			}
			if (status.state == CAPTURE::ScreenshotService::State::SAVED) {
				const auto utf8 = status.path.u8string();
				ImGui::TextWrapped("Saved: %s", reinterpret_cast<const char*>(utf8.c_str()));
			}
			if (status.state == CAPTURE::ScreenshotService::State::FAILED) {
				ImGui::TextWrapped("Screenshot failed: %s", status.error.c_str());
			}
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("Menu")) {
			ImGui::MenuItem("Particle Editor", nullptr, &mParticlesOpen);
			if (ImGui::MenuItem("Save Current Scene", "CTRL+S")) {
				if (RESOURCES::ServiceManager::Get<SCENE_SYSTEM::SceneManager>().hasCurrentScene()) {
					PREFABS::Try([] { PREFABS::Manager().saveToFile(); });
				}
			}
			if (ImGui::MenuItem("Create new scene")) {
				// popupStates["create_new_scene"] = true;
			}
			// Keep long menus inside the editor. ImGui adds a scrollbar when needed.
			ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
			if (ImGui::BeginMenu("Scenes")) {
				auto& manager = RESOURCES::ServiceManager::Get<SCENE_SYSTEM::SceneManager>();
				const auto current = manager.getCurrentSceneSourcePath();
				const bool canLoad = !manager.isEditingLocked();
				updateDemoAvailability(ImGui::IsWindowAppearing());
				const auto demo = [&](const char* label, const char* path, bool available = true) {
					if (ImGui::MenuItem(label, nullptr, current == path || current == path + 1, available && canLoad)) {
						PREFABS::Try([&] { manager.loadFromFileAsync(path); });
					}
				};
				demo("Startup - Cube", "/scenes/scene.json");
				for (size_t i = 0; i < std::size(optionalDemos); ++i) {
					const auto& entry = optionalDemos[i];
					const bool installed = !mAvailable.empty() && mAvailable[i];
					const bool available = installed && (!entry.rtPipeline || mRayTracingAvailable);
					demo(entry.label, entry.scene, available);
					if (!available && entry.enabled && !mAvailable.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
						if (entry.rtPipeline && !mRayTracingAvailable) {
							ImGui::SetTooltip("Requires hardware ray tracing and no --pipeline override");
						}
						else if (entry.rtPipeline) {
							ImGui::SetTooltip(
								"Build the installed cutscenes with utils/assets/build_cutscene_profiles.py --activate --rt-reflections");
						}
						else {
							ImGui::SetTooltip("Check demo resources with utils/assets/sync_packs.py status");
						}
					}
				}
				ImGui::EndMenu();
			}
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("Examples")) {
			// ImGui::MenuItem("Main menu bar", NULL, &[](){});
			ImGui::EndMenu();
		}
		ImGui::EndMainMenuBar();
	}
	if (mParticlesOpen) {
		DrawParticleEditor(mParticlesOpen);
	}
}
#endif
