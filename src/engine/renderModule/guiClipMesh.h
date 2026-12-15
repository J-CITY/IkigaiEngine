#pragma once
#include "guiModule/guiGeometry.h"
#include "vertex.h"
namespace IKIGAI::RENDER {
std::vector<unsigned> clipGuiMesh(
	std::vector<Vertex>& vertices, std::span<const unsigned> indices, const GUI::ClipBounds& bounds, bool premultiplied = false);
// Vertices have already been transformed to screen pixels or world coordinates.
std::vector<unsigned> clipGuiMesh(std::vector<Vertex>& vertices, std::span<const unsigned> indices, std::span<const GUI::ClipPlane> planes);
}
