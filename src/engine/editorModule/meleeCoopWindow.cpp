#include "meleeCoopWindow.h"
#if USE_PHYSICS_3D
#include "coreModule/ecs/components/meleeComponent.h"
#include <imgui.h>

namespace IKIGAI::EDITOR {
void DrawMeleeCoop(ECS::MeleeComponent& game) {
	auto& coop = game.coop;
	ImGui::TextWrapped("%s", coop.status());
#ifdef _WIN32
	if (coop.isHost() || coop.isClient()) {
		if (ImGui::Button(coop.isHost() ? "Завершить сессию" : "Отключиться")) {
			coop.stop();
		}
	}
	else {
		if (ImGui::Button("Создать игру")) {
			coop.host();
		}
		ImGui::SameLine();
		if (ImGui::Button("Подключиться")) {
			coop.join();
		}
	}
	ImGui::TextWrapped("Для двух окон на этом ПК. Создайте игру в первом окне и подключитесь во втором. У гостя доступна правая рука.");
#ifdef USE_SDL
	if (coop.isClient()) {
		ImGui::TextWrapped("Закройте F4 и переключитесь в окно хоста. Гость играет с геймпада в фоне. В активном окне доступны клавиатура и мышь.");
		ImGui::TextWrapped("Левый стик — движение, нажатие — бег. Правый — обзор. A — прыжок, X — подбор, B — бросок, Y — толчок.");
		ImGui::TextWrapped("RT — удар или пила, LT — блок, RB — захват.");
	}
#endif
#else
	ImGui::TextWrapped("Локальная сессия доступна в сборке для Windows.");
#endif
}
}
#endif
