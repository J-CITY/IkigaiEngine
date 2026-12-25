#pragma once
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::SURFACE {
struct Settings;
}
namespace IKIGAI::ECS {
class SurfaceComponent;
class ChunkModelRenderer;
class FoliageComponent;
}
namespace IKIGAI::EDITOR {
void ValidateSurfaceSettings(SCENE_SYSTEM::Scene& scene, const ECS::SurfaceComponent& component, const SURFACE::Settings& settings);
void DrawSurfaceEditor(ECS::SurfaceComponent& component);
void DrawSurfaceEditor(ECS::ChunkModelRenderer& component);
void DrawSurfaceEditor(ECS::FoliageComponent& component);
}
