#pragma once
#include "sceneDocument.h"
namespace IKIGAI::SCENE_SYSTEM::DOCUMENT {
Json ReadPrefabAsset(const std::string& path);
Json MakeVariant(const Json& parent, const Json& reference);
}
