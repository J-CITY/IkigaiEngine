#pragma once
#include "fracturePreparation.h"
#include <map>
namespace IKIGAI::DESTRUCTION {
struct DestructibleDefinition;
struct FractureHierarchy {
	std::map<std::uint32_t, PreparedFracture> cuts {};
	std::size_t bytes = 0;
};
// Two repeatable layouts per authored mesh. Each edge is in the parent's COM frame.
std::uint32_t fractureRoot(MATH::Vector3f position);
FractureHierarchy prepareHierarchy(
	const DestructibleDefinition& definition, unsigned depth, std::size_t capacity, const std::atomic<bool>& cancelled);
}
