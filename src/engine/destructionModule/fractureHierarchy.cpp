#include "fractureHierarchy.h"
#include "collisionModule/convexCollision.h"
#include "destructibleDefinition.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>

namespace IKIGAI::DESTRUCTION {
namespace {
	using Vec3 = MATH::Vector3f;
	std::size_t residentBytes(const PreparedFracture& cut) {
		auto bytes = sizeof(PreparedFracture) + sizeof(PreparedPiece) * cut.pieces.capacity() + 64;
		for (const auto& piece : cut.pieces) {
			const auto& mesh = piece.mesh;
			bytes += pieceBytes(mesh, piece.geometry.shape);
			bytes += (mesh.vertices.capacity() - mesh.vertices.size()) * sizeof(FractureVertex);
			bytes += (mesh.indices.capacity() - mesh.indices.size() + mesh.materials.capacity() - mesh.materials.size()) * sizeof(unsigned);
			if (piece.geometry.shape.kind == COLLISION::Shape3D::Kind::Convex) {
				const auto& hull = *piece.geometry.shape.polyhedron;
				bytes += sizeof(hull) + hull.vertices.capacity() * sizeof(hull.vertices.front())
					+ hull.triangles.capacity() * sizeof(hull.triangles.front()) + hull.faces.capacity() * sizeof(hull.faces.front())
					+ hull.edges.capacity() * sizeof(hull.edges.front());
				for (const auto& face : hull.faces) {
					bytes += face.vertices.capacity() * sizeof(unsigned);
				}
			}
			bytes += piece.uploads.capacity() * sizeof(PreparedPiece::UploadBatch);
			for (const auto& upload : piece.uploads) {
				bytes += upload.vertices.capacity() * sizeof(FractureVertex) + upload.indices.capacity() * sizeof(unsigned);
			}
		}
		return bytes;
	}

	PreparedFracture split(const DestructibleDefinition& def, const FractureMesh& mesh, std::uint32_t node, const std::atomic<bool>& cancelled) {
		FractureSnapshot snapshot {};
		snapshot.mesh = mesh;
		snapshot.settings = def.slicing;
		snapshot.interiorRelief = def.settings.InteriorRelief;
		snapshot.concave = def.concave;
		Vec3 span {};
		for (const auto& vertex : mesh.vertices) {
			for (unsigned i = 0; i < 3; ++i) {
				span[i] = std::max(span[i], std::abs(vertex.position[i]));
			}
		}
		std::array<unsigned, 3> axes { 0, 1, 2 };
		std::stable_sort(axes.begin(), axes.end(), [&](unsigned a, unsigned b) { return span[a] > span[b]; });
		// Off-centre cuts across the two wide dimensions avoid peeling the
		// thin surface of walls. Retry near seams with a different plane.
		for (unsigned attempt = 0; attempt < 3 && !cancelled.load(); ++attempt) {
			const auto seed = (node * 2654435761u + attempt * 2246822519u);
			const auto primary = axes[attempt == 1 ? 1 : 0];
			Vec3 axis {};
			axis[primary] = 1;
			axis[axes[attempt == 1 ? 0 : 1]] = (seed & 1u ? 1.f : -1.f) * (.26f + .54f * float((seed >> 8) & 255u) / 255.f);
			axis[axes[2]] = .09f * float(int((seed >> 18) & 7u) - 3);
			axis.normalise();
			snapshot.normal = axis;
			snapshot.point = axis * (span[primary] * (float((seed >> 24) & 255u) / 255.f - .5f) * .38f);
			auto cut = prepareFracture(snapshot, &cancelled);
			if (cut.status == SliceStatus::Split && cut.pieces.size() >= 2 && cut.pieces.size() <= def.settings.MaximumPieces) {
				cut.cookingMilliseconds = 0;
				cut.slicingMilliseconds = 0;
				return cut;
			}
		}
		return {};
	}
}
std::uint32_t fractureRoot(Vec3 position) {
	const auto cell = std::floor(double(position.x) * 1.7) + std::floor(double(position.y) * .9) + std::floor(double(position.z) * .7);
	return std::fmod(std::abs(cell), 2.) >= 1. ? 2u : 1u;
}
FractureHierarchy prepareHierarchy(const DestructibleDefinition& def, unsigned depth, std::size_t capacity, const std::atomic<bool>& cancelled) {
	struct Node {
		const FractureMesh* mesh = nullptr;
		std::uint32_t key = 0;
		unsigned level = 0;
	};
	FractureHierarchy tree {};
	depth = std::min({ depth, 4u, def.settings.MaximumDepth });
	if (!depth || !capacity) {
		return tree;
	}
	std::deque<Node> queue { { &def.mesh, 1, 1 }, { &def.mesh, 2, 1 } };
	std::uint32_t next = 3;
	// Breadth first so small budgets keep the coarse levels of both layouts.
	// Map nodes own the meshes referenced by the queue until the build ends.
	while (!queue.empty() && !cancelled.load()) {
		const auto node = queue.front();
		queue.pop_front();
		auto cut = split(def, *node.mesh, node.key, cancelled);
		if (cut.status != SliceStatus::Split) {
			continue;
		}
		const auto bytes = residentBytes(cut);
		if (bytes > capacity - tree.bytes) {
			break;
		}
		tree.bytes += bytes;
		auto& stored = tree.cuts.emplace(node.key, std::move(cut)).first->second;
		if (node.level < depth) {
			for (auto& child : stored.pieces) {
				child.hierarchyNode = next++;
				queue.push_back({ &child.mesh, child.hierarchyNode, node.level + 1 });
			}
		}
	}
	return tree;
}
}
