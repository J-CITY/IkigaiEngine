#pragma once

#include "utilsModule/result.h"
#include "utilsModule/serialization/jsonError.h"
#include "windowModule/haptics/hapticPattern.h"
#include <string>

namespace IKIGAI::CORE {
[[nodiscard]] UTILS::Result<HAPTICS::HapticPattern, UTILS::JsonError> LoadHapticPattern(const std::string& path);
}
