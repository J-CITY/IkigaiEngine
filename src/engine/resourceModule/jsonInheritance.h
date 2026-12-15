#pragma once
#include <nlohmann/json.hpp>
#include <string>
namespace IKIGAI::UTILS::JsonDetail {
// Shared by the synchronous JSON resolver and asynchronous prefab preloading.
nlohmann::json DiffInheritedJson(const nlohmann::json& parent, const nlohmann::json& value);
nlohmann::json ApplyInheritedJson(const nlohmann::json& parent, const nlohmann::json& patch, const std::string& parentPath);
}
