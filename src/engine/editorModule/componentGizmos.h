#pragma once
#ifdef USE_EDITOR
#include "coreModule/ecs/object.h"
#include "imgui.h"
#include "mathModule/math.h"
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::EDITOR {
// Providers supply absolute scalar edits, using world coordinates for both
// the visible handle and its drag direction. Captures must own initial values.
struct GizmoHandle {
	std::string id {};
	std::string label {};
	MATH::Vector3f position {};
	MATH::Vector3f direction {};
	float value = 0;
	float unitsPerWorld = 1;
	std::function<bool(const ECS::Object&, float)> apply {};
	std::function<void(const ECS::Object&)> restore {};
	ImU32 color = IM_COL32(111, 191, 255, 255);
	std::function<bool(const ECS::Object&)> valid {};
};

struct GizmoCanvas {
	ImDrawList& draw;
	ImVec2 origin {};
	ImVec2 size {};
	MATH::Matrix4f viewProjection {};
	MATH::Vector3f camera {};
	bool selected = false;
	bool screen = false;
	MATH::Matrix4f world {};
	std::function<void(GizmoHandle)> collectHandle {};
	void line(MATH::Vector3f from, MATH::Vector3f to, ImU32 color, float width = 1.3f) const;
	void circle(MATH::Vector3f center, MATH::Vector3f right, MATH::Vector3f up, ImU32 color) const;
	void box(MATH::Vector3f low, MATH::Vector3f high, ImU32 color) const;
	void handle(GizmoHandle handle) const;
};
class ComponentGizmos {
public:
	enum class Visibility { Off, Selected, All };
	ComponentGizmos();
	template <class Component, class Draw> void add(std::string label, Draw draw, Visibility visibility = Visibility::Selected) {
		mProviders.push_back({ std::move(label), visibility, [draw = std::move(draw)](const ECS::Object& object, const GizmoCanvas& canvas) {
								  if (auto component = object.getComponent<Component>()) {
									  auto typedCanvas = canvas;
									  if (canvas.collectHandle) {
										  typedCanvas.collectHandle = [collect = canvas.collectHandle, component](GizmoHandle handle) {
											  auto apply = std::move(handle.apply);
											  auto restore = std::move(handle.restore);
											  const auto matches = [component, valid = std::move(handle.valid)](const ECS::Object& object) {
												  return component && object.getComponent<Component>() == component && (!valid || valid(object));
											  };
											  handle.valid = matches;
											  handle.apply = [apply = std::move(apply), matches](const ECS::Object& object, float value) {
												  return matches(object) && apply && apply(object, value);
											  };
											  if (restore) {
												  handle.restore = [restore = std::move(restore), matches](const ECS::Object& object) {
													  if (matches(object)) {
														  restore(object);
													  }
												  };
											  }
											  collect(std::move(handle));
										  };
									  }
									  draw(*component, typedCanvas);
								  }
							  } });
	}
	void draw(const ECS::Object& object, const GizmoCanvas& canvas, bool editable = false);
	void beginFrame();
	bool interact(SCENE_SYSTEM::Scene& scene, ImDrawList& draw, ImVec2 cursor, bool clicked, bool down, bool allowed, bool cancel, bool hovered);
	void cancel();
	bool active() const {
		return mDrag.has_value();
	}
	void drawSettings();
	Visibility visibility = Visibility::Selected;
	bool outlines = true;
	bool bounds = true;
	bool editHandles = true;

private:
	struct Provider {
		std::string label {};
		Visibility visibility = Visibility::Selected;
		std::function<void(const ECS::Object&, const GizmoCanvas&)> draw {};
	};
	std::vector<Provider> mProviders {};
	struct Candidate {
		int objectId = 0;
		GizmoHandle handle {};
		ImVec2 position {};
		ImVec2 projectionSlope {};
		float relativeW = 0;
		bool visible = false;
	};
	struct Drag {
		Candidate initial {};
		std::weak_ptr<ECS::Object> object {};
		std::weak_ptr<void> scene {};
		std::vector<int> selection {};
		ImVec2 cursor {};
		float lastRequested = 0;
		bool previewed = false;
	};
	std::vector<Candidate> mCandidates {};
	std::optional<Drag> mDrag {};
};
void registerLightGizmos(ComponentGizmos& gizmos);
void registerCameraGizmos(ComponentGizmos& gizmos);
void registerColliderGizmos(ComponentGizmos& gizmos);
void registerParticleGizmos(ComponentGizmos& gizmos);
}
#endif
