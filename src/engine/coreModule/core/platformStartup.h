#pragma once
#include "cameraUiBindings.h"
#include <functional>
#include <memory>

namespace IKIGAI::ECS {
class SystemManager;
}

// Native process and Android app pointers without including a platform SDK.
// android_app stays incomplete; only the platform .cpp includes the real header.
struct android_app;

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::RESOURCES {
class FileSystem;
}
namespace IKIGAI::CORE {
struct GameModule {
	const char* initialScene = nullptr;
	void (*mountContent)(RESOURCES::FileSystem&) = nullptr;
	void (*update)(SCENE_SYSTEM::Scene&, double) = nullptr;
	std::function<void(ECS::SystemManager&)> registerSystems;
	bool showDefaultViews = true;
};
class EditorFrontend;
using CreateEditorFrontend = std::unique_ptr<EditorFrontend> (*)();

struct PlatformStartup {
	void* nativeInstance = nullptr;
	android_app* android = nullptr;
	CreateEditorFrontend createEditor = nullptr;
	GameModule game {};
#if USE_JSON_VIEWS && !defined(OCULUS)
	CameraEditing cameraEditing {};
#endif
};
}
