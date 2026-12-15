#include "shaderInclude.h"
#include <filesystem>
#include <regex>
namespace IKIGAI::RESOURCES {
std::optional<std::string> ShaderInclude(const std::string& path, const std::string& line) {
	if (line.find('#') == std::string::npos) {
		return std::nullopt;
	}
	static const std::regex include(R"inc(^[ \t]*#[ \t]*include[ \t]+"([^"]+)"[^\n]*)inc");
	std::smatch match;
	if (!std::regex_match(line, match, include)) {
		return std::nullopt;
	}
	return (std::filesystem::path(path).parent_path() / match[1].str()).lexically_normal().generic_string();
}
}
