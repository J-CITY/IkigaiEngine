#include "assetDependencyGraph.h"
#include "fileSystem/fileSystem.h"
#include <algorithm>

namespace IKIGAI::RESOURCES {
bool AssetDependencyGraph::contains(const std::string& path) const {
	return mDependencies.contains(FileSystem::normalizePath(path));
}
std::vector<std::string> AssetDependencyGraph::query(const Links& links, const std::string& path, bool recursive) {
	const auto key = FileSystem::normalizePath(path);
	const auto first = links.find(key);
	if (first == links.end()) {
		return {};
	}
	std::vector<std::string> result(first->second.begin(), first->second.end());
	if (!recursive) {
		return result;
	}
	std::erase(result, key);
	std::set<std::string> visited(first->second);
	visited.insert(key);
	for (size_t i = 0; i < result.size(); ++i) {
		const auto next = links.find(result[i]);
		if (next == links.end()) {
			continue;
		}
		for (const auto& target : next->second) {
			if (visited.insert(target).second) {
				result.push_back(target);
			}
		}
	}
	return result;
}
std::vector<std::string> AssetDependencyGraph::dependencies(const std::string& path, bool recursive) const {
	return query(mDependencies, path, recursive);
}
std::vector<std::string> AssetDependencyGraph::dependents(const std::string& path, bool recursive) const {
	return query(mDependents, path, recursive);
}
void AssetDependencyGraph::validate(const std::set<std::string>& excluded) {
	for (const auto& [source, targets] : mDependencies) {
		for (const auto& target : targets) {
			mDependents[target].insert(source);
			if (!mDependencies.contains(target)) {
				mIssues.push_back({ excluded.contains(target) ? AssetIssueKind::Excluded : AssetIssueKind::Missing, source, target });
			}
		}
	}

	// Iterative DFS also handles long generated chains without consuming the call stack.
	struct Frame {
		Links::const_iterator node;
		std::set<std::string>::const_iterator next;
	};
	std::set<std::string> visited;
	std::map<std::string, size_t> active;
	std::vector<Frame> stack;
	const auto push = [&](auto node) {
		visited.insert(node->first);
		active.emplace(node->first, stack.size());
		stack.push_back({ node, node->second.begin() });
	};
	for (auto root = mDependencies.cbegin(); root != mDependencies.cend(); ++root) {
		if (visited.contains(root->first)) {
			continue;
		}
		push(root);
		while (!stack.empty()) {
			auto& frame = stack.back();
			if (frame.next == frame.node->second.end()) {
				active.erase(frame.node->first);
				stack.pop_back();
				continue;
			}
			const auto& target = *frame.next++;
			if (auto start = active.find(target); start != active.end()) {
				std::string chain;
				for (size_t i = start->second; i < stack.size(); ++i) {
					chain += stack[i].node->first + " -> ";
				}
				mIssues.push_back({ AssetIssueKind::Cycle, target, chain + target });
			}
			else if (auto child = mDependencies.find(target); child != mDependencies.end() && !visited.contains(target)) {
				push(child);
			}
		}
	}
}
}
