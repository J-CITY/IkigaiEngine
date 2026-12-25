#pragma once

#ifdef USE_EDITOR
#include "componentGizmos.h"
#include "imgui.h"
#include "sceneViewCamera.h"

#include "editorModule/imguiHelper/ImGuizmo.h"
#include "mathModule/math.h"
#include <memory>
#include <optional>
#include <vector>

namespace IKIGAI::UI {
class ViewHost;
}
namespace IKIGAI::ECS {
class Object;
}
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::EDITOR {
struct SceneLocalTransform {
	MATH::Vector3f position {};
	MATH::QuaternionF rotation {};
	MATH::Vector3f scale { 1, 1, 1 };
	bool operator==(const SceneLocalTransform&) const = default;
};

class SceneTransformTool {
public:
	struct Viewport {
		ImVec2 origin {};
		ImVec2 size {};
		MATH::Vector2i pixels {};
		bool hovered = false;
		ImGuiViewport* platformViewport = nullptr;
		bool focused = true;
	};
	void draw(SCENE_SYSTEM::Scene& scene, bool previewOwnsClick, const Viewport* editorViewport = nullptr, bool shortcuts = false);
	bool active() const;
	bool capturesMouse() const;
	void cancelComponentGesture();
	void registerView(UI::ViewHost& host);
	enum class Pivot { Active, Center };
	Pivot pivot = Pivot::Active;
	ComponentGizmos components {};
	bool enabled = false;
	bool showMarkers = true;

private:
	SceneViewCamera mCamera;
	struct Marquee {
		ImVec2 start {};
		bool toggle = false;
		bool extend = false;
		bool dragging = false;
	};
	std::optional<Marquee> mMarquee {};
	enum class Gesture { None, Surface, Gizmo };
	void finish(bool cancel);
	struct GroupTarget {
		std::weak_ptr<ECS::Object> object {};
		std::weak_ptr<ECS::Object> parent {};
		SceneLocalTransform before {};
		MATH::Matrix4f world {};
		MATH::Matrix4f parentWorld {};
	};
	std::vector<GroupTarget> mGroup {};
	void begin(const std::shared_ptr<ECS::Object>& object, Gesture type, const std::vector<std::shared_ptr<ECS::Object>>& roots,
		const MATH::Matrix4f& handle);
	bool updateGroup(const MATH::Matrix4f& handle);
	MATH::Matrix4f mInitialHandle {};
	MATH::Matrix4f mHandle {};
	std::string mWarning {};
	UI::ViewHost* mHost = nullptr;
	SCENE_SYSTEM::Scene* mPanelScene = nullptr;
	bool mAllowScale = true;
	std::string mSelectionInfo {};
	bool showPanel(SCENE_SYSTEM::Scene& scene);
	void drawSettings();
	float& snapStep();
	std::weak_ptr<ECS::Object> mObject {};
	std::weak_ptr<ECS::Object> mParent {};
	std::weak_ptr<void> mScene {};
	MATH::Vector3f mAnchor {};
	MATH::Vector3f mPlaneNormal {};
	MATH::Vector3f mWorldStart {};
	ImVec2 mSurfacePress {};
	ImGuizmo::OPERATION mOperation = ImGuizmo::TRANSLATE;
	ImGuizmo::MODE mSpace = ImGuizmo::WORLD;
	Gesture mGesture = Gesture::None;
	bool mSnap = false;
	float mMoveStep = 0.5f;
	float mRotateStep = 15.0f;
	float mScaleStep = 0.1f;
	bool mSurfaceMoved = false;
	bool mWaitForRelease = false;
};
}
#endif
