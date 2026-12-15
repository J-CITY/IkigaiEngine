#include "surfaceTracks.h"
#include <algorithm>
#include <cmath>

namespace IKIGAI::ENVIRONMENT {
namespace {
	bool finite(MATH::Vector3f point) {
		return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
	}
}

void SurfaceTrackMap::collect(const SurfaceContact& contact) {
	if (!finite(contact.Position) || !finite(contact.Forward) || !std::isfinite(contact.Radius) || !std::isfinite(contact.Length)
		|| !std::isfinite(contact.Strength) || contact.Radius <= 0 || contact.Strength <= 0) {
		return;
	}
	auto [source, first] = mSources.try_emplace(contact.Owner);
	auto& history = source->second;
	history.Seen = true;
	const auto delta = contact.Position - history.Position;
	const float travelSquared = delta.dot(delta);
	const float spacing = contact.Continuous ? .75f * contact.Radius : std::max(contact.Radius, contact.Length);
	if (!first && travelSquared < spacing * spacing && std::abs(delta.y) < .06f) {
		return;
	}
	Stamp stamp;
	stamp.Start = contact.Position;
	stamp.End = contact.Position;
	stamp.Radius = contact.Radius;
	stamp.Strength = std::min(contact.Strength, 1.f);
	if (contact.Continuous) {
		// Break the line after a teleport or a dropped source.
		if (!first && travelSquared < 9.f) {
			stamp.Start = history.Position;
		}
	}
	else {
		const float length = std::hypot(contact.Forward.x, contact.Forward.z);
		if (length > 1e-5f) {
			const auto halfAxis = MATH::Vector3f { contact.Forward.x, 0, contact.Forward.z } * (.5f * contact.Length / length);
			stamp.Start = contact.Position - halfAxis;
			stamp.End = contact.Position + halfAxis;
		}
	}
	history.Position = contact.Position;
	if (mStamps.size() == TrackCapacity) {
		mStamps.pop_front();
	}
	mStamps.push_back(stamp);
}

void SurfaceTrackMap::indexTracks(MATH::Vector3f anchor, float radius, SurfaceTrackGpu& output) const {
	const float scale = TrackGridSize / (2.f * radius);
	output.Grid = { anchor.x - radius, anchor.z - radius, scale, float(mStamps.size()) };
	output.Tiles = {};
	std::array<unsigned, TrackGridSize * TrackGridSize> counts = {};
	// Keep the newest contacts in crowded tiles. Four uints store sixteen 1-based byte indices.
	unsigned index = 0;
	for (auto it = mStamps.rbegin(); it != mStamps.rend(); ++it) {
		const auto& stamp = *it;
		const auto& a = stamp.Start;
		const auto& b = stamp.End;
		output.StartRadius[index] = { a.x, a.y, a.z, stamp.Radius };
		output.EndStrength[index] = { b.x, b.y, b.z, stamp.Strength };
		++index;
		auto tile = [scale](float v, float origin) { return int(std::clamp(std::floor((v - origin) * scale), -1.f, float(TrackGridSize))); };
		const int firstX = std::max(0, tile(std::min(a.x, b.x) - stamp.Radius, output.Grid.x));
		const int firstZ = std::max(0, tile(std::min(a.z, b.z) - stamp.Radius, output.Grid.y));
		const int lastX = std::min(int(TrackGridSize) - 1, tile(std::max(a.x, b.x) + stamp.Radius, output.Grid.x));
		const int lastZ = std::min(int(TrackGridSize) - 1, tile(std::max(a.z, b.z) + stamp.Radius, output.Grid.y));
		for (int z = firstZ; z <= lastZ; ++z) {
			for (int x = firstX; x <= lastX; ++x) {
				const unsigned cell = z * TrackGridSize + x;
				const unsigned slot = counts[cell]++;
				if (slot < 16) {
					output.Tiles[cell][slot / 4] |= index << (8 * (slot % 4));
				}
			}
		}
	}
}

void SurfaceTrackMap::update(const SurfaceTrackSettings& settings, float snowfall, MATH::Vector3f anchor, float dt,
	std::span<const SurfaceContact> contacts, SurfaceTrackGpu& output) {
	if (!settings.Enabled || !finite(anchor)) {
		mSources.clear();
		mStamps.clear();
		output.Grid = {};
		return;
	}
	const float decay = dt * (1.f / settings.RecoverySeconds + snowfall * settings.SnowRefillRate);
	for (auto& stamp : mStamps) {
		stamp.Strength -= decay;
	}
	std::erase_if(mStamps, [](const Stamp& stamp) { return stamp.Strength <= 0.f; });
	for (auto& entry : mSources) {
		entry.second.Seen = false;
	}
	for (const auto& contact : contacts) {
		if (std::abs(contact.Position.x - anchor.x) <= settings.Radius && std::abs(contact.Position.z - anchor.z) <= settings.Radius) {
			collect(contact);
		}
	}
	std::erase_if(mSources, [](const auto& entry) { return !entry.second.Seen; });
	indexTracks(anchor, settings.Radius, output);
}
}
