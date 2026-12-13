#pragma once

namespace IKIGAI::ECS {
enum class ImpactKind { Bullet, Impact, Rocket };

// World-space extent of an area impact. Strength is normalized to [0, 1].
constexpr float impactRadius(float strength) {
	return 1.25f + strength * 5.f;
}
}
