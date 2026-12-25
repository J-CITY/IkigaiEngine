#pragma once
#ifdef USE_EDITOR
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>

namespace IKIGAI::EDITOR::PCG {
struct Evaluation;

inline constexpr std::size_t BakePointLimit = 1024;
inline constexpr std::size_t BakeObjectLimit = 4096;

// Requires a saved graph and an idle, non-streaming Edit scene.
std::string BakeBlockReason(std::string_view graphPath);
// Surface outputs require a freshness check before and after preparing the group.
// Returns the new group ID. Failures leave the scene and its history unchanged.
int Bake(const Evaluation& evaluation, std::string_view graphPath, const std::function<bool()>& previewCurrent = {});
}
#endif
