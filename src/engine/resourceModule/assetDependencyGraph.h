#pragma once
#include <array>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace IKIGAI::RESOURCES {
class FileSystem;
enum class AssetIssueKind { Missing, Excluded, Duplicate, Invalid, Cycle };
struct AssetIssue {
	AssetIssueKind kind = AssetIssueKind::Invalid;
	std::string path {};
	std::string detail {};
	bool intentionalOverride = false;
};

// Immutable project snapshot. Paths match the mounted virtual filesystem.
// An empty platform selects the loose editor layout.
class AssetDependencyGraph {
public:
	inline static constexpr std::array Platforms { "windows", "linux", "macos", "ios", "web", "android", "quest" };
	static AssetDependencyGraph scanProject(const std::string& projectRoot, const std::string& platform = {});
	// Planned offline outputs satisfy direct references during the pre-cook scan.
	static AssetDependencyGraph scanProjectWithOutputs(
		const std::string& projectRoot, const std::string& platform, const std::vector<std::string>& expectedOutputs);
	// Only follow this resource's native dependencies, using the current VFS mounts.
	static AssetDependencyGraph scanLive(FileSystem& files, const std::string& root);
	bool contains(const std::string& path) const;
	std::vector<std::string> dependencies(const std::string& path, bool recursive = false) const;
	std::vector<std::string> dependents(const std::string& path, bool recursive = false) const;
	const std::vector<AssetIssue>& issues() const {
		return mIssues;
	}
	size_t size() const {
		return mDependencies.size();
	}

private:
	using Links = std::map<std::string, std::set<std::string>>;
	Links mDependencies {};
	Links mDependents {};
	std::vector<AssetIssue> mIssues {};
	static std::vector<std::string> query(const Links& links, const std::string& path, bool recursive);
	void validate(const std::set<std::string>& excluded);
};
}
