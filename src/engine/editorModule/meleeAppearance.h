#pragma once
#if USE_PHYSICS_3D
namespace IKIGAI::ECS {
class MeleeComponent;
}
namespace IKIGAI::EDITOR {
void DrawMeleeAppearance(ECS::MeleeComponent& game);
void EndMeleeAppearance(ECS::MeleeComponent& game);
}
#endif
