#include "virtualShadowMap.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace IKIGAI::RENDER {
namespace {
	using namespace MATH;
	constexpr uint32_t Grid = VirtualShadowPages::Grid;
	using Requests = std::array<uint32_t, Grid * Grid>;

	// Estimate each page's screen coverage before the camera depth pass runs.
	// Sample camera rays inside the first cascade sphere. This also handles
	// orthographic cameras, whose rays start at different world positions.
	void RequestRay(
		Requests& requests, const Matrix4f& lightViewProjection, const Vector3f& eye, float radius, Vector4f nearPoint, Vector4f midPoint) {
		if (std::abs(nearPoint.w) < 1.e-8f || std::abs(midPoint.w) < 1.e-8f) {
			return;
		}
		const auto origin = Vector3f { nearPoint.x, nearPoint.y, nearPoint.z } / nearPoint.w;
		const auto delta = Vector3f { midPoint.x, midPoint.y, midPoint.z } / midPoint.w - origin;
		const auto length = Vector3f::Length(delta);
		if (!(length > 0.f)) {
			return;
		}
		const auto direction = delta / length;
		const auto toEye = eye - origin;
		const float along = Vector3f::Dot(toEye, direction);
		const float discriminant = radius * radius - Vector3f::Dot(toEye, toEye) + along * along;
		if (!(discriminant > 0.f)) {
			return;
		}
		const float halfLength = std::sqrt(discriminant);
		const float start = std::max(0.f, along - halfLength);
		const float end = along + halfLength;
		if (end <= start) {
			return;
		}
		constexpr int samples = 12;
		for (int step = 0; step < samples; ++step) {
			const float distance = start + (end - start) * (float(step) + .5f) / samples;
			const auto light = lightViewProjection * Vector4f(origin + direction * distance, 1.f);
			if (std::abs(light.x) < 1.f && std::abs(light.y) < 1.f) {
				const auto x = static_cast<uint32_t>((light.x * .5f + .5f) * Grid);
				const auto y = static_cast<uint32_t>((light.y * .5f + .5f) * Grid);
				if (x < Grid && y < Grid) {
					++requests[y * Grid + x];
				}
			}
		}
	}
}

VirtualShadowPages RequestVirtualShadowPages(const VirtualShadowMapSettings& settings, const MATH::Matrix4f& cameraViewProjection, bool zeroToOne,
	const MATH::Vector3f& cameraPosition, float radius, const MATH::Matrix4f& lightViewProjection, const MATH::Vector2f& atlasSize,
	VirtualShadowPages::Table& table) {
	VirtualShadowPages pages;
	std::fill_n(table, Grid * Grid / 4, MATH::Vector4f {});
	if (!settings.Enabled || !VirtualShadowPages::supports(atlasSize)) {
		return pages;
	}
	const auto inverse = MATH::Matrix4f::Inverse(cameraViewProjection);
	Requests requests {};
	constexpr int rays = 12;
	for (int row = 0; row < rays; ++row) {
		for (int column = 0; column < rays; ++column) {
			const float x = (float(column) + .5f) * (2.f / rays) - 1.f;
			const float y = (float(row) + .5f) * (2.f / rays) - 1.f;
			RequestRay(requests, lightViewProjection, cameraPosition, radius, inverse * MATH::Vector4f { x, y, zeroToOne ? 0.f : -1.f, 1.f },
				inverse * MATH::Vector4f { x, y, .5f, 1.f });
		}
	}
	Requests order {};
	std::iota(order.begin(), order.end(), 0u);
	std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return requests[a] == requests[b] ? a < b : requests[a] > requests[b]; });
	pages.Size = { atlasSize.x / 8.f, atlasSize.y / 8.f };
	for (const auto id : order) {
		if (!requests[id] || pages.Count >= std::min(settings.MaxPages, VirtualShadowPages::Capacity)) {
			break;
		}
		pages.VirtualIds[pages.Count++] = id;
		table[id / 4][id % 4] = static_cast<float>(pages.Count);
	}
	if (pages.Count != 0) {
		// Bit 5 flags a paged cascade. Keep the low five bits for virtual page zero's slot.
		table[0].x += 32.f;
	}
	return pages;
}

bool VirtualShadowPages::supports(const MATH::Vector2f& atlasSize) {
	return atlasSize.x >= 128 && atlasSize.y >= 128 && std::fmod(atlasSize.x, 8.f) == 0.f && std::fmod(atlasSize.y, 8.f) == 0.f;
}

MATH::Matrix4f VirtualShadowPages::crop(uint32_t slot) const {
	const uint32_t id = VirtualIds[slot];
	auto transform = MATH::Matrix4f::Identity;
	for (uint8_t axis = 0; axis < 2; ++axis) {
		const float pixels = axis == 0 ? Size.x : Size.y;
		const float scale = (pixels - 2.f * Border) / pixels;
		const float cell = static_cast<float>(axis == 0 ? id % Grid : id / Grid);
		transform(axis, axis) = Grid * scale;
		transform(axis, 3) = (Grid - 1.f - 2.f * cell) * scale;
	}
	return transform;
}

MATH::Vector2f VirtualShadowPages::origin(uint32_t slot) const {
	return { float(slot % 4) * Size.x, float(slot / 4) * Size.y };
}
}
