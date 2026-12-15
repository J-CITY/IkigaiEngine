#include "particleEffects.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::PARTICLES {
namespace {
	using Vec = MATH::Vector3f;
	// Sum transverse Fourier modes. Each coefficient is perpendicular to its
	// wave vector, so the curl field has zero divergence before grid sampling.
	Vec curlNoise(Vec point, float time, bool planar) {
		Vec result = {};
		for (int octave = 0; octave < 3; ++octave) {
			const float x = std::sin(point.y + point.z + time);
			const float y = std::sin(point.z + point.x - time * .71f);
			const float z = std::sin(point.x + point.y + time * .83f);
			const float weight = 1.f / float(2 << octave);
			result += (planar ? Vec { x + z, y - z, 0 } : Vec { x + y - z, y + z - x, z + x - y }) * weight;
			point = point * 2.f + Vec { 1.75f, 5.31f, 2.9f };
			time *= 1.4f;
		}
		return result;
	}
	std::optional<Vec> sampleField(const ParticleEffects& settings, Vec offset) {
		const auto n = settings.fieldResolution;
		if (n < 2 || settings.grid.empty()) {
			return {};
		}
		unsigned lower[3] = {};
		unsigned upper[3] = {};
		float blend[3] = {};
		for (int axis = 0; axis < 3; ++axis) {
			float coordinate = offset[axis] / settings.fieldSize + .5f;
			if (!std::isfinite(coordinate)) {
				return {};
			}
			if (settings.fieldRepeat) {
				coordinate -= std::floor(coordinate);
			}
			else if (coordinate < 0 || coordinate > 1) {
				return {};
			}
			const float index = coordinate * float(settings.fieldRepeat ? n : n - 1);
			const auto cell = unsigned(index);
			lower[axis] = cell % n;
			upper[axis] = settings.fieldRepeat ? (cell + 1) % n : std::min(cell + 1, n - 1);
			blend[axis] = index - float(cell);
		}
		Vec result = {};
		for (int corner = 0; corner < 8; ++corner) {
			unsigned index = 0;
			float weight = 1;
			for (int axis = 2; axis >= 0; --axis) {
				const bool high = (corner & (1 << axis)) != 0;
				index = index * n + (high ? upper[axis] : lower[axis]);
				weight *= high ? blend[axis] : 1 - blend[axis];
			}
			result += settings.grid[index] * weight;
		}
		return result;
	}
}
bool ParticleEffects::hasForces() const {
	return wind || vortex || attraction || turbulence || vectorField;
}
void ParticleEffects::bake(FieldType type) {
	const unsigned n = fieldResolution;
	if (n < 2 || n > 64) {
		throw std::invalid_argument("Invalid field resolution");
	}
	if (type == FieldType::Grid) {
		if (grid.size() != n * n * n) {
			throw std::invalid_argument("Expected resolution cubed field samples");
		}
		return;
	}
	grid.clear();
	grid.reserve(n * n * n);
	for (unsigned z = 0; z < n; ++z) {
		for (unsigned y = 0; y < n; ++y) {
			for (unsigned x = 0; x < n; ++x) {
				const Vec p = Vec { float(x), float(y), float(z) } * (2.f / float(fieldRepeat ? n : n - 1)) - Vec { 1, 1, 1 };
				grid.push_back(type == FieldType::Vortex ? Vec { -p.z, 0, p.x } : curlNoise(p * (MATH::PI * frequency), 0, false));
			}
		}
	}
}
MATH::Vector3f ParticleEffects::acceleration(Vec position, Vec velocity, Vec windVelocity, float time, bool planar) const {
	Vec result = {};
	const auto offset = position - center;
	if (wind) {
		result += (windVelocity - velocity) * windStrength;
	}
	if (attraction) {
		result -= offset * (attractionStrength / std::max(.001f, Vec::Length(offset)));
	}
	if (vortex) {
		result += (planar ? Vec { -offset.y, offset.x, 0 } : Vec { -offset.z, 0, offset.x }) * vortexStrength;
	}
	if (turbulence) {
		result += curlNoise(offset * frequency, time, planar) * turbulenceStrength;
	}
	if (vectorField) {
		if (const auto field = sampleField(*this, offset)) {
			result += (followFlow ? *field - velocity : *field) * fieldStrength;
		}
	}
	return result;
}
}
