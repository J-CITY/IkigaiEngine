#include "ribbonMeshBuilder.h"
#include <cmath>

namespace IKIGAI::RENDER {
using namespace MATH;
namespace {
	constexpr float epsilon = 1e-6f;
	struct Knot {
		const RibbonPoint* point = nullptr;
		float distance = 0.f;
	};
	void appendStrip(RibbonGeometry& mesh, std::span<const Knot> strip, const PARTICLES::RibbonSettings& settings, Vector3f facing) {
		if (strip.size() < 2) {
			return;
		}
		const float uvLength = settings.tileLength > 0 ? settings.tileLength : strip.back().distance;
		Vector3f previousSide = {};
		for (size_t i = 0; i < strip.size(); ++i) {
			const auto& point = *strip[i].point;
			const auto incoming = i ? Vector3f::Normalize(point.position - strip[i - 1].point->position) : Vector3f {};
			const auto outgoing = i + 1 < strip.size() ? Vector3f::Normalize(strip[i + 1].point->position - point.position) : Vector3f {};
			auto tangent = incoming + outgoing;
			if (Vector3f::Length(tangent) < epsilon) {
				tangent = outgoing;
			}
			auto side = Vector3f::Cross(facing, tangent);
			// A point looking straight down the strip has no preferred side. Keep the previous orientation.
			if (Vector3f::Length(side) < epsilon) {
				side = previousSide;
				if (i == 0) {
					const auto axis = std::abs(tangent.y) < .9f ? Vector3f { 0, 1, 0 } : Vector3f { 1, 0, 0 };
					side = Vector3f::Cross(axis, tangent);
				}
			}
			side = Vector3f::Normalize(side);
			if (Vector3f::Dot(previousSide, side) < 0) {
				side = side * -1.f;
			}
			previousSide = side;
			const auto offset = side * (.5f * settings.width * point.width);
			const auto u = strip[i].distance / uvLength;
			const auto base = static_cast<uint32_t>(mesh.vertices.size());
			mesh.vertices.push_back({ point.position - offset, point.color, { u, 0 } });
			mesh.vertices.push_back({ point.position + offset, point.color, { u, 1 } });
			if (i) {
				mesh.indices.insert(mesh.indices.end(), { base - 2, base - 1, base, base, base - 1, base + 1 });
			}
		}
	}
}
RibbonGeometry buildRibbonMesh(std::span<const RibbonPoint> points, const PARTICLES::RibbonSettings& settings, Vector3f cameraForward) {
	RibbonGeometry mesh;
	if (!settings.enabled || points.size() < 2 || settings.maxPoints < 2) {
		return mesh;
	}
	if (points.size() > settings.maxPoints) {
		points = points.last(settings.maxPoints);
	}
	const auto facing = settings.worldUp ? Vector3f { 0, 1, 0 } : cameraForward;
	mesh.vertices.reserve(points.size() * 2);
	mesh.indices.reserve((points.size() - 1) * 6);
	std::vector<Knot> strip;
	strip.reserve(points.size());
	for (const auto& point : points) {
		float arc = 0;
		if (!strip.empty()) {
			const auto distance = Vector3f::Distance(strip.back().point->position, point.position);
			if (distance < epsilon) {
				strip.back().point = &point;
				continue;
			}
			if (!std::isfinite(distance) || (settings.breakDistance > 0 && distance > settings.breakDistance)) {
				appendStrip(mesh, strip, settings, facing);
				strip.clear();
			}
			else {
				arc = strip.back().distance + distance;
			}
		}
		strip.push_back({ &point, arc });
	}
	appendStrip(mesh, strip, settings, facing);
	return mesh;
}
}
