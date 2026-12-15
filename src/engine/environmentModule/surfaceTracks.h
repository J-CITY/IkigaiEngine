#pragma once
#include "environment.h"
#include <deque>
#include <span>
#include <unordered_map>

namespace IKIGAI::ENVIRONMENT {
// Locations are the sole or tyre contact point, not the centre of the source object.
struct SurfaceContact {
	int Owner = 0;
	MATH::Vector3f Position = {};
	MATH::Vector3f Forward = { 0, 0, 1 };
	float Radius = .06f;
	float Length = .16f;
	float Strength = 1.f;
	bool Continuous = false;
};

inline constexpr unsigned TrackGridSize = 16;
inline constexpr unsigned TrackCapacity = 192;

struct alignas(16) SurfaceTrackGpu {
	MATH::Vector4f Grid = {};
	std::array<std::array<uint32_t, 4>, TrackGridSize * TrackGridSize> Tiles = {};
	std::array<MATH::Vector4f, TrackCapacity> StartRadius = {};
	std::array<MATH::Vector4f, TrackCapacity> EndStrength = {};
};
static_assert(sizeof(SurfaceTrackGpu) == 10256);

class SurfaceTrackMap {
public:
	void update(const SurfaceTrackSettings& settings, float snowfall, MATH::Vector3f anchor, float dt, std::span<const SurfaceContact> contacts,
		SurfaceTrackGpu& output);

private:
	struct Stamp {
		MATH::Vector3f Start = {};
		MATH::Vector3f End = {};
		float Radius = 0.f;
		float Strength = 0.f;
	};
	struct Source {
		MATH::Vector3f Position = {};
		bool Seen = false;
	};
	std::deque<Stamp> mStamps = {};
	std::unordered_map<int, Source> mSources = {};
	void collect(const SurfaceContact& contact);
	void indexTracks(MATH::Vector3f anchor, float radius, SurfaceTrackGpu& output) const;
};
}
