#pragma once

#include "mathModule/math.h"
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace IKIGAI::SKELETON::MOTION {
inline constexpr uint32_t sampleRate = 30;
inline constexpr std::array<int, 3> horizons { 6, 12, 18 };
using Features = std::array<float, 27>;

enum class Ending : uint8_t { Exclude, Hold, Loop };
enum class Gait : uint8_t { Stand, Walk, Run };
enum class Role : uint8_t { Idle, Loop, Start, Stop, Pivot, Turn };

// Metres, Y up, +Z forward. Positions of joints are relative to the motion root,
// before procedural IK. The path is expressed in a fixed coordinate frame.
struct PathPoint {
	MATH::Vector3f position {};
	float yawRadians = 0;
};
struct Frame {
	PathPoint root {};
	MATH::Vector3f leftFoot {};
	MATH::Vector3f rightFoot {};
	MATH::Vector3f pelvis {};
	uint8_t contacts = 0;
};
struct Clip {
	std::string name {};
	uint64_t fingerprint = 0;
	Gait gait = Gait::Stand;
	Ending ending = Ending::Exclude;
	std::vector<Frame> frames {};
};
struct Candidate {
	uint32_t clip = 0;
	uint32_t frame = 0;
	uint8_t contacts = 0;
	Gait gait = Gait::Stand;
};
struct Match {
	Candidate candidate {};
	float cost = 0;
};
struct Weights {
	float feet = 1;
	float velocity = 1;
	float trajectory = 1;
};

Features extract(const Frame& previous, const Frame& current, const Frame& next, const std::array<PathPoint, 3>& future);
uint64_t fingerprint(std::span<const uint8_t> bytes);
struct Dependency {
	std::string name {};
	uint64_t fingerprint = 0;
};

class Database {
public:
	static Database build(std::span<const Clip> clips);
	static Database decode(std::span<const uint8_t> bytes, std::span<const Dependency> dependencies);
	std::vector<uint8_t> encode() const;
	Match nearest(const Features& query, Weights weights = {}) const;
	std::span<const Candidate> candidates() const;
	std::span<const Dependency> dependencies() const;

private:
	friend class Player;
	Features normalized(const Features& query) const;
	Weights errors(size_t index, const Features& target) const;
	std::vector<Dependency> mDependencies {};
	std::vector<Candidate> mCandidates {};
	std::vector<Features> mRows {};
	Features mMean {};
	Features mInverseDeviation {};
};
}
