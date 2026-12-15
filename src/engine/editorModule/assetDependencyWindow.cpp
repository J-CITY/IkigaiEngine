#include "assetDependencyWindow.h"
#ifdef USE_EDITOR
#include "coreModule/config.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/assetDependencyGraph.h"
#include <chrono>
#include <future>
#include <optional>
namespace IKIGAI::EDITOR {
namespace {
	using namespace RESOURCES;
	std::string selectedPath {};
	const char* IssueName(AssetIssueKind kind) {
		switch (kind) {
		case AssetIssueKind::Missing:
			return "Missing";
		case AssetIssueKind::Excluded:
			return "Excluded by platform";
		case AssetIssueKind::Duplicate:
			return "Duplicate";
		case AssetIssueKind::Invalid:
			return "Invalid";
		case AssetIssueKind::Cycle:
			return "Cycle";
		}
		return "Unknown";
	}
	void Links(const char* label, const std::vector<std::string>& paths) {
		ImGui::PushID(label);
		ImGui::Text("%s (%zu)", label, paths.size());
		for (const auto& path : paths) {
			if (ImGui::Selectable(path.c_str())) {
				selectedPath = path;
			}
		}
		ImGui::PopID();
	}
}
void SelectDependencyAsset(const std::string& path) {
	selectedPath = path;
}
void DrawAssetDependencies() {
	static std::optional<AssetDependencyGraph> graph;
	static std::future<AssetDependencyGraph> pending;
	static std::string platform;
	static std::string error;
	static bool open = false;
	static bool recursive = false;
	const auto refresh = [] {
		graph.reset();
		error.clear();
		try {
			pending = std::async(std::launch::async, AssetDependencyGraph::scanProject, Config::ROOT, platform);
		} catch (const std::exception& exception) {
			error = exception.what();
		}
	};
	if (ImGui::Button("Asset Dependencies")) {
		open = true;
		if (!graph && !pending.valid()) {
			refresh();
		}
	}
	if (!open) {
		return;
	}
	ImGui::SetNextWindowSize(ImVec2(640, 480), ImGuiCond_FirstUseEver);
	if (ImGui::Begin("Asset Dependencies", &open)) {
		if (pending.valid() && pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
			try {
				graph = pending.get();
			} catch (const std::exception& exception) {
				error = exception.what();
			}
		}
		ImGui::BeginDisabled(pending.valid());
		ImGui::SetNextItemWidth(180);
		if (ImGui::BeginCombo("Platform", platform.empty() ? "Loose assets" : platform.c_str())) {
			if (ImGui::Selectable("Loose assets", platform.empty())) {
				platform.clear();
				refresh();
			}
			for (auto name : AssetDependencyGraph::Platforms) {
				if (ImGui::Selectable(name, platform == name)) {
					platform = name;
					refresh();
				}
			}
			ImGui::EndCombo();
		}
		ImGui::SameLine();
		if (ImGui::Button("Rescan")) {
			refresh();
		}
		ImGui::EndDisabled();
		if (pending.valid()) {
			ImGui::TextUnformatted("Scanning project...");
		}
		if (!error.empty()) {
			ImGui::TextWrapped("%s", error.c_str());
		}
		if (graph) {
			ImGui::Text("%zu assets, %zu issues", graph->size(), graph->issues().size());
			ImGui::InputText("VFS path", &selectedPath);
			ImGui::Checkbox("Include indirect links", &recursive);
			if (!selectedPath.empty()) {
				try {
					if (!graph->contains(selectedPath)) {
						ImGui::TextUnformatted("Outside this asset set");
					}
					const auto path = selectedPath;
					Links("Depends on", graph->dependencies(path, recursive));
					Links("Used by", graph->dependents(path, recursive));
				} catch (const std::exception& exception) {
					ImGui::TextWrapped("%s", exception.what());
				}
			}
			else {
				ImGui::TextUnformatted("Select a file in the File Browser or enter its path.");
			}
			ImGui::Separator();
			if (ImGui::CollapsingHeader("Validation", ImGuiTreeNodeFlags_DefaultOpen)) {
				int id = 0;
				for (const auto& issue : graph->issues()) {
					ImGui::PushID(id++);
					if (ImGui::SmallButton("Inspect")) {
						selectedPath = issue.path;
					}
					ImGui::SameLine();
					ImGui::TextWrapped("%s - %s  %s", IssueName(issue.kind), issue.path.c_str(), issue.detail.c_str());
					ImGui::PopID();
				}
			}
		}
	}
	ImGui::End();
}
}
#endif
