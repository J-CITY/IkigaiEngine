#pragma once

#ifdef USE_EDITOR
#include "imgui.h"

class TextEditor;

namespace IKIGAI::EDITOR {
bool ModeButton(const char* label, bool selected, ImVec2 size = {});
void ApplyTextEditorTheme(TextEditor& editor);
}
#endif
