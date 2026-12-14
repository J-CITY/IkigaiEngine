#pragma once
#include <optional>
#include <string>

namespace IKIGAI::SCRIPTING {
// Preserve all bytes, including embedded NULs. Only source text is normalized.
using ReadScriptBytes = std::optional<std::string>(const std::string& path);
using ReadScriptText = ReadScriptBytes;
}
