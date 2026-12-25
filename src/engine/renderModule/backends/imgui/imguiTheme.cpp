#include "imguiTheme.h"
#include "imgui.h"

namespace IKIGAI::IMGUI {
namespace {
	ImVec4 color(unsigned int rgb, float alpha = 1.0f) {
		return { float((rgb >> 16) & 0xff) / 255.0f, float((rgb >> 8) & 0xff) / 255.0f, float(rgb & 0xff) / 255.0f, alpha };
	}
}

void ApplyTheme() {
	ImGuiStyle& style = ImGui::GetStyle();
	style.WindowPadding = { 12.0f, 10.0f };
	style.FramePadding = { 8.0f, 5.0f };
	style.CellPadding = { 8.0f, 5.0f };
	style.ItemSpacing = { 8.0f, 7.0f };
	style.ItemInnerSpacing = { 6.0f, 5.0f };
	style.IndentSpacing = 18.0f;
	style.ScrollbarSize = 11.0f;
	style.GrabMinSize = 9.0f;
	style.WindowBorderSize = 1.0f;
	style.ChildBorderSize = 0.0f;
	style.PopupBorderSize = 1.0f;
	style.FrameBorderSize = 0.0f;
	style.TabBarBorderSize = 1.0f;
	style.DockingSeparatorSize = 2.0f;
	style.WindowRounding = (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) ? 0.0f : 6.0f;
	style.ChildRounding = 5.0f;
	style.PopupRounding = 5.0f;
	style.FrameRounding = 4.0f;
	style.ScrollbarRounding = 5.0f;
	style.GrabRounding = 3.0f;
	style.TabRounding = 4.0f;
	style.WindowMenuButtonPosition = ImGuiDir_None;

	auto* colors = style.Colors;
	colors[ImGuiCol_Text] = color(0xe2e6ec);
	colors[ImGuiCol_TextDisabled] = color(0x89929f);
	colors[ImGuiCol_WindowBg] = color(0x1b1f25);
	colors[ImGuiCol_ChildBg] = color(0x171b20);
	colors[ImGuiCol_PopupBg] = color(0x252a32);
	colors[ImGuiCol_Border] = color(0x343a43);
	colors[ImGuiCol_BorderShadow] = color(0x000000, 0.0f);
	colors[ImGuiCol_FrameBg] = color(0x292f37);
	colors[ImGuiCol_FrameBgHovered] = color(0x363f4a);
	colors[ImGuiCol_FrameBgActive] = color(0x404b58);
	colors[ImGuiCol_TitleBg] = color(0x20252b);
	colors[ImGuiCol_TitleBgActive] = color(0x252b33);
	colors[ImGuiCol_TitleBgCollapsed] = color(0x20252b);
	colors[ImGuiCol_MenuBarBg] = color(0x171b20);
	colors[ImGuiCol_ScrollbarBg] = color(0x171b20);
	colors[ImGuiCol_ScrollbarGrab] = color(0x424a55);
	colors[ImGuiCol_ScrollbarGrabHovered] = color(0x566170);
	colors[ImGuiCol_ScrollbarGrabActive] = color(0x667587);
	colors[ImGuiCol_CheckMark] = color(0x64b5ff);
	colors[ImGuiCol_SliderGrab] = color(0x4d9eea);
	colors[ImGuiCol_SliderGrabActive] = color(0x72baff);
	colors[ImGuiCol_Button] = color(0x303741);
	colors[ImGuiCol_ButtonHovered] = color(0x3c4652);
	colors[ImGuiCol_ButtonActive] = color(0x48596b);
	colors[ImGuiCol_Header] = color(0x2b3744);
	colors[ImGuiCol_HeaderHovered] = color(0x344a5f);
	colors[ImGuiCol_HeaderActive] = color(0x2868a1);
	colors[ImGuiCol_Separator] = color(0x343a43);
	colors[ImGuiCol_SeparatorHovered] = color(0x4c83b1);
	colors[ImGuiCol_SeparatorActive] = color(0x64b5ff);
	colors[ImGuiCol_ResizeGrip] = color(0x5b9ed0, 0.35f);
	colors[ImGuiCol_ResizeGripHovered] = color(0x64b5ff, 0.65f);
	colors[ImGuiCol_ResizeGripActive] = color(0x64b5ff);
	colors[ImGuiCol_InputTextCursor] = color(0x80c4ff);
	colors[ImGuiCol_Tab] = color(0x20252b);
	colors[ImGuiCol_TabHovered] = color(0x303f4e);
	colors[ImGuiCol_TabSelected] = color(0x303943);
	colors[ImGuiCol_TabSelectedOverline] = color(0x64b5ff);
	colors[ImGuiCol_TabDimmed] = color(0x1b1f25);
	colors[ImGuiCol_TabDimmedSelected] = color(0x282e36);
	colors[ImGuiCol_TabDimmedSelectedOverline] = color(0x56697a);
	colors[ImGuiCol_DockingPreview] = color(0x3496ed, 0.50f);
	colors[ImGuiCol_DockingEmptyBg] = color(0x15191e);
	colors[ImGuiCol_PlotLines] = color(0x79b9e8);
	colors[ImGuiCol_PlotLinesHovered] = color(0x9cd2f6);
	colors[ImGuiCol_PlotHistogram] = color(0x64b5ff);
	colors[ImGuiCol_PlotHistogramHovered] = color(0x8dcbff);
	colors[ImGuiCol_TableHeaderBg] = color(0x252b33);
	colors[ImGuiCol_TableBorderStrong] = color(0x343a43);
	colors[ImGuiCol_TableBorderLight] = color(0x2c323b);
	colors[ImGuiCol_TableRowBg] = color(0x000000, 0.0f);
	colors[ImGuiCol_TableRowBgAlt] = color(0xffffff, 0.025f);
	colors[ImGuiCol_TextLink] = color(0x80c4ff);
	colors[ImGuiCol_TextSelectedBg] = color(0x2878b9, 0.40f);
	colors[ImGuiCol_TreeLines] = colors[ImGuiCol_ScrollbarGrab];
	colors[ImGuiCol_DragDropTarget] = color(0x80c4ff);
	colors[ImGuiCol_DragDropTargetBg] = color(0x3496ed, 0.20f);
	colors[ImGuiCol_UnsavedMarker] = color(0xffc752);
	colors[ImGuiCol_NavCursor] = color(0x64b5ff);
	colors[ImGuiCol_NavWindowingHighlight] = color(0x80c4ff, 0.85f);
	colors[ImGuiCol_NavWindowingDimBg] = color(0x101419, 0.45f);
	colors[ImGuiCol_ModalWindowDimBg] = color(0x101419, 0.65f);
}
}
