#ifdef USE_EDITOR
#include "tilePainter.h"
#include "coreModule/ecs/components/tileMapComponent.h"
#include "editorRender.h"
#include "imgui.h"
#include "prefabEditor.h"
#include "sceneModule/scene.h"
#include <algorithm>
namespace IKIGAI::EDITOR {
namespace {
	using DRAW2D::Cell;
	using ECS::TileMapComponent;
	class PaintCommand final : public ICommand {
	public:
		PaintCommand(const std::shared_ptr<ECS::Object>& owner, std::weak_ptr<void> scene, std::vector<Cell> cells, int before, int after)
			: mOwner(owner)
			, mScene(scene)
			, mCells(std::move(cells))
			, mBefore(before)
			, mAfter(after) {
			mHandle = owner->getWorld().getComponentManager()->getComponentHandle<TileMapComponent>(owner->getID());
		}
		void execute() override {
			apply(mAfter);
		}
		void undo() override {
			apply(mBefore);
		}
		std::string getName() const override {
			return "Paint tiles";
		}

	private:
		void apply(int id) {
			if (auto owner = mOwner.lock(); owner && owner->isAlive() && !mScene.expired() && !PREFABS::Locked(*owner)) {
				if (auto* map = owner->getWorld().getComponentManager()->resolveComponent(mHandle)) {
					map->grid().paint(mCells, id);
				}
			}
		}
		ECS::ComponentHandle<TileMapComponent> mHandle {};
		std::weak_ptr<ECS::Object> mOwner {};
		std::weak_ptr<void> mScene {};
		std::vector<Cell> mCells {};
		int mBefore = 0;
		int mAfter = 0;
	};
	std::vector<Cell> region(const TileMapComponent& map, Cell start, bool fill) {
		std::vector<Cell> result { start };
		if (!fill) {
			return result;
		}
		const auto& s = map.settings();
		auto& grid = map.grid();
		const auto id = grid.get(start);
		std::vector<bool> seen(grid.cells().size(), false);
		seen[start.y * s.Width + start.x] = true;
		for (size_t i = 0; i < result.size(); ++i) {
			auto c = result[i];
			for (auto next : { Cell { c.x - 1, c.y }, Cell { c.x + 1, c.y }, Cell { c.x, c.y - 1 }, Cell { c.x, c.y + 1 } }) {
				if (next.x < 0 || next.x >= s.Width || next.y < 0 || next.y >= s.Height) {
					continue;
				}
				int k = next.y * s.Width + next.x;
				if (seen[k] || grid.get(next) != id) {
					continue;
				}
				seen[k] = true;
				result.push_back(next);
			}
		}
		return result;
	}
}
void TilePainter::draw(SCENE_SYSTEM::Scene& scene) {
	if (!open) {
		return;
	}
	ImGui::SetNextWindowSize({ 520, 365 }, ImGuiCond_FirstUseEver);
	if (!ImGui::Begin("Tile painter", &open)) {
		ImGui::End();
		return;
	}
	std::shared_ptr<ECS::Object> chosen;
	for (auto& o : scene.getObjects()) {
		if (o->getComponent<TileMapComponent>() && (!chosen || o->getIDInt() == mObject)) {
			chosen = o;
		}
	}
	if (!chosen) {
		ImGui::TextDisabled("Add a TileMapComponent to the scene.");
		ImGui::End();
		return;
	}
	if (ImGui::BeginCombo("Layer", chosen->getName().c_str())) {
		for (auto& o : scene.getObjects()) {
			if (o->getComponent<TileMapComponent>()) {
				ImGui::PushID(o.get());
				if (ImGui::Selectable(o->getName().c_str(), chosen == o)) {
					chosen = o;
					mObject = o->getIDInt();
				}
				ImGui::PopID();
			}
		}
		ImGui::EndCombo();
	}
	auto map = chosen->getComponent<TileMapComponent>();
	auto& s = map->settings();
	mBrush = std::clamp(mBrush, 0, int(s.Tiles.size()));
	ImGui::SliderInt("Tile ID", &mBrush, 0, int(s.Tiles.size()));
	ImGui::SliderInt("Zoom", &mScale, 5, 36);
	ImGui::Checkbox("Flood fill", &mFill);
	ImGui::SameLine();
	ImGui::TextDisabled("0 erases   Right-click picks   Ctrl+Z undoes");
	if (mBrush > 0) {
		ImGui::Text(
			"Frame %d    %s    Cost %.1f", s.Tiles[mBrush - 1].frame, s.Tiles[mBrush - 1].solid ? "Solid" : "Walkable", s.Tiles[mBrush - 1].cost);
	}
	if (ImGui::BeginChild("Grid", { 0, 0 }, true, ImGuiWindowFlags_HorizontalScrollbar)) {
		auto origin = ImGui::GetCursorScreenPos();
		auto mouse = ImGui::GetIO().MousePos;
		float d = float(mScale);
		ImGui::InvisibleButton("Paint", { s.Width * d, s.Height * d });
		auto* draw = ImGui::GetWindowDrawList();
		auto low = draw->GetClipRectMin();
		auto high = draw->GetClipRectMax();
		const auto emptyTileColor = ImGui::GetColorU32(ImGuiCol_FrameBg);
		for (int y = std::max(0, int((low.y - origin.y) / d)); y < std::min(s.Height, int((high.y - origin.y) / d) + 1); ++y) {
			for (int x = std::max(0, int((low.x - origin.x) / d)); x < std::min(s.Width, int((high.x - origin.x) / d) + 1); ++x) {
				int id = map->grid().get({ x, y });
				ImVec2 a { origin.x + x * d, origin.y + y * d };
				ImVec2 b { a.x + d - 1, a.y + d - 1 };
				const auto color = id
					? static_cast<ImU32>(ImColor::HSV(std::fmod(.53f + .618034f * id, 1.f), .53f, s.Tiles[id - 1].solid ? .66f : .95f))
					: emptyTileColor;
				draw->AddRectFilled(a, b, color);
				if (id && mScale >= 18) {
					draw->AddText(a, IM_COL32(255, 255, 255, 255), std::to_string(id).c_str());
				}
			}
		}
		if (ImGui::IsItemHovered()) {
			Cell c { int((mouse.x - origin.x) / d), int((mouse.y - origin.y) / d) };
			int before = map->grid().get(c);
			ImGui::SetTooltip("(%d, %d)  Tile %d  Mask %d", c.x, c.y, before, map->grid().mask(c));
			if (ImGui::IsMouseClicked(1)) {
				mBrush = before;
			}
			if ((mFill ? ImGui::IsMouseClicked(0) : ImGui::IsMouseDown(0)) && before != mBrush && !PREFABS::Locked(*chosen)) {
				EditorRender::GlobalState.mCommandHistory.addCommand(
					std::make_unique<PaintCommand>(chosen, scene.lifetime, region(*map, c, mFill), before, mBrush));
			}
		}
	}
	ImGui::EndChild();
	ImGui::End();
}
}
#endif
