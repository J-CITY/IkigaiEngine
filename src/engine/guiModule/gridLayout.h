#pragma once
#include "flexLayout.h"
namespace IKIGAI::GUI {
inline constexpr int MaxGridTracks = 1024;
FlexResult solveGrid(MATH::Vector2f available, const FlexStyle& style, std::span<const FlexItem> items, const MeasureHeight& measureHeight = {});
// Select a neighbour by the arranged rectangles, including cells spanning more than one track.
std::optional<size_t> gridNeighbour(const FlexBox& origin, std::span<const FlexBox> candidates, int dx, int dy);
}
