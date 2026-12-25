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
	ImGui::DockBuilderDockWindow("Scene Hierarchy###json-view/scene_hierarchy", hierarchy);
	ImGui::DockBuilderDockWindow("Component Inspector###json-view/component_inspector", inspector);
	ImGui::DockBuilderDockWindow("Environment", inspector);
	ImGui::DockBuilderDockWindow("Asset Browser###json-view/asset_browser", bottom);
	ImGui::DockBuilderDockWindow("Animation Editor###json-view/animation_editor", bottom);
	ImGui::DockBuilderDockWindow("Prefab Editor###json-view/prefab_source_editor", bottom);
#if USE_AI
	ImGui::DockBuilderDockWindow("Behavior Tree Editor###json-view/behavior_tree_editor", bottom);
#endif
#if USE_JSON_VIEWS && !defined(OCULUS)
	ImGui::DockBuilderDockWindow("Procedural Content Graph###json-view/pcg_editor", viewport);
#if USE_IKIGAI_SCRIPT
	ImGui::DockBuilderDockWindow("Visual Scripting Editor###json-view/visual_script_editor", viewport);
#endif
	ImGui::DockBuilderDockWindow("Build Manager###json-view/build_manager", viewport);
	ImGui::DockBuilderDockWindow("Render Pass Inspector###json-view/render_pass_inspector", inspector);
	ImGui::DockBuilderDockWindow("Frame Debugger###json-view/frame_debugger", bottom);
#endif
	ImGui::DockBuilderFinish(dockspaceId);
}
}
#endif
