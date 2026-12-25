#pragma once

namespace IKIGAI::RENDER {
class MaterialInterface;
struct MaterialResource;
}
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::EDITOR {
void DrawLayeredMaterialPlayground(SCENE_SYSTEM::Scene& scene);
void DrawCarLayerCheats(SCENE_SYSTEM::Scene& scene);
void DrawMaterialFields(RENDER::MaterialResource& draft, const RENDER::MaterialResource& parent, bool layers);
void DrawPbrMaterialEditor(RENDER::MaterialInterface& material);
}
