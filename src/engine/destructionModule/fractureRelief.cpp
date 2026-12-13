#include "fractureRelief.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace IKIGAI::DESTRUCTION {
namespace {
	using Vec3 = MATH::Vector3f;
	using Point = std::array<float, 3>;
	using Edge = std::pair<Point, Point>;
	constexpr unsigned MaxSplits = 48;

	struct Face {
		unsigned triangle = 0;
		unsigned corner = 0;
	};
	struct Seam {
		Face cap {};
		Face other {};
		unsigned uses = 0;
		float priority = 0;
	};

	unsigned index(const FractureMesh& mesh, Face face, unsigned offset) {
		return mesh.indices[3 * face.triangle + (face.corner + offset) % 3];
	}
	Point key(Vec3 p) {
		return { p.x, p.y, p.z };
	}

	std::vector<Seam> findSeams(const FractureMesh& mesh, unsigned material) {
		// Match geometric edges across duplicated vertices at UV and material seams.
		// Only edges belonging to a fresh cut can enter the subdivision queue.
		std::map<Edge, Seam> seams {};
		for (bool cap : { true, false }) {
			for (unsigned t = 0; t < mesh.materials.size(); ++t) {
				if ((mesh.materials[t] == material) != cap) {
					continue;
				}
				for (unsigned c = 0; c < 3; ++c) {
					Face face { t, c };
					const auto a = mesh.vertices[index(mesh, face, 0)].position;
					const auto b = mesh.vertices[index(mesh, face, 1)].position;
					const float length2 = (a - b).squareMagnitude();
					if (length2 < .064f * .064f) {
						continue;
					}
					const Edge edge = key(a) < key(b) ? Edge { key(a), key(b) } : Edge { key(b), key(a) };
					auto found = cap ? seams.try_emplace(edge).first : seams.find(edge);
					if (found == seams.end()) {
						continue;
					}
					auto& seam = found->second;
					++seam.uses;
					if (seam.uses == 1) {
						seam.cap = face;
						seam.priority = length2;
					}
					else {
						seam.other = face;
						// Favor the visible silhouette over triangulation inside the cut.
						if (!cap) {
							seam.priority *= 5.f;
						}
					}
				}
			}
		}
		std::vector<Seam> result {};
		for (const auto& [edge, seam] : seams) {
			if (seam.uses == 2) {
				result.push_back(seam);
			}
		}
		std::stable_sort(result.begin(), result.end(), [](const Seam& a, const Seam& b) { return a.priority > b.priority; });
		return result;
	}

	// Sample in the original local frame. Successive bisections resolve the same relief
	// rather than accumulating a new random offset at every subdivision level.
	float displacement(Vec3 p, float depth) {
		const float coarse = std::sin(p.dot({ 7.3f, 10.1f, 8.2f }) + 1.4f * std::sin(p.dot({ 4.1f, -6.2f, 3.8f })));
		const float medium = std::sin(p.dot({ -18.1f, 31.3f, 24.6f }) + .61f);
		const float fine = std::sin(p.dot({ 51.6f, 47.2f, -68.2f }));
		return depth * (.12f + .54f * coarse + .24f * medium + .1f * fine);
	}

	// A long, thin cut (e.g. a broken floor slab) tends to produce diagonal fans.
	// Shorten their diagonals in the original plane without crossing a crease or UV seam.
	bool shortenDiagonal(FractureMesh& mesh, const Seam& seam, const std::vector<Vec3>& rest) {
		const auto i = index(mesh, seam.cap, 0);
		const auto j = index(mesh, seam.cap, 1);
		const auto k = index(mesh, seam.cap, 2);
		const auto l = index(mesh, seam.other, 2);
		const auto& a = mesh.vertices[i];
		const auto& b = mesh.vertices[j];
		const auto& oppositeA = mesh.vertices[index(mesh, seam.other, 1)];
		const auto& oppositeB = mesh.vertices[index(mesh, seam.other, 0)];
		if (a.normal.dot(oppositeA.normal) < .9999f || a.position != oppositeA.position || a.texCoord != oppositeA.texCoord
			|| b.texCoord != oppositeB.texCoord || (rest[k] - rest[l]).squareMagnitude() >= .96f * (rest[i] - rest[j]).squareMagnitude()) {
			return false;
		}
		const auto good = [&](Vec3 p, Vec3 q, Vec3 r, Vec3 s) {
			const auto diagonal = s - r;
			return diagonal.cross(q - r).dot(a.normal) > 1e-7f && diagonal.cross(p - r).dot(a.normal) < -1e-7f;
		};
		if (!good(rest[i], rest[j], rest[k], rest[l]) || !good(a.position, b.position, mesh.vertices[k].position, mesh.vertices[l].position)) {
			return false;
		}
		mesh.indices[seam.cap.triangle * 3 + seam.cap.corner] = l;
		mesh.indices[seam.other.triangle * 3 + seam.other.corner] = k;
		return true;
	}

	float safeFraction(const FractureMesh& mesh, Face face, Vec3 offset) {
		const auto a = mesh.vertices[index(mesh, face, 0)].position;
		const auto b = mesh.vertices[index(mesh, face, 1)].position;
		const auto tip = mesh.vertices[index(mesh, face, 2)].position;
		const auto reference = mesh.vertices[index(mesh, face, 0)].normal;
		const auto area = (b - a).cross(tip - a).dot(reference);
		// The midpoint moves with respect to two different fixed endpoints.
		// Bound each child's loss of projected area in the original face frame.
		const auto first = offset.cross(tip - a).dot(reference);
		const auto second = offset.cross(b - tip).dot(reference);
		const auto loss = -std::min(first, second);
		if (area <= 1e-8f) {
			return 0;
		}
		return loss > 0 ? std::min(1.f, .4f * area / loss) : 1.f;
	}
	void splitFace(FractureMesh& mesh, Face face, Vec3 point, unsigned material) {
		const auto i = index(mesh, face, 0);
		const auto j = index(mesh, face, 1);
		const auto k = index(mesh, face, 2);
		const auto& a = mesh.vertices[i];
		const auto& b = mesh.vertices[j];
		const auto& tip = mesh.vertices[k];
		const auto edge = b.position - a.position;
		const float projection = (tip.position - a.position).dot(edge) / edge.squareMagnitude();
		const auto height = tip.position - a.position - edge * projection;
		const auto span = b.texCoord - a.texCoord;
		const auto uvHeight = tip.texCoord - a.texCoord - span * projection;
		const auto offset = point - a.position;
		auto v = a;
		v.position = point;
		v.texCoord = mesh.materials[face.triangle] == material
			? (a.texCoord + b.texCoord) * .5f
			: a.texCoord + span * (offset.dot(edge) / edge.squareMagnitude()) + uvHeight * (offset.dot(height) / height.squareMagnitude());
		const auto m = static_cast<unsigned>(mesh.vertices.size());
		mesh.vertices.push_back(v);
		mesh.indices[3 * face.triangle + (face.corner + 1) % 3] = m;
		mesh.indices.insert(mesh.indices.end(), { m, j, k });
		const auto slot = mesh.materials[face.triangle];
		mesh.materials.push_back(slot);
	}

	void facetNormals(FractureMesh& mesh, unsigned material) {
		for (unsigned i = 0; i < mesh.materials.size(); ++i) {
			if (mesh.materials[i] != material) {
				continue;
			}
			const auto a = mesh.vertices[mesh.indices[3 * i]];
			const auto b = mesh.vertices[mesh.indices[3 * i + 1]];
			const auto c = mesh.vertices[mesh.indices[3 * i + 2]];
			const auto n = Vec3::Normalize((b.position - a.position).cross(c.position - a.position));
			const auto t = Vec3::Normalize(a.tangent - n * n.dot(a.tangent));
			const auto sign = a.normal.cross(a.tangent).dot(a.bitangent) < 0 ? -1.f : 1.f;
			unsigned corner = 0;
			for (auto v : { a, b, c }) {
				v.normal = n;
				v.tangent = t;
				v.bitangent = n.cross(t) * sign;
				mesh.indices[3 * i + corner++] = static_cast<unsigned>(mesh.vertices.size());
				mesh.vertices.push_back(v);
			}
		}
	}
}
void chipFractureEdges(FractureMesh& mesh, unsigned material, float relief) {
	if (!(relief > 0 && relief <= .25f)) {
		return;
	}
	std::vector<Vec3> rest {};
	rest.reserve(mesh.vertices.size() + MaxSplits * 2);
	for (const auto& vertex : mesh.vertices) {
		rest.push_back(vertex.position);
	}
	unsigned remaining = MaxSplits;
	for (unsigned pass = 0; pass < 12; ++pass) {
		const auto seams = findSeams(mesh, material);
		if (seams.empty()) {
			break;
		}
		std::vector<bool> used(mesh.materials.size());
		bool flipped = false;
		for (const auto& seam : seams) {
			if (mesh.materials[seam.other.triangle] == material && !used[seam.cap.triangle] && !used[seam.other.triangle]
				&& shortenDiagonal(mesh, seam, rest)) {
				used[seam.cap.triangle] = used[seam.other.triangle] = true;
				flipped = true;
			}
		}
		const auto before = remaining;
		for (const auto& seam : seams) {
			if (!remaining) {
				break;
			}
			const auto cap = seam.cap;
			const auto side = seam.other;
			if (used[cap.triangle] || used[side.triangle]) {
				continue;
			}
			const auto first = index(mesh, cap, 0);
			const auto last = index(mesh, cap, 1);
			const auto a = mesh.vertices[first].position;
			const auto b = mesh.vertices[last].position;
			const auto midpoint = (a + b) * .5f;
			const auto original = (rest[first] + rest[last]) * .5f;
			const auto normal = mesh.vertices[first].normal;
			const auto neighbor = mesh.vertices[index(mesh, side, 0)].normal;
			Vec3 inward = -normal;
			if (mesh.materials[side.triangle] != material) {
				// Slide the edge in the plane of the old facade. Its UVs stay on the
				// surface while the fracture wanders across it.
				inward += neighbor * normal.dot(neighbor);
			}
			else {
				inward -= neighbor;
			}
			if (inward.squareMagnitude() < 1e-6f) {
				continue;
			}
			const auto desired = original + Vec3::Normalize(inward) * displacement(original, relief);
			const auto offset = desired - midpoint;
			const float fraction = std::min(safeFraction(mesh, cap, offset), safeFraction(mesh, side, offset));
			if (fraction <= 0) {
				continue;
			}
			const auto point = midpoint + offset * fraction;
			for (auto face : { cap, side }) {
				splitFace(mesh, face, point, material);
				rest.push_back(original);
				used[face.triangle] = true;
			}
			--remaining;
		}
		if (before == remaining && !flipped) {
			break;
		}
	}
	facetNormals(mesh, material);
}
}
