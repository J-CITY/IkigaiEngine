#pragma once
#include "planeSlicer.h"

namespace IKIGAI::DESTRUCTION {
// Adds chips to a render copy only. Positions on the two sides of a UV seam must agree.
void chipFractureEdges(FractureMesh& renderMesh, unsigned interiorMaterial, float relief);
}
