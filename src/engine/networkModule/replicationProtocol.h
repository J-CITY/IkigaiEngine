#pragma once
#include "replication.h"
#include <optional>

namespace IKIGAI::NETWORK::DETAIL {
inline constexpr size_t InputWindow = 64;
inline constexpr uint64_t TimeoutTicks = 250;
inline constexpr uint64_t SnapshotInterval = 2;

struct InputBatch {
	uint64_t session = 0;
	NetworkId owner = 0;
	uint64_t first = 0;
	std::vector<MATH::Vector3f> directions {};
};

struct WorldSnapshot {
	uint64_t session = 0;
	NetworkId owner = 0;
	uint64_t tick = 0;
	uint64_t acknowledged = 0;
	ReplicatedWorld world {};
};

bool SameEndpoint(const Endpoint& a, const Endpoint& b);
bool ValidState(const ReplicatedState& state);
MATH::Vector3f ClampDirection(MATH::Vector3f direction);

std::vector<uint8_t> EncodeInputs(uint64_t session, NetworkId owner, uint64_t first, const std::deque<MATH::Vector3f>& inputs);
std::optional<InputBatch> DecodeInputs(std::span<const uint8_t> bytes);
std::vector<uint8_t> EncodeSnapshot(uint64_t session, NetworkId owner, uint64_t tick, uint64_t acknowledged, const ReplicatedWorld& world);
std::optional<WorldSnapshot> DecodeSnapshot(std::span<const uint8_t> bytes);
}
