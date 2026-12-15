#pragma once

#include "animation.h"
#include <span>

namespace IKIGAI::SKELETON {
// IKAN v1 stores reduced tracks, uncompressed constant vectors and quantized varying values.
Animation decodeAnimation(std::span<const uint8_t> bytes, const Skeleton& skeleton);
}
