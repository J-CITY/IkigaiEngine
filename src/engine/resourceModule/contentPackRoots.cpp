#include "contentPacks.h"
#include <algorithm>

namespace IKIGAI::RESOURCES {
std::vector<std::filesystem::path> ContentPackRoots(const std::string& root) {
	std::vector<std::filesystem::path> packs;
	const auto directory = std::filesystem::u8path(root) / "assets_packs";
	std::error_code error;
	if (!std::filesystem::is_directory(directory, error)) {
		return packs;
	}
	for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
		if (error || !entry.is_directory()) {
			continue;
		}
		std::error_code descriptorError;
		if (std::filesystem::is_regular_file(entry.path() / "pack.json", descriptorError)) {
			packs.push_back(entry.path());
		}
	}
	std::sort(packs.begin(), packs.end());
	return packs;
}
}
