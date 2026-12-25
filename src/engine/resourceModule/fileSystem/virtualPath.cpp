#include "virtualPath.h"
#include "storage.h"
#include <algorithm>
#include <stdexcept>

namespace IKIGAI::RESOURCES {
std::string NormalizeVirtualPath(std::string path) {
	std::replace(path.begin(), path.end(), '\\', '/');
	if (path.find(':') != std::string::npos || path.find('\0') != std::string::npos || path.starts_with("//")) {
		throw std::runtime_error("Expected a virtual path: " + path);
	}
	for (const auto& part : std::filesystem::u8path(path)) {
		if (part == "..") {
			throw std::runtime_error("Parent traversal in virtual path: " + path);
		}
	}
	if (path.empty() || path.front() != '/') {
		path.insert(path.begin(), '/');
	}
	path = STORAGE::Utf8(std::filesystem::u8path(path).lexically_normal());
	while (path.size() > 1 && path.back() == '/') {
		path.pop_back();
	}
	return path;
}
}
