#include "navMesh.h"
#include "astar.h"
#include <array>
#include <cmath>
#include <numeric>

namespace IKIGAI::AI {
bool finitePoint(Point p) {
	return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}
float distance3D(Point a, Point b) {
	return std::sqrt(Point::Dot(a - b, a - b));
}
bool Bounds::intersects(Point start, Point end) const {
	float enter = 0;
	float leave = 1;
	auto slab = [&](float a, float b, float lo, float hi) {
		if (a == b) {
			return a >= lo && a <= hi;
		}
		float nearT = (lo - a) / (b - a);
		float farT = (hi - a) / (b - a);
		if (nearT > farT) {
			std::swap(nearT, farT);
		}
		enter = std::max(enter, nearT);
		leave = std::min(leave, farT);
		return enter <= leave;
	};
	return slab(start.x, end.x, low.x, high.x) && slab(start.y, end.y, low.y, high.y) && slab(start.z, end.z, low.z, high.z);
}
namespace {
	constexpr float epsilon = 1e-5f;
	using Polygon = std::vector<Point>;
	struct Portal {
		int destination = -1;
		Point a {};
		Point b {};
	};
	struct Face {
		Polygon points {};
		Bounds bounds {};
		Point center {};
		std::vector<Portal> exits {};
	};
	float cross(Point a, Point b) {
		return a.x * b.z - a.z * b.x;
	}
	float area(const Polygon& p) {
		float result = 0;
		for (size_t i = 2; i < p.size(); ++i) {
			result += cross(p[i - 1] - p[0], p[i] - p[0]);
		}
		return result;
	}
	Bounds extent(const Polygon& points) {
		Bounds box { points.front(), points.front() };
		for (auto p : points) {
			box.low.x = std::min(box.low.x, p.x);
			box.low.y = std::min(box.low.y, p.y);
			box.low.z = std::min(box.low.z, p.z);
			box.high.x = std::max(box.high.x, p.x);
			box.high.y = std::max(box.high.y, p.y);
			box.high.z = std::max(box.high.z, p.z);
		}
		return box;
	}
	bool overlaps(const Bounds& a, const Bounds& b) {
		return a.low.x <= b.high.x + epsilon && a.high.x >= b.low.x - epsilon && a.low.z <= b.high.z + epsilon && a.high.z >= b.low.z - epsilon
			&& a.low.y <= b.high.y + epsilon && a.high.y >= b.low.y - epsilon;
	}
	// Keep convex fragments outside each half-space. Only the remainder passes
	// to the next plane, so the emitted walkable pieces never overlap.
	void subtract(const Polygon& source, const Bounds& box, std::vector<Polygon>& output) {
		if (!overlaps(extent(source), box)) {
			output.push_back(source);
			return;
		}
		Polygon inside = source;
		auto split = [&](auto signedDistance) {
			if (inside.empty()) {
				return;
			}
			Polygon kept;
			Polygon outside;
			auto a = inside.back();
			float da = signedDistance(a);
			for (auto b : inside) {
				float db = signedDistance(b);
				if ((da < 0) != (db < 0)) {
					Point hit = a + (b - a) * (da / (da - db));
					kept.push_back(hit);
					outside.push_back(hit);
				}
				(db < 0 ? outside : kept).push_back(b);
				a = b;
				da = db;
			}
			if (area(outside) > epsilon) {
				output.push_back(std::move(outside));
			}
			inside = std::move(kept);
		};
		split([&](Point p) { return p.y - box.low.y; });
		split([&](Point p) { return box.high.y - p.y; });
		split([&](Point p) { return p.x - box.low.x; });
		split([&](Point p) { return box.high.x - p.x; });
		split([&](Point p) { return p.z - box.low.z; });
		split([&](Point p) { return box.high.z - p.z; });
	}
	// Carving can create T-junctions. Match overlapping edge spans in XYZ,
	// never just a shared vertex or the XZ projection of another floor.
	void connect(std::vector<Face>& faces, int i, int j) {
		auto& left = faces[i];
		auto& right = faces[j];
		if (!overlaps(left.bounds, right.bounds)) {
			return;
		}
		auto a = left.points.back();
		for (auto b : left.points) {
			auto d = b - a;
			const float length = distance3D(a, b);
			if (length > epsilon) {
				d /= length;
				auto c = right.points.back();
				for (auto e : right.points) {
					const float u = Point::Dot(c - a, d);
					const float v = Point::Dot(e - a, d);
					const float lo = std::max(0.f, v);
					const float hi = std::min(length, u);
					if (hi - lo > epsilon && distance3D(c, a + d * u) < .0001f && distance3D(e, a + d * v) < .0001f) {
						const auto p = a + d * lo;
						const auto q = a + d * hi;
						left.exits.push_back({ j, p, q });
						right.exits.push_back({ i, q, p });
						return;
					}
					c = e;
				}
			}
			a = b;
		}
	}
	bool crosses(Point start, Point end, std::span<const Portal> gates) {
		float previous = 0;
		const auto ray = end - start;
		for (const auto& gate : gates) {
			const auto edge = gate.b - gate.a;
			float det = cross(ray, edge);
			if (std::abs(det) < epsilon) {
				return false;
			}
			float t = cross(gate.a - start, edge) / det;
			float u = cross(gate.a - start, ray) / det;
			if (t < previous - epsilon || t > 1 + epsilon || u < 0 || u > 1 || std::abs((start.y + t * ray.y) - (gate.a.y + u * edge.y)) > .001f) {
				return false;
			}
			previous = t;
		}
		return true;
	}
}
struct NavMesh::Data {
	struct Source {
		Polygon triangle {};
		Bounds bounds {};
		std::vector<Bounds> cuts {};
		std::vector<Polygon> fragments {};
	};
	AgentShape agent {};
	std::vector<Source> sources {};
	std::vector<Face> faces {};
	std::vector<Bounds> obstacles {};
	uint64_t version = 0;
	int project(Point& p) const {
		float best = agent.projection;
		int found = -1;
		float height = p.y;
		for (int i = 0; i < int(faces.size()); ++i) {
			const auto& face = faces[i];
			const auto& v = face.points;
			if (p.x < face.bounds.low.x - epsilon || p.x > face.bounds.high.x + epsilon || p.z < face.bounds.low.z - epsilon
				|| p.z > face.bounds.high.z + epsilon) {
				continue;
			}
			bool inside = true;
			Point a = v.back();
			Point normal {};
			for (auto b : v) {
				if (cross(b - a, p - a) < -epsilon) {
					inside = false;
					break;
				}
				normal += Point::Cross(a - face.center, b - face.center);
				a = b;
			}
			if (!inside || std::abs(normal.y) < epsilon) {
				continue;
			}
			float y = face.center.y - ((p.x - face.center.x) * normal.x + (p.z - face.center.z) * normal.z) / normal.y;
			float delta = std::abs(y - p.y);
			if (delta <= best) {
				height = y;
				best = delta;
				found = i;
			}
		}
		p.y = height;
		return found;
	}
};
NavMesh::~NavMesh() = default;
NavMesh::NavMesh(std::span<const Point> vertices, std::span<const int> indices, AgentShape shape)
	: mData(std::make_unique<Data>()) {
	if (indices.empty() || indices.size() % 3 || !finitePoint({ shape.height, shape.radius, shape.maxSlope }) || !std::isfinite(shape.projection)
		|| shape.projection < 0 || shape.height <= 0 || shape.radius < 0 || shape.maxSlope < 0 || shape.maxSlope >= 90) {
		throw std::invalid_argument("Invalid NavMesh settings");
	}
	mData->agent = shape;
	float limit = std::cos(shape.maxSlope * (MATH::PI / 180.f));
	for (size_t index = 0; index < indices.size(); index += 3) {
		Polygon triangle;
		for (int id : indices.subspan(index, 3)) {
			if (id < 0 || size_t(id) >= vertices.size() || !finitePoint(vertices[id])) {
				throw std::invalid_argument("Invalid NavMesh index or vertex");
			}
			triangle.push_back(vertices[id]);
		}
		auto n = Point::Cross(triangle[1] - triangle[0], triangle[2] - triangle[0]);
		if (std::abs(n.y) < epsilon || std::abs(n.y) < limit * distance3D(n, {})) {
			continue;
		}
		if (area(triangle) < 0) {
			std::swap(triangle[1], triangle[2]);
		}
		mData->sources.push_back({ triangle, extent(triangle), {}, { triangle } });
	}
	setObstacles({});
}
uint64_t NavMesh::revision() const {
	return mData->version;
}
size_t NavMesh::polygonCount() const {
	return mData->faces.size();
}
void NavMesh::setObstacles(std::span<const Bounds> obstacles) {
	auto& data = *mData;
	if (data.version && std::equal(obstacles.begin(), obstacles.end(), data.obstacles.begin(), data.obstacles.end())) {
		return;
	}
	data.obstacles.assign(obstacles.begin(), obstacles.end());
	bool changed = data.version == 0;
	for (auto& source : data.sources) {
		std::vector<Bounds> cuts;
		for (const auto& box : obstacles) {
			float radius = data.agent.radius;
			Bounds expanded { box.low - Point { radius, data.agent.height, radius }, box.high + Point { radius, 0, radius } };
			if (overlaps(source.bounds, expanded)) {
				cuts.push_back(expanded);
			}
		}
		if (cuts == source.cuts) {
			continue;
		}
		changed = true;
		source.cuts = std::move(cuts);
		source.fragments = { source.triangle };
		for (const auto& cut : source.cuts) {
			std::vector<Polygon> next;
			for (auto& fragment : source.fragments) {
				subtract(fragment, cut, next);
			}
			source.fragments = std::move(next);
		}
	}
	if (!changed) {
		return;
	}
	++data.version;
	data.faces.clear();
	for (const auto& source : data.sources) {
		for (const auto& poly : source.fragments) {
			Point center {};
			for (auto p : poly) {
				center += p;
			}
			data.faces.push_back({ poly, extent(poly), center / float(poly.size()), {} });
		}
	}
	auto& faces = data.faces;
	std::sort(faces.begin(), faces.end(), [](const Face& a, const Face& b) { return a.bounds.low.x < b.bounds.low.x; });
	for (int i = 0; i < int(faces.size()); ++i) {
		for (int j = i + 1; j < int(faces.size()) && faces[j].bounds.low.x <= faces[i].bounds.high.x + epsilon; ++j) {
			connect(faces, i, j);
		}
	}
}
Route NavMesh::findPath(Point from, Point to) const {
	if (!finitePoint(from) || !finitePoint(to)) {
		return std::nullopt;
	}
	auto& faces = mData->faces;
	int start = mData->project(from);
	int goal = mData->project(to);
	if (start < 0 || goal < 0) {
		return std::nullopt;
	}
	auto path = DETAIL::astar(
		faces.size(), start, goal,
		[&](int i, auto visit) {
			for (auto& exit : faces[i].exits) {
				const auto middle = (exit.a + exit.b) * .5f;
				visit(exit.destination, distance3D(faces[i].center, middle) + distance3D(middle, faces[exit.destination].center));
			}
		},
		[&](int i) { return distance3D(faces[i].center, faces[goal].center); });
	if (path.empty()) {
		return std::nullopt;
	}
	std::vector<Portal> gates;
	for (size_t i = 1; i < path.size(); ++i) {
		for (const auto& exit : faces[path[i - 1]].exits) {
			if (exit.destination == path[i]) {
				gates.push_back(exit);
				break;
			}
		}
	}
	std::vector<Point> result { from };
	size_t first = 0;
	for (size_t i = 0; i < gates.size(); ++i) {
		const auto target = i + 1 == gates.size() ? to : (gates[i + 1].a + gates[i + 1].b) * .5f;
		if (!crosses(result.back(), target, std::span<const Portal>(gates).subspan(first, i + 1 - first))) {
			result.push_back((gates[i].a + gates[i].b) * .5f);
			first = i + 1;
		}
	}
	result.push_back(to);
	return result;
}
}
