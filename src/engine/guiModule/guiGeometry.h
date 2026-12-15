#pragma once

#include "guiMask.h"
#include "mathModule/math.h"

#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace IKIGAI::ECS {
class Object;
class ClipComponent;
}

namespace IKIGAI::GUI {

struct CanvasGeometry {
	MATH::Matrix4f correction = MATH::Matrix4f::Identity;
	int layer = 0;
	int order = 0;
	bool worldSpace = false;
#ifdef OCULUS
	bool menu = false;
	bool hidden = false;
#endif
	bool depthTest = true;
	float dpi = 1.f;
};

struct ClipPlane {
	MATH::Vector3f normal {};
	float offset = 0;
	float distance(MATH::Vector3f point) const;
};
// Borrowed only while preparing a draw. The two affine rows map world/screen positions to normalized mask UV.
struct DrawClip {
	ClipPlane u {};
	ClipPlane v {};
	MATH::Vector2f size {};
	const ECS::ClipComponent* source = nullptr;
};
using ClipTriangle = std::array<ClipPlane, 3>;
struct AlphaClip {
	ClipPlane u {};
	ClipPlane v {};
	std::shared_ptr<const AlphaImage> image {};
	float threshold = 0;
};
struct CurveClip {
	ClipPlane u {};
	ClipPlane v {};
	MATH::Vector2f size {};
	MATH::Vector2f core {};
	MATH::Vector2f radii {};
};
struct ClipBounds {
	MATH::Vector2f minimum {};
	MATH::Vector2f maximum {};
	bool clipped = false;
	std::vector<ClipPlane> planes {};
	// Triangles within a contour form a union. Ancestor contours intersect.
	std::vector<std::vector<ClipTriangle>> contours {};
	std::vector<AlphaClip> masks {};
	std::vector<CurveClip> curves {};

	bool empty() const;
	bool contains(MATH::Vector2f point) const;
	bool containsWorld(MATH::Vector3f point) const;
};

void validateClipPolygon(std::span<const MATH::Vector2f> points);
struct Ray {
	MATH::Vector3f origin {};
	MATH::Vector3f delta {};
};
struct RayHit {
	MATH::Vector2f local {};
	MATH::Vector3f point {};
	float fraction = 0;
};
struct PointerView {
	MATH::Vector2f viewport {};
	MATH::Matrix4f projection = MATH::Matrix4f::Identity;
	MATH::Matrix4f inverse = MATH::Matrix4f::Identity;
	bool valid = false;
	void setCamera(const MATH::Matrix4f& viewProjection);
	std::optional<Ray> ray(MATH::Vector2f pixel) const;
	std::optional<MATH::Vector2f> project(MATH::Vector3f point) const;
};
std::optional<RayHit> intersectPanel(const MATH::Matrix4f& matrix, const Ray& ray);

CanvasGeometry canvasGeometry(const ECS::Object& object);
std::optional<MATH::Vector2f> layoutSize(const ECS::Object& object);
std::pair<int, std::int64_t> drawOrder(const ECS::Object& object, const CanvasGeometry& canvas);
// A camera projects world-space clips. Screen-space clips use the same pixel coordinates as pointer events.
ClipBounds clipBounds(
	const ECS::Object& object, MATH::Vector2f viewport, const MATH::Matrix4f* camera = nullptr, std::vector<DrawClip>* drawClips = nullptr);
ClipBounds meshClipBounds(const ECS::Object& object, MATH::Vector2f viewport, const MATH::Matrix4f* camera);
std::optional<MATH::Vector2f> localPoint(const MATH::Matrix4f& matrix, MATH::Vector2f point);
}
