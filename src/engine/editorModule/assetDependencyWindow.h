#pragma once
#ifdef USE_EDITOR
#include <string>
namespace IKIGAI::EDITOR {
void DrawAssetDependencies();
void SelectDependencyAsset(const std::string& path);
}
#endif
