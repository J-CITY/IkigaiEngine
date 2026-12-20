#pragma once
#if USE_PHYSICS_3D
namespace IKIGAI::ECS {
class MeleeComponent;
}
namespace IKIGAI::EDITOR {
void DrawMeleeCoop(ECS::MeleeComponent& game);
}
#endif
