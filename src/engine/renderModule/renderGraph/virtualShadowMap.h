#pragma once

#include "mathModule/math.h"
#include <array>
#include <cstdint>
#include <serdepp/attribute/default.hpp>
#include <serdepp/serializer.hpp>

namespace IKIGAI::RENDER {
struct VirtualShadowMapSettings {
	bool Enabled = false;
	uint32_t MaxPages = 16;

	template <class Context> static void serde(Context& context, VirtualShadowMapSettings& value) {
		using serde::attribute::default_;
		serde::serde_struct(context, value)
			.field(&VirtualShadowMapSettings::Enabled, "Enabled", default_ { false })
			.field(&VirtualShadowMapSettings::MaxPages, "MaxPages", default_ { uint32_t { 16 } });
	}
};

// The first CSM tile is a pool of 4x4 physical pages for an 8x8 virtual grid.
// Slot zero in the shader table denotes a miss. See virtualShadowPages.glsl.
struct VirtualShadowPages {
	static constexpr uint32_t Capacity = 16;
	static constexpr uint32_t Grid = 8;
	static constexpr float Border = 2.f;
	using Table = MATH::Vector4f[Grid * Grid / 4];

	std::array<uint32_t, Capacity> VirtualIds {};
	uint32_t Count = 0;
	MATH::Vector2f Size {};

	[[nodiscard]] static bool supports(const MATH::Vector2f& atlasSize);
	[[nodiscard]] MATH::Matrix4f crop(uint32_t slot) const;
	[[nodiscard]] MATH::Vector2f origin(uint32_t slot) const;
};

[[nodiscard]] VirtualShadowPages RequestVirtualShadowPages(const VirtualShadowMapSettings& settings, const MATH::Matrix4f& cameraViewProjection,
	bool zeroToOne, const MATH::Vector3f& cameraPosition, float radius, const MATH::Matrix4f& lightViewProjection, const MATH::Vector2f& atlasSize,
	VirtualShadowPages::Table& table);
}
