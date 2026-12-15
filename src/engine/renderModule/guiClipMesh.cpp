#include "guiClipMesh.h"
#include <algorithm>
#include <cmath>
namespace IKIGAI::RENDER {
namespace {
	Vertex interpolate(const Vertex& a, const Vertex& b, float t) {
		Vertex v = a;
		v.position = a.position + (b.position - a.position) * t;
		v.texCoord = a.texCoord + (b.texCoord - a.texCoord) * t;
		v.normal = a.normal + (b.normal - a.normal) * t;
		v.tangent = a.tangent + (b.tangent - a.tangent) * t;
		v.bitangent = a.bitangent + (b.bitangent - a.bitangent) * t;
		v.m_Weights = a.m_Weights + (b.m_Weights - a.m_Weights) * t;
		return v;
	}
}

namespace {
	using Plane = GUI::ClipPlane;
	using Vertices = std::vector<Vertex>;
	using Indices = std::vector<unsigned>;
	struct Fragments {
		Vertices polygon {};
		Vertices next {};
		Vertices output {};
		Indices indices {};

		void append(std::span<const Vertex> triangle, std::span<const Plane> planes, float opacity = 1.f, bool premultiplied = false) {
			polygon.assign(triangle.begin(), triangle.end());
			for (const auto& plane : planes) {
				next.clear();
				auto* previous = &polygon.back();
				float from = plane.distance(previous->position);
				for (auto& vertex : polygon) {
					const float to = plane.distance(vertex.position);
					if ((from < 0 && to > 0) || (from > 0 && to < 0)) {
						next.push_back(interpolate(*previous, vertex, from / (from - to)));
					}
					if (to >= 0) {
						next.push_back(vertex);
					}
					previous = &vertex;
					from = to;
				}
				if (next.size() < 3) {
					return;
				}
				polygon.swap(next);
			}
			const auto base = static_cast<unsigned>(output.size());
			for (auto& vertex : polygon) {
				if (premultiplied) {
					vertex.m_Weights = vertex.m_Weights * opacity;
				}
				else {
					vertex.m_Weights.w *= opacity;
				}
				output.push_back(vertex);
			}
			for (unsigned k = 2; k < polygon.size(); ++k) {
				indices.insert(indices.end(), { base, base + k - 1, base + k });
			}
		}

		// Restrict each source triangle to the overlapping rows and runs in mask space.
		void alpha(std::span<const Vertex> triangle, const GUI::AlphaClip& mask, bool premultiplied) {
			const auto& image = *mask.image;
			const int height = int(image.rows.size());
			float minU = 1;
			float minV = 1;
			float maxU = 0;
			float maxV = 0;
			for (const auto& vertex : triangle) {
				const auto u = mask.u.distance(vertex.position);
				const auto v = mask.v.distance(vertex.position);
				minU = std::min(u, minU);
				minV = std::min(v, minV);
				maxU = std::max(u, maxU);
				maxV = std::max(v, maxV);
			}
			if (maxU <= minU || maxV <= minV) {
				return;
			}
			const auto lower = [](Plane p, float edge) { return Plane { p.normal, p.offset - edge }; };
			const auto upper = [](Plane p, float edge) { return Plane { p.normal * (-1.f), edge - p.offset }; };
			const int end = std::min(height, int(std::ceil(maxV * height)));
			for (int y = std::max(0, int(minV * height)); y < end; ++y) {
				const auto& row = image.rows[y];
				auto it = std::lower_bound(row.begin(), row.end(), minU * image.width, [](const GUI::AlphaRun& r, float x) { return r.end <= x; });
				for (; it != row.end() && it->begin < maxU * image.width; ++it) {
					const Plane box[] = { lower(mask.u, float(it->begin) / image.width), upper(mask.u, float(it->end) / image.width),
						lower(mask.v, float(y) / height), upper(mask.v, float(y + 1) / height) };
					append(triangle, box, it->opacity, premultiplied);
				}
			}
		}
	};
	template <class F> Indices partition(Vertices& vertices, std::span<const unsigned> indices, F append) {
		Fragments fragments;
		fragments.output.reserve(vertices.size());
		fragments.indices.reserve(indices.size());
		for (size_t i = 0; i + 2 < indices.size(); i += 3) {
			const Vertex triangle[] = { vertices[indices[i]], vertices[indices[i + 1]], vertices[indices[i + 2]] };
			append(fragments, std::span<const Vertex>(triangle));
		}
		vertices.swap(fragments.output);
		return std::move(fragments.indices);
	}
}
std::vector<unsigned> clipGuiMesh(std::vector<Vertex>& vertices, std::span<const unsigned> indices, std::span<const GUI::ClipPlane> planes) {
	// Reject whole meshes and skip boundaries that cannot cut any triangle.
	std::vector<GUI::ClipPlane> crossing;
	for (const auto& plane : planes) {
		bool inside = false;
		bool outside = false;
		for (const auto& vertex : vertices) {
			if (plane.distance(vertex.position) >= 0) {
				inside = true;
			}
			else {
				outside = true;
			}
			if (inside && outside) {
				break;
			}
		}
		if (!inside) {
			vertices.clear();
			return {};
		}
		if (outside) {
			crossing.push_back(plane);
		}
	}
	if (crossing.empty()) {
		return { indices.begin(), indices.end() };
	}

	return partition(vertices, indices, [&](Fragments& out, auto triangle) { out.append(triangle, crossing); });
}

std::vector<unsigned> clipGuiMesh(
	std::vector<Vertex>& vertices, std::span<const unsigned> indices, const GUI::ClipBounds& bounds, bool premultiplied) {
	auto result = clipGuiMesh(vertices, indices, bounds.planes);
	for (const auto& contour : bounds.contours) {
		result = partition(vertices, result, [&](Fragments& out, auto triangle) {
			for (const auto& ear : contour) {
				out.append(triangle, ear);
			}
		});
	}
	for (const auto& mask : bounds.masks) {
		result = partition(vertices, result, [&](Fragments& out, auto triangle) { out.alpha(triangle, mask, premultiplied); });
	}
	return result;
}
}
