#pragma once

#ifdef USE_EDITOR
#include "imgui.h"

namespace IKIGAI::EDITOR {
void ApplyDefaultEditorLayout(ImGuiID dockspaceId, ImVec2 size);
}
#endif
