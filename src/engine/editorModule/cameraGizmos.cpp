#include "componentGizmos.h"

#ifdef USE_EDITOR
#include "coreModule/ecs/components/cameraComponent.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace IKIGAI::EDITOR {
namespace {
	using Vec = MATH::Vector3f;
	using Camera = ECS::CameraComponent;
	using Mode = RENDER::Camera::ProjectionMode;
	constexpr auto cameraColor = IM_COL32(111, 191, 255, 220);
	constexpr auto clipColor = IM_COL32(111, 191, 255, 150);
	constexpr float minNear = .001f;
	constexpr float minSize = .001f;
	constexpr float minFov = 1.f;
	constexpr float maxFov = 179.f;
	constexpr float radiansPerDegree = MATH::PI / 180.f;

	using Setter = void (Camera::*)(float);
	void addHandle(const GizmoCanvas& canvas, const char* id, const char* label, Vec position, Vec direction, float value, float unitsPerWorld,
		Setter setter, float low, float high, ImU32 color = cameraColor) {
		if (!std::isfinite(value) || !std::isfinite(unitsPerWorld) || !std::isfinite(low) || !std::isfinite(high) || low > high) {
			return;
		}
		canvas.handle({ id, label, position, direction, value, unitsPerWorld,
			[setter, low, high](const ECS::Object& object, float requested) {
				auto camera = object.getComponent<Camera>();
				if (!camera || !std::isfinite(requested)) {
					return false;
				}
				float minimum = low;
				float maximum = high;
				if (setter == &Camera::setNear) {
					// Keep the interval representably nonempty, even at large clip distances.
					const auto farDepth = camera->getFar();
					if (!std::isfinite(farDepth)) {
						return false;
					}
					maximum = std::min(maximum, std::min(farDepth - minNear, std::nextafter(farDepth, 0.f)));
				}
				else if (setter == &Camera::setFar) {
					const auto nearDepth = camera->getNear();
					if (!std::isfinite(nearDepth)) {
						return false;
					}
					minimum = std::max(minimum, std::max(nearDepth + minNear, std::nextafter(nearDepth, std::numeric_limits<float>::infinity())));
				}
				if (!std::isfinite(minimum) || !std::isfinite(maximum) || minimum > maximum) {
					return false;
				}
				((*camera).*setter)(std::clamp(requested, minimum, maximum));
				return true;
			},
			[setter, value](const ECS::Object& object) {
				if (auto camera = object.getComponent<Camera>()) {
					((*camera).*setter)(value);
				}
			},
			color });
	}

	void cameraFrustum(const Camera& camera, const GizmoCanvas& canvas) {
		const auto transform = camera.obj.get().tryGetTransform();
		if (!transform || canvas.screen || canvas.size.x <= 0 || canvas.size.y <= 0) {
			return;
		}

		// A camera's basis uses world rotation only (as calculateViewMatrix does),
		// independent of any scaling on its transform or ancestors.
		const auto origin = transform->getWorldPosition();
		const auto forward = transform->getWorldForward();
		const auto right = transform->getWorldRight();
		const auto up = transform->getWorldUp();
		const auto aspect = canvas.size.x / canvas.size.y;
		const float nearDepth = camera.getNear();
		const float farDepth = camera.getFar();
		const float size = camera.getSize();
		const float fov = camera.getFov();
		const bool perspective = camera.getProjectionMode() == Mode::PERSPECTIVE;
		const bool validLens = perspective ? std::isfinite(fov) && fov > 0 && fov < 180 : std::isfinite(size) && size > 0;
		const float tangent = perspective && validLens ? std::tan(fov * radiansPerDegree * .5f) : 0.f;

		// Construct the actual clip planes directly. Inverting a perspective VP
		// loses the far plane when its homogeneous W becomes too small.
		if (validLens && std::isfinite(nearDepth) && std::isfinite(farDepth) && farDepth > nearDepth && (!perspective || nearDepth > 0)) {
			std::array<Vec, 8> corners {};
			for (int i = 0; i < 8; ++i) {
				const float depth = i & 4 ? farDepth : nearDepth;
				const float height = perspective ? depth * tangent : size;
				corners[i] = origin + forward * depth + right * (height * aspect * (i & 1 ? 1.f : -1.f)) + up * (height * (i & 2 ? 1.f : -1.f));
			}
			for (int i = 0; i < 8; ++i) {
				for (int axis : { 1, 2, 4 }) {
					if (!(i & axis)) {
						canvas.line(corners[i], corners[i | axis], cameraColor);
					}
				}
			}
		}

		if (!canvas.selected || !canvas.collectHandle) {
			return;
		}
		// Editable positions are close to the camera and scaled to the observer's
		// distance. Compression avoids unreachably distant handles with large far
		// distances, large orthographic extents or wide fields of view.
		const float span = std::max(.1f, Vec::Length(origin - canvas.camera) * .18f);
		if (!std::isfinite(span)) {
			return;
		}
		if (perspective) {
			// Follow an angular arc at a fixed radius. Its tangent points in
			// the direction of increasing FOV, including for very wide lenses.
			const float halfAngle = std::clamp(fov, minFov, maxFov) * radiansPerDegree * .5f;
			const auto position = origin + (forward * std::cos(halfAngle) + up * std::sin(halfAngle)) * span;
			const auto direction = up * std::cos(halfAngle) - forward * std::sin(halfAngle);
			canvas.line(origin, position, cameraColor, 2.f);
			addHandle(canvas, "camera.fov", "FOV (deg)", position, direction, fov, 2.f / (radiansPerDegree * span), &Camera::setFov, minFov, maxFov);
		}
		else {
			const auto lensCenter = origin + forward * span;
			const auto position = lensCenter + up * std::clamp(size, span * .15f, span);
			canvas.line(lensCenter, position, cameraColor, 2.f);
			addHandle(canvas, "camera.size", "Ortho half-height", position, up, size, std::max(span, size) / span, &Camera::setSize, minSize,
				std::max(10000.f, size));
		}

		// Separate the clip controls even for closely spaced planes. Their axial
		// placement is compressed; sensitivity scales with the edited depth.
		const auto clipHandle = [&](const char* id, const char* label, float value, float side, Setter setter, float minimum, float maximum) {
			const float depth = std::max(0.f, value);
			const auto center = origin + forward * (span * (.2f + .8f * (depth / (depth + span))));
			const auto position = center + right * (span * .55f * side);
			canvas.line(center, position, clipColor, 2.f);
			addHandle(canvas, id, label, position, forward, value, std::max(span, depth) / span, setter, minimum, maximum, clipColor);
		};
		if (std::isfinite(nearDepth) && std::isfinite(farDepth)) {
			const float limit = std::max({ 10000.f, farDepth, nearDepth });
			clipHandle("camera.near", "Near", nearDepth, -1.f, &Camera::setNear, minNear, limit);
			clipHandle("camera.far", "Far", farDepth, 1.f, &Camera::setFar, minNear, limit);
		}
	}
}

void registerCameraGizmos(ComponentGizmos& gizmos) {
	gizmos.add<Camera>("Camera frustum", cameraFrustum, ComponentGizmos::Visibility::All);
}
}
#endif
