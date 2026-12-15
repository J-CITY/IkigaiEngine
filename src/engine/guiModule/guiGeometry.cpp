#include "guiGeometry.h"

#include "coreModule/ecs/object.h"
#include "coreModule/gui/components/flexLayoutComponent.h"
#include "coreModule/gui/components/guiWidgetComponents.h"
#include "coreModule/gui/components/spriteComponent.h"
#include "coreModule/gui/components/vectorComponents.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::GUI {

namespace {
	template <class T> const T* component(const ECS::Object& object) {
		return std::as_const(*object.getWorld().getComponentManager()).tryGetComponent<T>(object.getID());
	}

	const FlexBox* childBox(const ECS::Object& parent, const ECS::Object& child) {
		if (auto layout = component<ECS::FlexLayoutComponent>(parent); layout && layout->arranged) {
			const auto it = layout->boxes.find(child.getID());
			if (it != layout->boxes.end()) {
				return &it->second;
			}
		}
		return nullptr;
	}
}

std::optional<MATH::Vector2f> layoutSize(const ECS::Object& object) {
	if (const auto parent = object.getParent()) {
		if (auto box = childBox(*parent, object)) {
			return box->size;
		}
	}
	if (auto layout = component<ECS::FlexLayoutComponent>(object); layout && layout->arranged) {
		return layout->viewportSize;
	}
	return {};
}

CanvasGeometry canvasGeometry(const ECS::Object& object) {
	CanvasGeometry result;
	// Layout and scrolling are offsets in the parent's coordinates. Keep the authored
	// transform available for animation, including on descendants of a flex item.
	MATH::Vector3f offset {};
	MATH::Vector3f canvasOffset {};
	bool foundCanvas = false;
#ifdef OCULUS
	const ECS::VectorCanvasComponent* menu = nullptr;
#endif
	MATH::Vector3f worldAdjustment {};
	for (auto ancestor = &object; ancestor; ancestor = ancestor->getParent().get()) {
		if (const auto parent = ancestor->getParent()) {
			MATH::Vector2f local {};
			const auto* box = childBox(*parent, *ancestor);
			if (box) {
				local = box->position;
			}
			if (const auto* scroll = component<ECS::ScrollViewComponent>(*parent);
				scroll && scroll->scrolls(*ancestor) && (box || component<ECS::FlexLayoutComponent>(*ancestor))) {
				local -= scroll->offset();
			}
			if (local.x != 0 || local.y != 0) {
				const auto& parentMatrix = parent->getTransform()->getWorldMatrix();
				auto delta = parentMatrix * MATH::Vector4f(local.x, local.y, 0, 0);
				if (!foundCanvas && !component<ECS::VectorCanvasComponent>(*ancestor)) {
					offset += MATH::Vector3f(delta.x, delta.y, delta.z);
					// The nearest canvas determines the sign of layout Y once we reach it.
					auto flip = parentMatrix * MATH::Vector4f(0, -2 * local.y, 0, 0);
					worldAdjustment += MATH::Vector3f(flip.x, flip.y, flip.z);
				}
				else {
					canvasOffset += MATH::Vector3f(delta.x, delta.y, delta.z);
				}
			}
		}
		auto canvas = foundCanvas ? nullptr : component<ECS::VectorCanvasComponent>(*ancestor);
		if (!canvas) {
			continue;
		}
		foundCanvas = true;
#ifdef OCULUS
		if (canvas->XrMenuSize.x > 0) {
			menu = canvas;
		}
#endif
		result.worldSpace = canvas->WorldSpace;
		result.depthTest = canvas->DepthTest;
		result.layer = canvas->SortingLayer;
		result.order = canvas->Order;
		if (canvas->DpiScale != 1.f) {
			const auto& root = ancestor->getTransform()->getWorldMatrix();
			const float dpi = result.dpi = std::clamp(canvas->DpiScale, .01f, 100.f);
			if (result.worldSpace) {
				if (MATH::Matrix4f::Determinant(root) != 0.f) {
					auto scale = MATH::Matrix4f::Identity;
					scale(0, 0) = scale(1, 1) = dpi;
					result.correction = root * scale * MATH::Matrix4f::Inverse(root);
				}
			}
			else {
				// Scale in the screen plane around the canvas origin, including for a zero Z scale.
				result.correction(0, 0) = result.correction(1, 1) = dpi;
				result.correction(0, 3) = root.getData()[3] * (1.f - dpi);
				result.correction(1, 3) = root.getData()[7] * (1.f - dpi);
			}
		}
	}
	if (result.worldSpace) {
		offset += worldAdjustment;
	}
	if (offset.x != 0 || offset.y != 0 || offset.z != 0) {
		result.correction *= MATH::Matrix4f::Translation(offset);
	}
	result.correction(0, 3) += canvasOffset.x;
	result.correction(1, 3) += canvasOffset.y;
	result.correction(2, 3) += canvasOffset.z;
#ifdef OCULUS
	if (menu) {
		result.menu = true;
		result.hidden = !menu->xrMenuOpen;
		result.worldSpace = true;
		const auto& local = object.getTransform()->getWorldMatrix();
		if (MATH::Matrix4f::Determinant(local) == 0.f) {
			result.hidden = true;
		}
		if (!result.hidden) {
			// World widgets invert local Y. Undo that inversion before projecting the original screen layout.
			result.correction
				= menu->xrPlacement * result.correction * local * MATH::Matrix4f::Scaling({ 1, -1, 1 }) * MATH::Matrix4f::Inverse(local);
		}
	}
#endif
	return result;
}

std::pair<int, std::int64_t> drawOrder(const ECS::Object& object, const CanvasGeometry& canvas) {
	std::int64_t order = canvas.order;
	if (auto shape = object.getComponent<ECS::VectorShapeComponent>()) {
		order += shape->Order;
	}
	else if (auto path = object.getComponent<ECS::VectorPathComponent>()) {
		order += path->Order;
	}
	else if (auto text = object.getComponent<ECS::SdfTextComponent>()) {
		order += text->Order;
	}
	return { canvas.layer, order };
}

float ClipPlane::distance(MATH::Vector3f point) const {
	return normal.dot(point) + offset;
}
bool ClipBounds::empty() const {
	return !(maximum.x > minimum.x && maximum.y > minimum.y);
}

bool ClipBounds::containsWorld(MATH::Vector3f point) const {
	const auto inside = [&](const ClipPlane& plane) { return plane.distance(point) >= 0; };
	if (empty() || !std::all_of(planes.begin(), planes.end(), inside)) {
		return false;
	}
	for (const auto& group : contours) {
		if (!std::any_of(group.begin(), group.end(), [&](const auto& tri) {
				return std::all_of(tri.begin(), tri.end(), [&](const auto& plane) { return plane.distance(point) >= -1.e-6f; });
			})) {
			return false;
		}
	}
	for (const auto& curve : curves) {
		const float dx = std::abs(curve.u.distance(point) - .5f) * curve.size.x;
		const float dy = std::abs(curve.v.distance(point) - .5f) * curve.size.y;
		const float x = std::max(dx - curve.core.x, 0.f) / curve.radii.x;
		const float y = std::max(dy - curve.core.y, 0.f) / curve.radii.y;
		if (x * x + y * y > 1.f) {
			return false;
		}
	}
	for (const auto& mask : masks) {
		const auto opacity = mask.image->opacity({ mask.u.distance(point), mask.v.distance(point) });
		if (opacity <= 0 || opacity < mask.threshold) {
			return false;
		}
	}
	return true;
}
bool ClipBounds::contains(MATH::Vector2f point) const {
	return point.x >= minimum.x && point.y >= minimum.y && point.x < maximum.x && point.y < maximum.y && containsWorld({ point.x, point.y, 0 });
}

void validateClipPolygon(std::span<const MATH::Vector2f> points) {
	triangulateClipPolygon(points);
}

namespace {
	using Shape = ECS::ClipComponent::Shape;
	std::vector<MATH::Vector2f> contour(const ECS::ClipComponent& clip, MATH::Vector2f size) {
		const float r = std::min(size.x, size.y) * .5f;
		if (clip.mShape == Shape::Rectangle || clip.mShape == Shape::Alpha || (clip.mShape == Shape::RoundedRectangle && clip.mRadius <= 0)) {
			return { { 0, 0 }, { size.x, 0 }, size, { 0, size.y } };
		}
		std::vector<MATH::Vector2f> points;
		if (clip.mShape == Shape::Polygon) {
			for (auto p : clip.mPoints) {
				points.push_back({ p.x * size.x, p.y * size.y });
			}
			return points;
		}
		constexpr int segments = 12;
		const bool rounded = clip.mShape == Shape::RoundedRectangle;
		const auto radius = clip.mShape == Shape::Ellipse ? size * .5f : MATH::Vector2f(rounded ? std::min(clip.mRadius, r) : r);
		points.reserve(4 * (segments + 1));
		for (int corner = 0; corner < 4; ++corner) {
			auto center = size * .5f;
			if (rounded) {
				center = { corner < 2 ? size.x - radius.x : radius.x, corner == 1 || corner == 2 ? size.y - radius.y : radius.y };
			}
			// At the maximum radius adjacent arcs share an endpoint. Emit it only once.
			const bool straightEdge = rounded && (corner % 2 == 0 ? size.y > 2.f * radius.y : size.x > 2.f * radius.x);
			for (int i = 0; i < segments + int(straightEdge); ++i) {
				const float angle = (corner - 1 + float(i) / segments) * 1.57079632679f;
				points.push_back(center + MATH::Vector2f(std::cos(angle) * radius.x, std::sin(angle) * radius.y));
			}
		}
		return points;
	}
}
static ClipBounds collectClips(
	const ECS::Object& object, MATH::Vector2f viewport, const MATH::Matrix4f* camera, std::vector<DrawClip>* drawClips, bool tessellate) {
	if (drawClips) {
		drawClips->clear();
	}
	ClipBounds result { {}, viewport, false };
	for (auto ancestor = &object; ancestor; ancestor = ancestor->getParent().get()) {
		auto clip = ancestor->getComponent<ECS::ClipComponent>();
		if (!clip) {
			continue;
		}
		result.clipped = true;
		const auto canvas = canvasGeometry(*ancestor);
		const bool world = camera || canvas.worldSpace;
		const auto matrix = canvas.correction * ancestor->getTransform()->getWorldMatrix();
		const auto size = layoutSize(*ancestor).value_or(MATH::Vector2f(clip->mWidth, clip->mHeight));
		if (!(size.x > 0 && size.y > 0)) {
			return {};
		}
		auto transform = [&](MATH::Vector2f p) {
			auto v = matrix * MATH::Vector4f(p.x, world ? -p.y : p.y, 0, 1);
			return MATH::Vector3f(v.x, v.y, world ? v.z : 0.f);
		};
		auto restrictBounds = [&](MATH::Vector2f low, MATH::Vector2f high) {
			result.minimum.x = std::max(result.minimum.x, low.x);
			result.minimum.y = std::max(result.minimum.y, low.y);
			result.maximum.x = std::min(result.maximum.x, high.x);
			result.maximum.y = std::min(result.maximum.y, high.y);
		};
		const auto* data = matrix.getData();
		if (!world && clip->mShape == Shape::Rectangle && data[1] == 0 && data[4] == 0) {
			auto a = transform({});
			auto b = transform(size);
			restrictBounds({ std::min(a.x, b.x), std::min(a.y, b.y) }, { std::max(a.x, b.x), std::max(a.y, b.y) });
			continue;
		}
		// Dual axes map a screen or world point back to normalized clip coordinates, including under shear.
		const auto origin = transform({});
		const auto x = transform({ size.x, 0 }) - origin;
		const auto y = transform({ 0, size.y }) - origin;
		const auto normal = x.cross(y);
		const float det = normal.dot(normal);
		if (!(det > 0.f) || !std::isfinite(det)) {
			return {};
		}
		const auto u = y.cross(normal) / det;
		const auto v = normal.cross(x) / det;
		const ClipPlane axisU { u, -u.dot(origin) };
		const ClipPlane axisV { v, -v.dot(origin) };
		// A controller has no single eye projection. A mask crossing the eye cannot be bounded by projecting its corners.
		MATH::Vector2f low { INFINITY, INFINITY };
		MATH::Vector2f high { -INFINITY, -INFINITY };
		bool projectable = !world || camera;
		for (auto point : { origin, origin + x, origin + y, origin + x + y }) {
			if (camera) {
				const auto p = *camera * MATH::Vector4f(point.x, point.y, point.z, 1);
				if (p.w <= 1.e-5f) {
					projectable = false;
					break;
				}
				point.x = (p.x / p.w * .5f + .5f) * viewport.x;
				point.y = (.5f - p.y / p.w * .5f) * viewport.y;
			}
			low.x = std::min(low.x, point.x);
			low.y = std::min(low.y, point.y);
			high.x = std::max(high.x, point.x);
			high.y = std::max(high.y, point.y);
		}
		if (projectable) {
			restrictBounds(low, high);
		}
		if (drawClips) {
			drawClips->push_back({ axisU, axisV, size, clip.get() });
			continue;
		}
		const auto shape = clip->mShape;
		const bool curved = shape == Shape::Circle || shape == Shape::Ellipse || (shape == Shape::RoundedRectangle && clip->mRadius > 0);
		if (curved && !tessellate) {
			const float r = std::min(size.x, size.y) * .5f;
			const float radius = shape == Shape::RoundedRectangle ? std::min(r, clip->mRadius) : r;
			const auto core = shape == Shape::RoundedRectangle ? size * .5f - MATH::Vector2f(radius) : MATH::Vector2f {};
			const auto radii = shape == Shape::Ellipse ? size * .5f : MATH::Vector2f(radius);
			result.curves.push_back({ axisU, axisV, size, core, radii });
		}
		// Plane rejection is also used by keyboard focus. Curved hits use the analytic boundary above.
		auto points = curved && !tessellate ? std::vector<MATH::Vector2f> { { 0, 0 }, { size.x, 0 }, size, { 0, size.y } } : contour(*clip, size);
		if (points.size() < 3) {
			return {};
		}
		MATH::Vector3f center {};
		for (auto point : points) {
			center += transform(point);
		}
		center = center / float(points.size());
		auto boundary = [&](MATH::Vector3f a, MATH::Vector3f b, MATH::Vector3f interior) {
			auto n = normal.cross(b - a);
			const auto length = n.magnitude();
			if (!(length > 0)) {
				return ClipPlane {};
			}
			n = n / length;
			if (n.dot(interior - a) < 0) {
				n = n * (-1.f);
			}
			return ClipPlane { n, -n.dot(a) };
		};
		// Each ear is convex. Clipping to their union preserves the original indentation.
		if (clip->mShape == Shape::Polygon && !clip->mTriangles.empty()) {
			auto& group = result.contours.emplace_back();
			for (const auto& triangle : clip->mTriangles) {
				auto a = transform(triangle[0] * size);
				auto b = transform(triangle[1] * size);
				auto c = transform(triangle[2] * size);
				group.push_back({ boundary(a, b, c), boundary(b, c, a), boundary(c, a, b) });
			}
			continue;
		}
		if (clip->mShape == Shape::Alpha) {
			if (!clip->mAlphaImage) {
				return {};
			}
			result.masks.push_back({ axisU, axisV, clip->mAlphaImage, clip->mHitThreshold });
		}
		auto a = transform(points.back());
		for (auto p : points) {
			auto b = transform(p);
			result.planes.push_back(boundary(a, b, center));
			a = b;
		}
	}
	return result;
}

ClipBounds clipBounds(const ECS::Object& object, MATH::Vector2f viewport, const MATH::Matrix4f* camera, std::vector<DrawClip>* drawClips) {
	return collectClips(object, viewport, camera, drawClips, false);
}
ClipBounds meshClipBounds(const ECS::Object& object, MATH::Vector2f viewport, const MATH::Matrix4f* camera) {
	return collectClips(object, viewport, camera, nullptr, true);
}

void PointerView::setCamera(const MATH::Matrix4f& viewProjection) {
	projection = viewProjection;
	const float det = MATH::Matrix4f::Determinant(projection);
	valid = std::isfinite(det) && det != 0 && viewport.x > 0 && viewport.y > 0;
	if (valid) {
		inverse = MATH::Matrix4f::Inverse(projection);
	}
}
std::optional<Ray> PointerView::ray(MATH::Vector2f pixel) const {
	if (!valid) {
		return {};
	}
	float x = 2 * pixel.x / viewport.x - 1;
	float y = 1 - 2 * pixel.y / viewport.y;
	auto a = inverse * MATH::Vector4f(x, y, -1, 1);
	auto b = inverse * MATH::Vector4f(x, y, 1, 1);
	if (a.w == 0 || b.w == 0) {
		return {};
	}
	auto start = MATH::Vector3f(a.x, a.y, a.z) / a.w;
	return Ray { start, MATH::Vector3f(b.x, b.y, b.z) / b.w - start };
}
std::optional<MATH::Vector2f> PointerView::project(MATH::Vector3f point) const {
	if (!valid) {
		return {};
	}
	auto p = projection * MATH::Vector4f(point.x, point.y, point.z, 1);
	if (!(p.w > 0 && std::abs(p.z) <= p.w)) {
		return {};
	}
	return MATH::Vector2f { (.5f + .5f * p.x / p.w) * viewport.x, (.5f - .5f * p.y / p.w) * viewport.y };
}
std::optional<RayHit> intersectPanel(const MATH::Matrix4f& matrix, const Ray& ray) {
	const auto* m = matrix.getData();
	const MATH::Vector3f x { m[0], m[4], m[8] };
	const MATH::Vector3f y { -m[1], -m[5], -m[9] };
	const MATH::Vector3f origin { m[3], m[7], m[11] };
	const auto n = x.cross(y);
	const float denom = n.dot(ray.delta);
	if (!(std::abs(denom) > 1.e-7f * n.magnitude() * ray.delta.magnitude())) {
		return {};
	}
	const float t = n.dot(origin - ray.origin) / denom;
	if (!(t >= 0 && t <= 1)) {
		return {};
	}
	const auto point = ray.origin + ray.delta * t;
	const auto v = point - origin;
	return RayHit { { v.cross(y).dot(n) / n.dot(n), x.cross(v).dot(n) / n.dot(n) }, point, t };
}

std::optional<MATH::Vector2f> localPoint(const MATH::Matrix4f& matrix, MATH::Vector2f point) {
	const auto* row = matrix.getData();
	const float determinant = row[0] * row[5] - row[1] * row[4];
	if (!std::isfinite(determinant) || std::abs(determinant) <= 1e-12f) {
		return {};
	}
	const float x = point.x - row[3];
	const float y = point.y - row[7];
	return MATH::Vector2f { (row[5] * x - row[1] * y) / determinant, (row[0] * y - row[4] * x) / determinant };
}

}
