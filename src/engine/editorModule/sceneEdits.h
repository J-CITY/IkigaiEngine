#pragma once
#ifdef USE_EDITOR
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <typeindex>
#include <vector>

namespace IKIGAI::ECS {
class Object;
}

namespace IKIGAI::EDITOR {
enum class InsertObject { Root, Child, Before, After };
void SetSelection(std::vector<int> ids);
void SyncSelection();
bool IsSelected(int id);
void SelectObject(int id, bool toggle, bool extend, std::span<const int> visible = {});
std::vector<std::shared_ptr<ECS::Object>> SelectionRoots();
void CopySelection();
bool CanPasteSelection();
void PasteSelection();
void DuplicateSelection();
void DeleteSelection();
void SetSelectionFlag(bool activeFlag, bool value);
void CreateSceneObject(InsertObject placement, int anchor = -1);
void CreateSceneScript(std::string_view componentName);
void RenameObject(ECS::Object& object, std::string name);
void SetObjectTag(ECS::Object& object, std::string tag);
void SetObjectActive(ECS::Object& object, bool active);
void SetObjectVisible(ECS::Object& object, bool visible);
void AddSceneComponent(ECS::Object& object, const std::string& name);
void RemoveSceneComponent(ECS::Object& object, std::type_index type);
}
#endif
