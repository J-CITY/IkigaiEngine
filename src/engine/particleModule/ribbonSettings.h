#pragma once
#include <cstdint>

namespace IKIGAI::PARTICLES {
struct RibbonSettings {
	bool enabled = false;
	float width = 1.f;
	float tileLength = 0.f;
	float breakDistance = 0.f;
	bool worldUp = false;
	uint32_t maxPoints = 256;
};
}
