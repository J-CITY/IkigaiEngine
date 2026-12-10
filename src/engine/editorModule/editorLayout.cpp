#include "editorLayout.h"

#ifdef USE_EDITOR
#include "IconsFontAwesome5.h"
#include "imgui_internal.h"

namespace IKIGAI::EDITOR {
void ApplyDefaultEditorLayout(ImGuiID dockspaceId, ImVec2 size) {
	ImGui::DockBuilderRemoveNodeChildNodes(dockspaceId);
	ImGui::DockBuilderSetNodeSize(dockspaceId, size);

	ImGuiID right = 0;
	ImGuiID center = 0;
	ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Right, 0.28f, &right, &center);
	ImGuiID bottom = 0;
	ImGuiID viewport = 0;
	ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.27f, &bottom, &viewport);
	ImGuiID inspector = 0;
	ImGuiID hierarchy = 0;
	ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.61f, &inspector, &hierarchy);

	ImGui::DockBuilderDockWindow("Game", viewport);
	ImGui::DockBuilderDockWindow("Scene Hierarchy", hierarchy);
	ImGui::DockBuilderDockWindow(ICON_FA_DATABASE " Component Inspector V2", inspector);
	ImGui::DockBuilderDockWindow("Environment", inspector);
	ImGui::DockBuilderDockWindow("File Browser", bottom);
	ImGui::DockBuilderDockWindow("Timeline Animation", bottom);
	ImGui::DockBuilderFinish(dockspaceId);
}
}
#endif
