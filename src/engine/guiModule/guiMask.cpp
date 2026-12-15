#include "guiMask.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "utilsModule/serviceManager.h"
#include "utilsModule/stdLoader.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace IKIGAI::GUI {
namespace {
	using Point = MATH::Vector2f;
	constexpr float epsilon = 1.e-7f;
	float turn(Point a, Point b, Point c) {
		return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
	}
	bool intersects(Point a, Point b, Point c, Point d) {
		for (int i = 0; i < 2; ++i) {
			if (std::max(a[i], b[i]) < std::min(c[i], d[i]) || std::max(c[i], d[i]) < std::min(a[i], b[i])) {
				return false;
			}
		}
		return turn(a, b, c) * turn(a, b, d) <= 0 && turn(c, d, a) * turn(c, d, b) <= 0;
	}
}

std::vector<MaskTriangle> triangulateClipPolygon(std::span<const Point> points) {
	const auto count = points.size();
	if (count < 3 || count > 64) {
		throw std::invalid_argument("Clip polygon requires 3..64 points");
	}
	bool positive = false;
	bool negative = false;
	float area = 0;
	for (size_t i = 0; i < count; ++i) {
		const auto a = points[i];
		const auto b = points[(i + 1) % count];
		if (!(a.x >= 0 && a.x <= 1 && a.y >= 0 && a.y <= 1)) {
			throw std::invalid_argument("Clip points must be normalized");
		}
		const float corner = turn(a, b, points[(i + 2) % count]);
		if (std::abs(corner) <= epsilon) {
			throw std::invalid_argument("Duplicate or collinear clip points");
		}
		positive |= corner > 0;
		negative |= corner < 0;
		area += a.x * b.y - a.y * b.x;
		for (size_t j = i + 2; j < count; ++j) {
			if ((j + 1) % count == i) {
				continue;
			}
			if (intersects(a, b, points[j], points[(j + 1) % count])) {
				throw std::invalid_argument("Clip polygon intersects itself");
			}
		}
	}
	if (!(std::abs(area) > epsilon)) {
		throw std::invalid_argument("Degenerate clip polygon");
	}
	if (!positive || !negative) {
		return {};
	}
	// Ear clipping produces non-overlapping triangles, including for clockwise authoring.
	std::vector<Point> ring(points.begin(), points.end());
	if (area < 0) {
		std::reverse(ring.begin(), ring.end());
	}
	std::vector<MaskTriangle> triangles;
	while (ring.size() > 3) {
		const auto n = ring.size();
		bool found = false;
		for (size_t i = 0; i < n; ++i) {
			const auto prev = (i + n - 1) % n;
			const auto next = (i + 1) % n;
			const auto a = ring[prev];
			const auto b = ring[i];
			const auto c = ring[next];
			if (turn(a, b, c) <= epsilon) {
				continue;
			}
			bool occupied = false;
			for (size_t j = 0; j < n; ++j) {
				if (j == i || j == prev || j == next) {
					continue;
				}
				auto p = ring[j];
				if (turn(a, b, p) >= -epsilon && turn(b, c, p) >= -epsilon && turn(c, a, p) >= -epsilon) {
					occupied = true;
					break;
				}
			}
			if (occupied) {
				continue;
			}
			triangles.push_back({ a, b, c });
			ring.erase(ring.begin() + i);
			found = true;
			break;
		}
		if (!found) {
			throw std::invalid_argument("Cannot triangulate clip polygon");
		}
	}
	triangles.push_back({ ring[0], ring[1], ring[2] });
	return triangles;
}

float AlphaImage::opacity(MATH::Vector2f uv) const {
	if (!(uv.x >= 0 && uv.y >= 0 && uv.x < 1 && uv.y < 1) || rows.empty()) {
		return 0;
	}
	const auto& row = rows[std::min(rows.size() - 1, size_t(uv.y * rows.size()))];
	const int x = std::min(width - 1, int(uv.x * width));
	auto run = std::lower_bound(row.begin(), row.end(), x, [](const AlphaRun& r, int value) { return r.end <= value; });
	return run != row.end() && run->begin <= x ? run->opacity : 0.f;
}

std::shared_ptr<const AlphaImage> loadAlphaImage(const std::string& path) {
	if (path.empty()) {
		throw std::invalid_argument("Alpha clip requires AlphaTexture");
	}
	auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getFile(path);
	if (!file || !file->isValid()) {
		throw std::invalid_argument("Missing UI alpha mask: " + path);
	}
	const auto bytes = file->read();
	if (bytes.empty() || bytes.size() > std::numeric_limits<int>::max()) {
		throw std::invalid_argument("Invalid UI alpha mask: " + path);
	}
	int width = 0;
	int height = 0;
	int channels = 0;
	auto release = [](unsigned char* p) { UTILS::STBiImageFree(p); };
	std::unique_ptr<unsigned char, decltype(release)> pixels(UTILS::STBiLoadTopDownRGBA(bytes.data(), int(bytes.size()), width, height, channels));
	if (!pixels || (channels != 2 && channels != 4)) {
		throw std::invalid_argument("UI mask needs an alpha channel: " + path);
	}
	auto image = std::make_shared<AlphaImage>();
	image->width = width;
	image->rows.resize(height);
	// Store only constant, non-zero spans. Both picking and mesh clipping use nearest texels.
	for (int y = 0; y < height; ++y) {
		auto& row = image->rows[y];
		const auto* alpha = pixels.get() + size_t(y) * width * 4 + 3;
		for (int x = 0; x < width;) {
			const int start = x;
			const auto value = alpha[x * 4];
			while (++x < width && value == alpha[x * 4]) { }
			if (value) {
				row.push_back({ start, x, float(value) / 255.f });
			}
		}
	}
	return image;
}
}
