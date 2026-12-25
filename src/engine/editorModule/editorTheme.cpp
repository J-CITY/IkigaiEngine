#include "editorTheme.h"

#ifdef USE_EDITOR
#include "imguiHelper/TextEditor.h"

namespace IKIGAI::EDITOR {
bool ModeButton(const char* label, bool selected, ImVec2 size) {
	if (!selected) {
		return ImGui::Button(label, size);
	}
	ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(48, 126, 190, 255));
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::GetStyleColorVec4(ImGuiCol_HeaderHovered));
	const bool pressed = ImGui::Button(label, size);
	ImGui::PopStyleColor(3);
	return pressed;
}

void ApplyTextEditorTheme(TextEditor& editor) {
	using Color = TextEditor::PaletteIndex;
	auto palette = editor.GetPalette();
	const auto setColor = [&](Color index, ImGuiCol source, float opacity = 1.0f) {
		auto color = ImGui::GetStyleColorVec4(source);
		color.w *= opacity;
		palette[static_cast<unsigned>(index)] = ImGui::ColorConvertFloat4ToU32(color);
	};
	setColor(Color::Default, ImGuiCol_Text);
	setColor(Color::LineNumber, ImGuiCol_TextDisabled);
	setColor(Color::Background, ImGuiCol_ChildBg);
	setColor(Color::Cursor, ImGuiCol_InputTextCursor);
	setColor(Color::Selection, ImGuiCol_TextSelectedBg);
	// The current line is drawn over the line number and debugger markers.
	setColor(Color::CurrentLineFill, ImGuiCol_CheckMark, 0.10f);
	setColor(Color::CurrentLineFillInactive, ImGuiCol_Text, 0.04f);
	setColor(Color::CurrentLineEdge, ImGuiCol_Border);
	editor.SetPalette(palette);
}
}
#endif
