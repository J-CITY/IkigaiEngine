#include "meleeSettingsWindow.h"
#include "meleeAppearance.h"
#include "meleeCoopWindow.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/meleeComponent.h"
#include "sceneModule/scene.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <imgui.h>

namespace IKIGAI::EDITOR {
namespace {
	constexpr ImVec4 accent { .42f, .9f, .71f, 1.f };
	void heading(const char* name) {
		ImGui::Spacing();
		ImGui::TextColored(accent, "%s", name);
		ImGui::Separator();
	}
	bool slider(const char* label, float& value, float minimum, float maximum, const char* hint, const char* format = "%.2f x") {
		ImGui::PushID(label);
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(label);
		if (ImGui::IsItemHovered()) {
			ImGui::SetTooltip("%s", hint);
		}
		ImGui::SameLine(184.f);
		ImGui::SetNextItemWidth(-72.f);
		const bool changed = ImGui::SliderFloat("##value", &value, minimum, maximum, "", ImGuiSliderFlags_NoInput);
		if (ImGui::IsItemHovered()) {
			ImGui::SetTooltip("%s", hint);
		}
		ImGui::SameLine();
		ImGui::Text(format, value);
		ImGui::PopID();
		return changed;
	}
	void drawCombatHud(const ECS::MeleeComponent& game) {
		const auto* screen = ImGui::GetMainViewport();
		const ImVec2 centre { screen->Pos.x + screen->Size.x * .5f, screen->Pos.y + screen->Size.y * .5f };
		auto* draw = ImGui::GetForegroundDrawList();
		const auto mint = IM_COL32(90, 226, 181, 255);
		const auto gold = IM_COL32(255, 194, 79, 255);
		const auto red = IM_COL32(255, 113, 100, 255);
		const auto white = IM_COL32(243, 248, 255, 255);
		const auto dark = IM_COL32(15, 25, 35, 225);
		if (game.hitFlash > 0.f || game.parryFlash > 0.f) {
			const float size = game.parryFlash > 0.f ? 17.f : 9.f + 6.f * game.impactPower;
			for (float x : { -1.f, 1.f }) {
				for (float y : { -1.f, 1.f }) {
					const ImVec2 start { centre.x + x * 6.f, centre.y + y * 6.f };
					const ImVec2 end { centre.x + x * size, centre.y + y * size };
					draw->AddLine(start, end, dark, 4.f);
					draw->AddLine(start, end, game.parryFlash > 0.f ? mint : gold, 2.f);
				}
			}
		}
		const char* message = game.respawn > 0.f ? "Возрождение"
			: game.parryFlash > 0.f				 ? "Парирование"
			: game.guardBreak > 0.f				 ? "Защита пробита"
			: game.braced						 ? "Хват двумя руками"
			: game.blocking						 ? "Блок"
			: game.grabbed >= 0					 ? "Захват"
												 : nullptr;
		if (message) {
			const float x = centre.x - ImGui::CalcTextSize(message).x * .5f;
			draw->AddRectFilled({ x - 8, centre.y + 24 }, { 2 * centre.x - x + 8, centre.y + 51 }, dark, 5.f);
			draw->AddText({ x, centre.y + 30 }, game.guardBreak > 0.f ? red : white, message);
		}
		const auto bar = [&](float x, float y, float amount, ImU32 colour) {
			draw->AddRectFilled({ x, y }, { x + 146, y + 5 }, IM_COL32(85, 99, 117, 205), 3.f);
			draw->AddRectFilled({ x, y }, { x + 146 * std::clamp(amount, 0.f, 1.f), y + 5 }, colour, 3.f);
		};
		const float y = screen->Pos.y + screen->Size.y - 75.f;
		const auto panel = [&](const ECS::MeleeComponent::Hand& hand, bool left) {
			if (hand.held < 0 || size_t(hand.held) >= game.wear.size()) {
				return;
			}
			const int index = hand.held;
			const float x = screen->Pos.x + (left ? 30.f : screen->Size.x - 176.f);
			const float remaining = game.wear[index].remaining / game.settings.Weapons[index].Durability;
			const auto colour = remaining <= .25f ? red : gold;
			draw->AddRectFilled({ x - 12, y - 9 }, { x + 158, y + 58 }, dark, 8.f);
			const auto& item = game.bodies[index];
			if (item) {
				draw->AddText({ x, y }, white, item->obj->getName().c_str());
			}
			char value[24] {};
			std::snprintf(value, sizeof(value), "%.0f%%", std::ceil(100.f * remaining));
			draw->AddText({ x + 146 - ImGui::CalcTextSize(value).x, y }, colour, value);
			bar(x, y + 23, remaining, colour);
			bar(x, y + 37, hand.grip.stability * .01f, hand.grip.stability < 35.f ? red : mint);
			if (hand.charging) {
				bar(centre.x - 73, centre.y + 58, hand.charge / .58f, white);
			}
		};
		panel(game.right, false);
		panel(game.left, true);
		if (game.health < game.tuning.MaxHealth || game.strain > .35f) {
			draw->AddRectFilled({ centre.x - 85, y + 10 }, { centre.x + 85, y + 52 }, dark, 6.f);
			bar(centre.x - 73, y + 22, game.health / game.tuning.MaxHealth, red);
			bar(centre.x - 73, y + 36, 1.f - game.strain, mint);
		}
	}
	void drawControls(ECS::MeleeComponent& game) {
		auto values = game.tuning;
		bool changed = false;
		const auto held = game.right.held >= 0 ? game.bodies[game.right.held] : nullptr;
		ImGui::TextColored(accent, "HP  %.0f / %.0f", game.health, values.MaxHealth);
		ImGui::SameLine(184.f);
		if (game.respawn > 0.f) {
			ImGui::Text("Возрождение через %.1f с", game.respawn);
		}
		else if (held && held->body()) {
			ImGui::Text("%s   %.1f кг", held->obj->getName().c_str(), held->body()->getMass());
		}
		else {
			ImGui::TextDisabled("Оружие не выбрано");
		}
		bool preview = false;
		if (ImGui::BeginTabBar("Sections")) {
			if (ImGui::BeginTabItem("Бой")) {
				heading("Руки");
				changed |= slider("Чувствительность", values.Sensitivity, .25f, 3.f, "Чем выше, тем медленнее можно вести мышь при замахе.");
				changed |= slider("Вылет руки", values.Reach, 0.f, .65f, "Дополнительная длина замаха при повороте и ударе.", "%.2f м");
				changed |= slider("Мягкость хвата", values.Softness, 0.f, 1.f, "Чем выше, тем сильнее рука отстаёт и пружинит.", "%.2f");
				heading("Оружие");
				changed |= slider("Темп замаха", values.SwingSpeed, .5f, 2.f, "Скорость удара по ЛКМ. На цепь бензопилы не влияет.");
				changed |= slider("Урон", values.Damage, .1f, 3.f, "Множитель урона оружия в руке.");
				changed |= slider("Отдача", values.Recoil, 0.f, 2.f, "Насколько оружие увлекает за собой персонажа.");
				changed |= slider("Износ", values.WearRate, 0.f, 5.f, "При нуле прочность не расходуется.");
				changed |= slider("Отклик удара", values.Feedback, 0.f, 1.f, "Задержка оружия и отдача в момент попадания.", "%.2f");
				changed |= ImGui::Checkbox("Выбивание при ударе по руке или рукояти", &values.DisarmOnImpact);
				ImGui::BeginDisabled(!values.DisarmOnImpact);
				changed |= slider("Шанс выбивания", values.DisarmChance, 0.f, 100.f, "Одна попытка за удар по рукояти или держащей руке.", "%.0f %%");
				ImGui::EndDisabled();
				heading("Персонаж");
				changed |= slider("Скорость", values.Speed, .25f, 2.f, "Скорость ходьбы, бега и спринта.");
				changed |= slider("Сила", values.Strength, .25f, 3.f, "Урон и импульс в ближнем бою, сила толчка и дальность броска.");
				changed |= slider("Запас здоровья", values.MaxHealth, 1.f, 500.f, "Меняет максимум, сохраняя долю здоровья.", "%.0f HP");
				ImGui::Spacing();
				ImGui::Separator();
				ImGui::Spacing();
				if (ImGui::Button("Сбросить", { 158, 30 })) {
					values = game.settings.Player;
					changed = true;
				}
				ImGui::SameLine(184.f);
				if (ImGui::Button("Закрыть   [F4]", { -1, 30 })) {
					game.settingsOpen = false;
				}
				ImGui::TextDisabled("Настройки действуют до перезапуска сцены.");
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Облик")) {
				preview = true;
				DrawMeleeAppearance(game);
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Кооп")) {
				DrawMeleeCoop(game);
				ImGui::EndTabItem();
			}
			if (ImGui::BeginTabItem("Управление")) {
				heading("Руки");
				ImGui::TextWrapped("E   Поднять или отпустить предмет. Удерживайте ПКМ для левой руки.");
				ImGui::TextWrapped("Q   Бросить. ПКМ + Q для левой руки.");
				ImGui::TextWrapped("Колесо   Сменить дистанцию. X   Схватить персонажа свободной левой рукой.");
				heading("Бой");
				ImGui::TextWrapped(
					"ЛКМ / ПКМ   Удар правой или левой рукой. Зажмите, отведите мышь и отпустите для направленного удара. W с мечом для выпада.");
				ImGui::TextWrapped(
					"ПКМ со свободной рукой   Хват двумя руками. V   Блок. Встретьте удар в начале блока для парирования. F   Толчок.");
				heading("Индикаторы");
				ImGui::TextWrapped("Золотая полоска показывает прочность, зелёная показывает хват. После поломки оружие вернётся через 5 секунд.");
				ImGui::EndTabItem();
			}
			ImGui::EndTabBar();
		}
		if (!preview || !game.settingsOpen) {
			EndMeleeAppearance(game);
		}
		if (changed) {
			game.setTuning(values);
		}
	}
}
void DrawMeleeSettings(ECS::MeleeComponent& game) {
	if (ImGui::IsKeyPressed(ImGuiKey_F4, false) && !ImGui::GetIO().KeyAlt) {
		game.settingsOpen = !game.settingsOpen;
	}
	if (!game.settingsOpen || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
		game.settingsOpen = false;
		EndMeleeAppearance(game);
		drawCombatHud(game);
		return;
	}
	const auto* screen = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos({ screen->WorkPos.x + 16.f, screen->WorkPos.y + 16.f }, ImGuiCond_Appearing);
	ImGui::SetNextWindowSizeConstraints({ 446.f, 0.f }, { 446.f, std::max(140.f, screen->WorkSize.y - 32.f) });
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 16.f, 12.f });
	ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.f);
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 8.f, 5.f });
	ImGui::PushStyleColor(ImGuiCol_SliderGrab, accent);
	ImGui::PushStyleColor(ImGuiCol_CheckMark, accent);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, { .07f, .10f, .14f, .98f });
	constexpr auto flags
		= ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
	if (ImGui::Begin("Knockdown   /   Настройки боя###MeleeSettings", &game.settingsOpen, flags)) {
		drawControls(game);
	}
	ImGui::End();
	if (!game.settingsOpen) {
		EndMeleeAppearance(game);
	}
	ImGui::PopStyleColor(3);
	ImGui::PopStyleVar(3);
}
}
#endif
