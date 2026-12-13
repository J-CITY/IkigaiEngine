#include "menuBar.h"
#include "captureModule/screenshot.h"
#include "prefabEditor.h"
#ifdef USE_EDITOR
#include "imgui.h"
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
};
constexpr OptionalDemo optionalDemos[] {
	{ "VFX - Flame, Smoke, Explosion and Lightning", VfxDemoPath },
	{ "Destruction City", "/scenes/destruction-city.json", "/models/city/road-0.glb", USE_PHYSICS_3D },
	{ "Spruce Impostor", "/scenes/spruce-impostor.json", nullptr, USE_IKIGAI_SCRIPT },
	{ "Spruce Forest LOD", "/scenes/spruce-forest.json" },
	{ "Summer Meadow", "/scenes/summer-meadow.json", "/textures/meadow/birch/birch.frames.json" },
	{ "Sponza - Light Shafts", SponzaLightShaftsPath, "/models/sponza/sponza.obj", USE_IKIGAI_SCRIPT },
	{ "Directional Sprite", DirectionalSpritePath, nullptr, USE_IKIGAI_SCRIPT },
	{ "Layered Spine", LayeredSpinePath },
	{ "Spineboy - Animation Mixer", SpineboyMixerPath, nullptr, USE_IKIGAI_SCRIPT },
	{ "Spineboy - State Graph", SpineboyGraphPath },
	{ "Directional Rig", DirectionalRigPath },
	{ "Directional Spine", DirectionalSpinePath },
	{ "Lumen-style - Screen Probe GI", ScreenProbeRoomPath },
	{ "Nanite-style - Virtual Geometry", VirtualGeometryGalleryPath },
	{ "Fur - Rabbit", FurRabbitPath },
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
	auto result = std::make_shared<std::vector<bool>>(std::size(optionalDemos), false);
	auto scan = [&content, result](std::stop_token stop) {
		for (size_t i = 0; i < std::size(optionalDemos) && !stop.stop_requested(); ++i) {
			const auto& demo = optionalDemos[i];
			(*result)[i] = demo.enabled && content.isFileExist(demo.scene) && (!demo.requiredAsset || content.isFileExist(demo.requiredAsset));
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
				demo("Rocket Lander", "/scenes/rocket-lander.json", USE_LUA);
				demo("Ragdoll", "/scenes/ragdoll-demo.json", USE_PHYSICS_3D);
				demo("Environment - Landscape and Weather", "/scenes/environment-demo.json");
				demo("Drifting Boat", "/scenes/drifting-boat.json", USE_PHYSICS_3D);
				demo("Vehicle proving ground", "/scenes/vehicle-proving-ground.json", USE_PHYSICS_3D);
				demo("3D Physics", "/scenes/physics-3d-demo.json", USE_PHYSICS_3D);
				demo("Destruction Playground", "/scenes/destruction-playground.json", USE_PHYSICS_3D);
				demo("Layered Materials", "/scenes/layered-materials.json");
				demo("Layered Materials - Weathered Car", "/scenes/weathered-car.json");
				demo("Facial Expressions", "/scenes/facial-expressions.json");
				demo("2D Physics", "/scenes/physics-2d-demo.json", USE_PHYSICS_2D);
				demo("2D Cloth - Wind", Cloth2DPath, USE_PHYSICS_2D);
				demo("3D Cloth - Wind", Cloth3DPath, USE_PHYSICS_3D);
				demo("3D Soft Body", SoftBodyPath, USE_PHYSICS_3D);
				demo("Voxel Landscape", "/scenes/voxel-coast.json");
				demo("GUI - Widget Playground", "/scenes/gui-widgets.json");
				demo("GUI - Widgets and Curves", "/scenes/gui-demo.json");
				demo("Particles - 2D and 3D", "/scenes/particles-demo.json");
				demo("Particles - Events", ParticleEventPath);
				for (size_t i = 0; i < std::size(optionalDemos); ++i) {
					const auto& entry = optionalDemos[i];
					demo(entry.label, entry.scene, !mAvailable.empty() && mAvailable[i]);
				}
				ImGui::Separator();
#if USE_PHYSICS_3D
				demo("Third Person - Parkour Playground", "/third-person-traversal-demo.json");
#endif
				demo("Pica Pica - Hybrid PBR", "/scenes/pica-pica-demo.json");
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
}
#endif
