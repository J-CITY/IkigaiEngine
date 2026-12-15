#pragma once
#include <optional>
#include <string>
namespace IKIGAI::RESOURCES {
std::optional<std::string> ShaderInclude(const std::string& path, const std::string& line);
}
