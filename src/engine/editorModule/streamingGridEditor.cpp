#include "streamingGridEditor.h"
#ifdef USE_EDITOR
#include "coreModule/ecs/components/transform.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/prefabVariant.h"
#include "sceneModule/sceneManager.h"
#include "sceneModule/sceneStreaming.h"
#include "sceneModule/sceneStreamingConfig.h"
#include "sceneModule/worldPosition.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	using namespace SCENE_SYSTEM;
	using Key = std::pair<int, int>;
	using Json = nlohmann::json;

	// Export a new document, keeping all edits away from the active scene and source prefabs.
	std::string exportPartition(SceneManager& manager, StreamingGrid grid, const std::string& tag, const std::string& name) {
		if (name.empty() || name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos
			|| tag.empty()) {
			throw std::runtime_error("Choose a root tag and an output name using letters, digits, '-' or '_'.");
		}
		auto document = manager.serializeScene();
		auto expanded = DOCUMENT::Expand(document, DOCUMENT::ReadPrefabAsset);
		std::map<int, std::vector<int>> children;
		std::set<int> used;
		std::map<int, Key> assigned;
		std::set<Key> reserved;
		for (const auto& cell : grid.Cells) {
			reserved.emplace(cell.X, cell.Z);
		}
		std::vector<int> queue;
		for (auto& object : expanded.objects) {
			const int id = DOCUMENT::Id(object.at("Id"));
			used.insert(id);
			const int parent = object.value("ParentId", -1);
			if (parent > 0) {
				children[parent].push_back(id);
			}
			else if (object.value("Tag", std::string {}) == tag) {
				const auto transform = DATA::readDescriptor<ECS::TransformComponent::Descriptor>(DOCUMENT::Transform(object));
				const auto address = WorldPosition::fromScene(transform.LocalPosition, grid);
				const Key key { address.cellX, address.cellZ };
				if (reserved.contains(key)) {
					throw std::runtime_error("A tagged root falls inside an already assigned grid cell.");
				}
				assigned.emplace(id, key);
				queue.push_back(id);
			}
		}
		if (queue.empty()) {
			throw std::runtime_error("No persistent root has the selected tag.");
		}
		for (std::size_t i = 0; i < queue.size(); ++i) {
			const auto id = queue[i];
			for (int child : children[id]) {
				assigned.emplace(child, assigned.at(id));
				queue.push_back(child);
			}
		}
		int rootId = 1;
		while (used.contains(rootId)) {
			++rootId;
		}
		ECS::TransformComponent::Descriptor identity;
		identity.Type = ECS::GetType<ECS::TransformComponent>();
		identity.LocalPosition = { 0, 0, 0 };
		identity.LocalRotation = { 0, 0, 0 };
		identity.LocalScale = { 1, 1, 1 };
		SceneObjectDocument root;
		root.Name = "Streaming cell";
		root.Id = rootId;
		root.IsActive = true;
		root.Components.push_back(serde::serialize<Json>(identity));

		std::map<Key, Json> groups;
		Json persistent = Json::array();
		for (auto& object : expanded.objects) {
			const auto found = assigned.find(DOCUMENT::Id(object.at("Id")));
			if (found == assigned.end()) {
				persistent.push_back(std::move(object));
				continue;
			}
			const auto key = found->second;
			auto& group = groups[key];
			if (group.empty()) {
				group.push_back(serde::serialize<Json>(root));
			}
			if (object.value("ParentId", -1) <= 0) {
				auto& value = DOCUMENT::Transform(object);
				auto transform = DATA::readDescriptor<ECS::TransformComponent::Descriptor>(value);
				transform.LocalPosition = WorldPosition::fromScene(transform.LocalPosition, grid).offset;
				value = serde::serialize<Json>(transform);
				object["ParentId"] = rootId;
			}
			group.push_back(std::move(object));
		}
		DOCUMENT::Validate(persistent);
		auto& entries = document.at("Objects");
		entries.erase(
			std::remove_if(entries.begin(), entries.end(), [&](const auto& object) { return assigned.contains(DOCUMENT::Id(object.at("Id"))); }),
			entries.end());
		std::map<std::string, Json> prefabs;
		for (auto& [key, group] : groups) {
			DOCUMENT::Validate(group, rootId);
			const auto path = "/prefabs/" + name + "_" + std::to_string(key.first) + "_" + std::to_string(key.second) + ".prefab.json";
			DOCUMENT::IdMap remap;
			prefabs.emplace(path, DOCUMENT::MakePrefab(std::move(group), rootId, remap));
			grid.Cells.push_back({ key.first, key.second, path });
		}
		document["Streaming"] = serde::serialize<Json>(grid);
		SceneStreaming::validate(document, persistent);
		auto& fs = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
		const auto scenePath = "/scenes/" + name + ".json";
		const auto requireNew = [&](const std::string& path) {
			if (fs.isFileExist(path)) {
				throw std::runtime_error("Output already exists: " + path);
			}
		};
		requireNew(scenePath);
		for (const auto& [path, prefab] : prefabs) {
			requireNew(path);
		}
		for (const auto& [path, prefab] : prefabs) {
			fs.writeTextAtomic(path, prefab.dump(2)).get();
		}
		fs.writeTextAtomic(scenePath, document.dump(2)).get();
		return "Saved " + scenePath + " and " + std::to_string(prefabs.size()) + " cell prefabs.";
	}

	struct GridEditor {
		std::weak_ptr<void> lifetime = {};
		StreamingGrid grid = {};
		std::map<Key, std::string> cells = {};
		bool open = false;
		bool enabled = false;
		int radius = 6;
		int centerX = 0;
		int centerZ = 0;
		int selectedX = 0;
		int selectedZ = 0;
		std::string path = {};
		std::string error = {};
		std::string rootTag = "Stream";
		std::string outputName = "partitioned";

		void select(int x, int z) {
			selectedX = x;
			selectedZ = z;
			const auto it = cells.find({ x, z });
			path = it == cells.end() ? "" : it->second;
		}

		void load(const Scene& scene) {
			lifetime = scene.lifetime;
			const auto* streaming = scene.streaming();
			enabled = streaming != nullptr;
			grid = streaming ? streaming->configuration() : StreamingGrid {};
			cells.clear();
			for (const auto& cell : grid.Cells) {
				cells.emplace(Key { cell.X, cell.Z }, cell.Prefab);
			}
			centerX = grid.OriginX;
			centerZ = grid.OriginZ;
			select(centerX, centerZ);
			error.clear();
		}

		void syncCells() {
			grid.Cells.clear();
			for (const auto& [key, prefab] : cells) {
				grid.Cells.push_back({ key.first, key.second, prefab });
			}
		}
		void apply(SceneManager& manager) {
			try {
				if (enabled && cells.empty() && !grid.Terrain.Enabled) {
					throw std::runtime_error("Assign at least one prefab to the grid.");
				}
				syncCells();
				SceneStreaming::configure(manager, enabled ? &grid : nullptr);
				load(manager.getCurrentScene());
			} catch (const std::exception& e) {
				error = e.what();
			}
		}

		void canvas(const SceneStreaming* streaming) {
			ImGui::SetNextItemWidth(100);
			ImGui::InputInt("Center X", &centerX, 0);
			ImGui::SameLine();
			ImGui::SetNextItemWidth(100);
			ImGui::InputInt("Z##center", &centerZ, 0);
			ImGui::SameLine();
			if (ImGui::Button("Origin")) {
				centerX = grid.OriginX;
				centerZ = grid.OriginZ;
			}
			ImGui::SetNextItemWidth(130);
			ImGui::SliderInt("View radius", &radius, 2, 24);
			const float extent = std::clamp(ImGui::GetContentRegionAvail().x, 120.f, 390.f);
			const float pitch = extent / float(2 * radius + 1);
			auto* draw = ImGui::GetWindowDrawList();
			const auto start = ImGui::GetCursorScreenPos();
			ImGui::InvisibleButton("##grid", { extent, extent });
			const auto mouse = ImGui::GetIO().MousePos;
			const bool hovered = ImGui::IsItemHovered();
			const auto emptyCellColor = ImGui::GetColorU32(ImGuiCol_FrameBg);
			for (int row = 0; row <= radius * 2; ++row) {
				for (int col = 0; col <= radius * 2; ++col) {
					const auto x = std::int64_t(centerX) + col - radius;
					const auto z = std::int64_t(centerZ) + radius - row;
					if (!std::in_range<int>(x) || !std::in_range<int>(z)) {
						continue;
					}
					Key key { static_cast<int>(x), static_cast<int>(z) };
					const auto cell = cells.find(key);
					const auto status = streaming ? streaming->status(key.first, key.second) : CellStatus::Unloaded;
					auto color = cell == cells.end() ? emptyCellColor : IM_COL32(73, 117, 172, 255);
					if (status == CellStatus::Loaded) {
						color = IM_COL32(48, 147, 112, 255);
					}
					if (status == CellStatus::Failed) {
						color = IM_COL32(193, 71, 72, 255);
					}
					if (status == CellStatus::Preparing || status == CellStatus::Activating || status == CellStatus::Unloading) {
						color = IM_COL32(210, 154, 60, 255);
					}
					const ImVec2 a { start.x + col * pitch, start.y + row * pitch };
					const ImVec2 b { a.x + pitch - 1, a.y + pitch - 1 };
					draw->AddRectFilled(a, b, color);
					if (key == Key { centerX, centerZ }) {
						draw->AddCircleFilled({ a.x + pitch * .5f, a.y + pitch * .5f }, 2, IM_COL32_WHITE);
					}
					if (hovered && mouse.x >= a.x && mouse.x < b.x && mouse.y >= a.y && mouse.y < b.y) {
						ImGui::SetTooltip("X %d   Z %d\n%s", key.first, key.second, cell == cells.end() ? "Empty" : cell->second.c_str());
						if (ImGui::IsMouseClicked(0)) {
							select(key.first, key.second);
						}
					}
					if (key == Key { selectedX, selectedZ }) {
						draw->AddRect(a, b, IM_COL32_WHITE, 0, 0, 2);
					}
				}
			}
			ImGui::TextWrapped("Blue: assigned   Green: loaded   Gold: streaming   Red: failed");
			ImGui::Text("X %d   Z %d", selectedX, selectedZ);
			ImGui::SetNextItemWidth(-1);
			ImGui::InputTextWithHint("##prefab", "/prefabs/area.prefab.json", &path);
			if (ImGui::BeginDragDropTarget()) {
				if (const auto* payload = ImGui::AcceptDragDropPayload("DND_PREFAB_PATH")) {
					path = static_cast<const char*>(payload->Data);
				}
				ImGui::EndDragDropTarget();
			}
			ImGui::BeginDisabled(path.empty());
			if (ImGui::Button("Assign prefab")) {
				cells[{ selectedX, selectedZ }] = path;
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			if (ImGui::Button("Remove cell")) {
				cells.erase({ selectedX, selectedZ });
				path.clear();
			}
			ImGui::SameLine();
			ImGui::Text("%zu cells", cells.size());
		}

		void draw(SceneManager& manager) {
			auto& scene = manager.getCurrentScene();
			if (ImGui::Button("Streaming grid...")) {
				if (!open) {
					load(scene);
				}
				open = true;
			}
			if (!open) {
				return;
			}
			if (lifetime.lock() != scene.lifetime) {
				load(scene);
			}
			ImGui::SetNextWindowSize({ 445, 735 }, ImGuiCond_FirstUseEver);
			if (ImGui::Begin("Scene Streaming", &open)) {
				ImGui::Checkbox("Enable streaming", &enabled);
				if (enabled) {
					if (ImGui::CollapsingHeader("Settings")) {
						ImGui::InputFloat("Cell size", &grid.CellSize);
						ImGui::InputInt("Origin X", &grid.OriginX, 0);
						ImGui::InputInt("Origin Z", &grid.OriginZ, 0);
						ImGui::InputInt("Source ID (0 = camera)", &grid.SourceId, 0);
						auto& extra = grid.AdditionalSourceIds;
						for (std::size_t i = 0; i < extra.size(); ++i) {
							ImGui::PushID(static_cast<int>(i));
							ImGui::InputInt("Extra source", &extra[i], 0);
							ImGui::SameLine();
							const bool remove = ImGui::SmallButton("Remove");
							ImGui::PopID();
							if (remove) {
								extra.erase(extra.begin() + i);
								break;
							}
						}
						if (ImGui::SmallButton("Add streaming source")) {
							extra.push_back(0);
						}
						ImGui::InputInt("Load radius", &grid.LoadRadius);
						ImGui::InputInt("Unload radius", &grid.UnloadRadius);
						ImGui::InputInt("Steps per frame", &grid.ActivationBatch);
						ImGui::InputFloat("Budget (ms)", &grid.ActivationBudgetMs);
						ImGui::InputInt("Unload batch (0 = all)", &grid.UnloadBatch);
						ImGui::Checkbox("Keep cell state", &grid.KeepState);
						ImGui::Checkbox("Profile streaming", &grid.Profile);
					}
					if (const auto* streaming = scene.streaming(); streaming && streaming->configuration().Profile) {
						const auto& profile = streaming->profile();
						ImGui::Text("Cells: %zu active, %zu loaded, %zu unloaded", streaming->loadedCellCount(), profile.ActivatedCells,
							profile.UnloadedCells);
						ImGui::Text("Last / peak (ms)    Activate %.2f / %.2f", profile.LastActivationMs, profile.PeakActivationMs);
						ImGui::Text("Snapshot %.2f / %.2f   Unload %.2f / %.2f", profile.LastSnapshotMs, profile.PeakSnapshotMs, profile.LastUnloadMs,
							profile.PeakUnloadMs);
					}
					if (ImGui::CollapsingHeader("Procedural terrain")) {
						auto& terrain = grid.Terrain;
						ImGui::Checkbox("Generate a tile in every cell", &terrain.Enabled);
						if (terrain.Enabled) {
							ImGui::InputScalar("Seed", ImGuiDataType_U32, &terrain.Noise.Seed);
							ImGui::InputScalar("Resolution", ImGuiDataType_U32, &terrain.Resolution);
							ImGui::InputFloat("Base height", &terrain.Noise.BaseHeight);
							ImGui::InputFloat("Amplitude", &terrain.Noise.Amplitude);
							ImGui::InputFloat("Frequency", &terrain.Noise.Frequency, 0, 0, "%.5f");
							ImGui::InputText("Material", &terrain.Material);
							ImGui::InputFloat("Texture scale", &terrain.TextureScale);
							ImGui::TextWrapped("Each tile uses a power-of-two resolution from 2 to 256. Start at 32.");
						}
					}
					if (ImGui::CollapsingHeader("Partition a copy")) {
						ImGui::TextWrapped("Export tagged roots and their children to new cell prefabs. Export uses the draft grid and bakes "
										   "selected prefab instances.");
						ImGui::InputText("Root tag", &rootTag);
						ImGui::InputText("Output name", &outputName);
						ImGui::BeginDisabled(manager.isEditingLocked());
						if (ImGui::Button("Export new scene and prefabs")) {
							try {
								syncCells();
								error = exportPartition(manager, grid, rootTag, outputName);
							} catch (const std::exception& e) {
								error = e.what();
							}
						}
						ImGui::EndDisabled();
					}
					canvas(scene.streaming());
				}
				ImGui::Separator();
				ImGui::TextWrapped("Apply reloads the grid. Save the scene to keep your configuration.");
				if (!error.empty()) {
					ImGui::TextWrapped("%s", error.c_str());
				}
				ImGui::BeginDisabled(manager.isEditingLocked());
				if (ImGui::Button("Apply")) {
					apply(manager);
				}
				ImGui::EndDisabled();
				ImGui::SameLine();
				if (ImGui::Button("Revert draft")) {
					load(scene);
				}
			}
			ImGui::End();
		}
	};
}

void DrawStreamingGridEditor(SCENE_SYSTEM::SceneManager& manager) {
	static GridEditor editor;
	editor.draw(manager);
}
}
#endif
