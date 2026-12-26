#include "menuBar.h"
#include "captureModule/screenshot.h"
#include "prefabEditor.h"
#ifdef USE_EDITOR
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "renderModule/backends/driverFactory.h"
#include "renderModule/backends/interface/driverInterface.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/sceneManager.h"
#include "taskModule/taskSystem.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include <unordered_set>
#include <vector>

using namespace IKIGAI::EDITOR;

struct IKIGAI::EDITOR::DemoCatalog {
	struct Entry {
		std::string label {};
		std::string scene {};
		bool enabled = false;
		bool installed = false;
		bool rayTracing = false;
	};
	std::vector<Entry> entries {};
	std::string error {};
};

namespace {
constexpr auto CatalogPath = "/ui/demo-scenes.json";

struct DemoDescriptor {
	std::string label {};
	std::string scene {};
	std::string requiredAsset {};
	std::string feature {};
	std::string rtPipeline {};

	template <class Context> static void serde(Context& context, DemoDescriptor& value) {
		using Self = DemoDescriptor;
		serde::serde_struct(context, value)
			.field(&Self::label, "Label")
			.field(&Self::scene, "Scene")
			.field(&Self::requiredAsset, "RequiredAsset", serde::attribute::default_ { std::string {} })
			.field(&Self::feature, "Feature", serde::attribute::default_ { std::string {} })
			.field(&Self::rtPipeline, "RtPipeline", serde::attribute::default_ { std::string {} });
	}
};

struct CatalogDescriptor {
	std::vector<DemoDescriptor> demos {};

	template <class Context> static void serde(Context& context, CatalogDescriptor& value) {
		serde::serde_struct(context, value).field(&CatalogDescriptor::demos, "Demos");
	}
};

enum class Availability { Hidden, Disabled, Enabled };

Availability resolveFeature(const std::string& feature) {
	if (feature.empty()) {
		return Availability::Enabled;
	}
	if (feature == "AI") {
		return USE_AI ? Availability::Enabled : Availability::Hidden;
	}
	if (feature == "Lua") {
		return USE_LUA ? Availability::Enabled : Availability::Disabled;
	}
	if (feature == "IkigaiScript") {
		return USE_IKIGAI_SCRIPT ? Availability::Enabled : Availability::Disabled;
	}
	if (feature == "Physics2D") {
		return USE_PHYSICS_2D ? Availability::Enabled : Availability::Disabled;
	}
	if (feature == "Physics3D") {
		return USE_PHYSICS_3D ? Availability::Enabled : Availability::Disabled;
	}
	throw std::runtime_error("Unknown Feature: " + feature);
}

std::string virtualPath(const std::string& path, const char* field) {
	if (!path.starts_with('/') || path == "/" || IKIGAI::RESOURCES::FileSystem::normalizePath(path) != path) {
		throw std::runtime_error(std::string("Invalid ") + field + ": " + path);
	}
	return path;
}

std::vector<DemoCatalog::Entry> scanDemos(IKIGAI::RESOURCES::FileSystem& content, std::stop_token stop) {
	auto file = content.getFile(CatalogPath);
	if (!file || !file->isValid()) {
		throw std::runtime_error("Cannot open catalog");
	}
	const auto catalog = IKIGAI::DATA::readDescriptor<CatalogDescriptor>(nlohmann::json::parse(file->readStr()));
	std::vector<DemoCatalog::Entry> entries;
	std::unordered_set<std::string> labels;
	for (const auto& demo : catalog.demos) {
		if (stop.stop_requested()) {
			return {};
		}
		if (demo.label.find_first_not_of(" \t\r\n") == std::string::npos || demo.label.find('\0') != std::string::npos
			|| !labels.insert(demo.label).second) {
			throw std::runtime_error("Empty or duplicate Label: " + demo.label);
		}
		const auto scene = virtualPath(demo.scene, "Scene");
		if (!scene.ends_with(".json") || scene.ends_with(".prefab.json")) {
			throw std::runtime_error("Expected a scene JSON: " + scene);
		}
		if (!demo.requiredAsset.empty()) {
			virtualPath(demo.requiredAsset, "RequiredAsset");
		}
		const bool rayTracing = !demo.rtPipeline.empty();
		if (rayTracing && !virtualPath(demo.rtPipeline, "RtPipeline").ends_with(".json")) {
			throw std::runtime_error("Expected a pipeline JSON: " + demo.rtPipeline);
		}
		const auto feature = resolveFeature(demo.feature);
		if (feature == Availability::Hidden) {
			continue;
		}
		const bool enabled = feature == Availability::Enabled;
		const bool installed = enabled && content.isFileExist(scene) && (demo.requiredAsset.empty() || content.isFileExist(demo.requiredAsset))
			&& (!rayTracing || content.isFileExist(demo.rtPipeline));
		entries.push_back({ demo.label, scene, enabled, installed, rayTracing });
	}
	return entries;
}
}

void MenuBar::updateDemoAvailability(bool opened) {
	auto& content = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
	const auto generation = content.generation();
	if (mContentGeneration != generation) {
		mCatalog.reset();
	}
	if (mScan) {
		if (!mScan->ready()) {
			return;
		}
		if (mScan->get().Outcome == TASK::BackgroundOutcome::Succeeded && mContentGeneration == generation) {
			mCatalog = std::move(mPending);
		}
		else {
			mContentGeneration.reset();
		}
		mScan.reset();
		mPending.reset();
	}
	if (!opened && mContentGeneration == generation) {
		return;
	}
	// The worker owns its result and never accesses the menu or the rendering driver.
	const auto* driver = RENDER::DriverInterface::Get();
	mRayTracingAvailable = driver && driver->rayTracingCapabilities().Pipeline && !RENDER::HasCliRenderPipelineOverride();
	auto result = std::make_shared<DemoCatalog>();
	auto scan = [&content, result](std::stop_token stop) {
		try {
			result->entries = scanDemos(content, stop);
		} catch (const std::exception& error) {
			result->error = std::string(CatalogPath) + ": " + error.what();
		}
	};
	auto& tasks = RESOURCES::ServiceManager::Get<TASK::TaskSystem>();
	if (tasks.isIoReady()) {
		auto ticket = tasks.dispatchIo("Check demo scenes", scan);
		if (!ticket.accepted()) {
			mContentGeneration.reset();
			return;
		}
		mScan = std::move(ticket);
		mPending = std::move(result);
	}
	else {
		scan({});
		mCatalog = std::move(result);
	}
	mContentGeneration = generation;
}

void MenuBar::cancel() {
	mDialog = Dialog::None;
	mAction = Action::None;
	mSaveRequested = false;
	mError.clear();
	mNextScene.clear();
}

void MenuBar::requestClose() {
	if (mAction == Action::Close) {
		return;
	}
	cancel();
	mAction = Action::Close;
	confirmReplacement();
}

void MenuBar::requestNew() {
	cancel();
	mAction = Action::New;
	confirmReplacement();
}

void MenuBar::requestOpen(std::string path) {
	cancel();
	mAction = Action::Open;
	if (path.empty()) {
		mPath = "/scenes/";
		mDialog = Dialog::Open;
	}
	else {
		mNextScene = std::move(path);
		confirmReplacement();
	}
}

void MenuBar::confirmReplacement() {
	mDialog = EditorRender::GlobalState.mCommandHistory.dirty() ? Dialog::Unsaved : Dialog::None;
}

void MenuBar::requestSave(bool saveAs) {
	auto current = PREFABS::Manager().getCurrentSceneSourcePath();
	if (saveAs || current.empty()) {
		mPath = "/scenes/untitled.json";
		mDialog = Dialog::SaveAs;
	}
	else {
		mSaveRequested = true;
	}
}

void MenuBar::save(const std::string& path) {
	if (beforeSceneWrite) {
		beforeSceneWrite();
	}
	auto& manager = PREFABS::Manager();
	manager.saveToFile(path);
	if (path != manager.getCurrentSceneSourcePath()) {
		manager.setCurrentSceneSourcePath(path);
	}
	EditorRender::GlobalState.mCommandHistory.markSaved();
	mDialog = Dialog::None;
}

void MenuBar::replaceScene() {
	if (beforeSceneWrite) {
		beforeSceneWrite();
	}
	auto& manager = PREFABS::Manager();
	if (mAction == Action::New) {
		manager.loadEmptyScene();
		auto camera = manager.getCurrentScene().createObject("Main Camera");
		camera->getComponent<ECS::TransformComponent>()->setLocalPosition({ 0.f, 0.f, 5.f });
		camera->addComponent<ECS::CameraComponent>();
	}
	else if (mAction == Action::Open) {
		auto path = RESOURCES::FileSystem::normalizePath(mNextScene);
		if (!path.ends_with(".json") || path.ends_with(".prefab.json")
			|| !RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().isFileExist(path)) {
			throw std::runtime_error("Choose an existing JSON scene in the virtual file system");
		}
		mLoad = manager.loadFromFileAsync(path);
	}
	cancel();
}

// Run only after all panels release their references to the scene being replaced.
bool MenuBar::finishFrame(bool sceneShortcuts) {
	auto& manager = PREFABS::Manager();
	if (manager.isEditingLocked()) {
		return false;
	}
	if (mLoad && mLoad.done()) {
		if (mLoad.status() == SCENE_SYSTEM::SceneLoadStatus::Failed) {
			mError = mLoad.error();
			mDialog = Dialog::Error;
		}
		mLoad = {};
	}
	if (sceneShortcuts && mDialog == Dialog::None && !ImGui::GetIO().WantTextInput && ImGui::GetIO().KeyCtrl
		&& ImGui::IsKeyPressed(ImGuiKey_S, false)) {
		requestSave(ImGui::GetIO().KeyShift);
	}
	if (std::exchange(mSaveRequested, false)) {
		try {
			save(manager.getCurrentSceneSourcePath());
		} catch (const std::exception& e) {
			mError = e.what();
			mDialog = Dialog::Error;
		}
	}
	if (mDialog != Dialog::None) {
		constexpr auto popup = "Scene file";
		if (!ImGui::IsPopupOpen(popup)) {
			ImGui::OpenPopup(popup);
		}
		if (ImGui::BeginPopupModal(popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			try {
				if (mDialog == Dialog::Unsaved) {
					ImGui::TextUnformatted(mAction == Action::Close ? "Save changes before closing?" : "Save changes before switching scenes?");
					if (ImGui::Button("Save")) {
						if (manager.getCurrentSceneSourcePath().empty()) {
							requestSave(true);
						}
						else {
							save(manager.getCurrentSceneSourcePath());
						}
					}
					ImGui::SameLine();
					if (ImGui::Button("Discard")) {
						mDialog = Dialog::None;
					}
				}
				else if (mDialog == Dialog::Overwrite) {
					ImGui::Text("Replace %s?", mPath.c_str());
					if (ImGui::Button("Replace")) {
						save(mPath);
					}
					ImGui::SameLine();
					if (ImGui::Button("Back")) {
						mDialog = Dialog::SaveAs;
					}
				}
				else if (mDialog == Dialog::Open || mDialog == Dialog::SaveAs) {
					const bool open = mDialog == Dialog::Open;
					ImGui::TextUnformatted(open ? "Open scene (VFS path)" : "Save scene as (/scenes/*.json)");
					ImGui::SetNextItemWidth(420);
					const bool enter = ImGui::InputText("##path", &mPath, ImGuiInputTextFlags_EnterReturnsTrue);
					if (ImGui::Button(open ? "Open" : "Save As") || enter) {
						auto path = RESOURCES::FileSystem::normalizePath(mPath);
						if (!path.ends_with(".json") || path.ends_with(".prefab.json") || (!open && !path.starts_with("/scenes/"))) {
							throw std::runtime_error("Expected a scene path such as /scenes/room.json");
						}
						auto& fs = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
						if (open) {
							if (!fs.isFileExist(path)) {
								throw std::runtime_error("Scene does not exist");
							}
							requestOpen(path);
						}
						else if (fs.isFileExist(path)) {
							mPath = path;
							mDialog = Dialog::Overwrite;
						}
						else {
							save(path);
						}
					}
				}
			} catch (const std::exception& e) {
				mError = e.what();
			}
			if (!mError.empty()) {
				ImGui::TextWrapped("%s", mError.c_str());
			}
			if (mDialog != Dialog::Error) {
				ImGui::SameLine();
			}
			if (ImGui::Button(mDialog == Dialog::Error ? "Close" : "Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
				cancel();
			}
			if (mDialog == Dialog::None) {
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
	}
	if (mAction != Action::None && mDialog == Dialog::None) {
		if (mAction == Action::Close) {
			cancel();
			return true;
		}
		try {
			replaceScene();
		} catch (const std::exception& e) {
			cancel();
			mError = e.what();
			mDialog = Dialog::Error;
		}
	}
	return false;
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
			if (ImGui::MenuItem("Particle Editor") && showParticles) {
				showParticles();
			}
			if (ImGui::MenuItem("New Scene")) {
				requestNew();
			}
			if (ImGui::MenuItem("Open Scene...")) {
				requestOpen();
			}
			if (ImGui::MenuItem("Save Scene", "Ctrl+S")) {
				requestSave();
			}
			if (ImGui::MenuItem("Save Scene As...", "Ctrl+Shift+S")) {
				requestSave(true);
			}
			// Keep long menus inside the editor. ImGui adds a scrollbar when needed.
			ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
			if (ImGui::BeginMenu("Scenes")) {
				auto& manager = RESOURCES::ServiceManager::Get<SCENE_SYSTEM::SceneManager>();
				const auto current = manager.getCurrentSceneSourcePath();
				const bool canLoad = !manager.isEditingLocked();
				updateDemoAvailability(ImGui::IsWindowAppearing());
				if (!mCatalog) {
					ImGui::TextDisabled("Loading demo scenes...");
				}
				else if (!mCatalog->error.empty()) {
					ImGui::TextWrapped("%s", mCatalog->error.c_str());
				}
				else {
					for (const auto& entry : mCatalog->entries) {
						const bool available = entry.installed && (!entry.rayTracing || mRayTracingAvailable);
						const bool selected = current == entry.scene || current == entry.scene.substr(1);
						if (ImGui::MenuItem(entry.label.c_str(), nullptr, selected, available && canLoad)) {
							requestOpen(entry.scene);
						}
						if (!available && entry.enabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
							if (entry.rayTracing && !mRayTracingAvailable) {
								ImGui::SetTooltip("Requires hardware ray tracing and no --pipeline override");
							}
							else if (entry.rayTracing) {
								ImGui::SetTooltip(
									"Build the installed cutscenes with utils/assets/build_cutscene_profiles.py --activate --rt-reflections");
							}
							else {
								ImGui::SetTooltip("Check demo resources with utils/assets/sync_packs.py status");
							}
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
}
#endif
