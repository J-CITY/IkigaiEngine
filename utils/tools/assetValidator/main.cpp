#include "resourceModule/assetDependencyGraph.h"
#include "resourceModule/fileSystem/storage.h"
#include "resourceModule/fileSystem/virtualPath.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>
#include <tuple>

namespace {
using namespace IKIGAI::RESOURCES;
using Json = nlohmann::json;

std::string_view Code(AssetIssueKind kind) {
	switch (kind) {
	case AssetIssueKind::Missing:
		return "asset.dependency.missing";
	case AssetIssueKind::Excluded:
		return "asset.dependency.excluded";
	case AssetIssueKind::Duplicate:
		return "asset.dependency.duplicate";
	case AssetIssueKind::Cycle:
		return "asset.dependency.cycle";
	case AssetIssueKind::Invalid:
		return "asset.dependency.invalid";
	}
	throw std::logic_error("Unknown asset issue kind");
}

Json Diagnostic(std::string_view code, const std::string& path, const std::string& message, bool blocking = true) {
	return { { "code", code }, { "path", path }, { "message", message }, { "severity", blocking ? "error" : "warning" } };
}

void Print(size_t count, const Json& issues) {
	Json report = { { "count", count }, { "issues", issues } };
	std::cout << report.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
}

std::string VirtualFile(const std::string& value, std::string_view option) {
	const auto path = NormalizeVirtualPath(value);
	if (!value.starts_with('/') || path == "/") {
		throw std::invalid_argument(std::string(option) + " requires an absolute virtual file path");
	}
	return path;
}

void ReadExpectedOutputs(const std::string& path, std::vector<std::string>& expectedOutputs) {
	std::ifstream input(std::filesystem::u8path(path), std::ios::binary);
	if (!input) {
		throw std::runtime_error("Cannot read expected outputs " + path);
	}
	const auto values = Json::parse(input);
	if (!values.is_array()) {
		throw std::invalid_argument("Expected a JSON array of output paths in " + path);
	}
	for (const auto& value : values) {
		expectedOutputs.push_back(VirtualFile(value.get<std::string>(), "--expect-file"));
	}
}

template <typename Char> int Run(int argc, Char* argv[]) {
	std::string root;
	try {
		std::string platform;
		std::vector<std::string> entries;
		std::vector<std::string> expectedOutputs;
		for (int index = 1; index < argc; ++index) {
			const auto argument = STORAGE::Utf8(std::filesystem::path(argv[index]));
			if (argument == "--help") {
				std::cout << "ikigai_asset_validator --root PATH --platform PLATFORM [--entry /virtual/path ...] "
							 "[--expect /virtual/path ...] [--expect-file PATH]\n";
				return 0;
			}
			if (index + 1 == argc) {
				throw std::invalid_argument("Missing value for " + argument);
			}
			const auto value = STORAGE::Utf8(std::filesystem::path(argv[++index]));
			if (argument == "--root" && root.empty()) {
				root = value;
			}
			else if (argument == "--platform" && platform.empty()) {
				platform = value;
			}
			else if (argument == "--entry" || argument == "--expect") {
				(argument == "--entry" ? entries : expectedOutputs).push_back(VirtualFile(value, argument));
			}
			else if (argument == "--expect-file") {
				ReadExpectedOutputs(value, expectedOutputs);
			}
			else {
				throw std::invalid_argument("Unexpected argument: " + argument);
			}
		}
		if (root.empty() || std::ranges::find(AssetDependencyGraph::Platforms, platform) == AssetDependencyGraph::Platforms.end()) {
			throw std::invalid_argument("Provide --root and --platform windows|linux|macos|web|android|ios|quest");
		}
		const auto graph = AssetDependencyGraph::scanProjectWithOutputs(root, platform, expectedOutputs);
		auto sorted = graph.issues();
		std::ranges::sort(sorted, [](const AssetIssue& lhs, const AssetIssue& rhs) {
			return std::tie(lhs.path, lhs.kind, lhs.detail) < std::tie(rhs.path, rhs.kind, rhs.detail);
		});
		Json issues = Json::array();
		std::set<std::string> reachable;
		bool hasErrors = false;
		for (const auto& entry : entries) {
			if (!graph.contains(entry)) {
				issues.push_back(Diagnostic("asset.entry.missing", entry, "Required entry asset was not found in the selected packs"));
				hasErrors = true;
			}
			reachable.insert(entry);
			const auto dependencies = graph.dependencies(entry, true);
			reachable.insert(dependencies.begin(), dependencies.end());
		}
		for (const auto& issue : sorted) {
			const bool blocking = issue.kind == AssetIssueKind::Duplicate ? !issue.intentionalOverride && issue.path != "/README.md"
																		  : entries.empty() || reachable.contains(issue.path);
			issues.push_back(Diagnostic(Code(issue.kind), issue.path, issue.detail, blocking));
			hasErrors |= blocking;
		}
		Print(graph.size(), issues);
		return hasErrors ? 1 : 0;
	} catch (const std::exception& error) {
		Print(0, Json::array({ Diagnostic("asset.scan.failed", root, error.what()) }));
		return 2;
	}
}
}

#ifdef _WIN32
int wmain(int argc, wchar_t* argv[]) {
	return Run(argc, argv);
}
#else
int main(int argc, char* argv[]) {
	return Run(argc, argv);
}
#endif
