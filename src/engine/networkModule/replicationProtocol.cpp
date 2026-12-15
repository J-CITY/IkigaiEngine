#include "replicationProtocol.h"
#include <bit>
#include <limits>

namespace IKIGAI::NETWORK::DETAIL {
namespace {
	// IK, protocol version 1, packet type. All numbers use little endian.
	enum class Kind : uint8_t { Join = 1, Input, Snapshot };
	constexpr size_t PrefixSize = 16;
	constexpr size_t DirectionSize = 12;
	constexpr size_t EntitySize = 44;
	constexpr size_t PacketLimit = 1200;
	static_assert(std::numeric_limits<float>::is_iec559 && sizeof(float) == 4);
	static_assert(PrefixSize + 9 + InputWindow * DirectionSize <= PacketLimit);
	static_assert(PrefixSize + 17 + MaxReplicatedEntities * EntitySize <= PacketLimit);

	struct Writer {
		std::vector<uint8_t> bytes {};
		Writer(Kind kind, uint64_t session, NetworkId owner) {
			bytes.reserve(PacketLimit);
			bytes.insert(bytes.end(), { 'I', 'K', 1, static_cast<uint8_t>(kind) });
			number(session);
			number(owner);
		}
		template <typename T> void number(T value) {
			for (size_t i = 0; i < sizeof(T); ++i) {
				bytes.push_back(static_cast<uint8_t>(value >> (8 * i)));
			}
		}
		void scalar(float value) {
			number(std::bit_cast<uint32_t>(value));
		}
		void vector(const MATH::Vector3f& value) {
			scalar(value.x);
			scalar(value.y);
			scalar(value.z);
		}
	};

	struct Reader {
		std::span<const uint8_t> remaining;
		// Callers check the entire fixed-size record before reading its fields.
		template <typename T> T number() {
			T value = 0;
			for (size_t i = 0; i < sizeof(T); ++i) {
				value |= static_cast<T>(remaining[i]) << (8 * i);
			}
			remaining = remaining.subspan(sizeof(T));
			return value;
		}
		float scalar() {
			return std::bit_cast<float>(number<uint32_t>());
		}
		MATH::Vector3f vector() {
			return { scalar(), scalar(), scalar() };
		}
		bool header(Kind kind, uint64_t& session, NetworkId& owner) {
			if (remaining.size() < PrefixSize || remaining.size() > PacketLimit || remaining[0] != 'I' || remaining[1] != 'K' || remaining[2] != 1
				|| remaining[3] != static_cast<uint8_t>(kind)) {
				return false;
			}
			remaining = remaining.subspan(4);
			session = number<uint64_t>();
			owner = number<uint32_t>();
			return session && (kind == Kind::Join ? owner == 0 : owner != 0);
		}
	};

	bool Finite(const MATH::Vector3f& value) {
		return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
	}
}

bool SameEndpoint(const Endpoint& a, const Endpoint& b) {
	return a.port == b.port && a.address == b.address;
}

bool ValidState(const ReplicatedState& state) {
	return Finite(state.position) && Finite(state.velocity) && MATH::QuaternionF::IsNormalized(state.rotation);
}

MATH::Vector3f ClampDirection(MATH::Vector3f direction) {
	if (!Finite(direction)) {
		return {};
	}
	const double magnitude = std::hypot(double(direction.x), double(direction.y), double(direction.z));
	return magnitude > 1.0 ? direction * static_cast<float>(1.0 / magnitude) : direction;
}

std::vector<uint8_t> EncodeInputs(uint64_t session, NetworkId owner, uint64_t first, const std::deque<MATH::Vector3f>& inputs) {
	Writer out(owner ? Kind::Input : Kind::Join, session, owner);
	if (owner) {
		out.number(first);
		out.bytes.push_back(static_cast<uint8_t>(inputs.size()));
		for (const auto& input : inputs) {
			out.vector(input);
		}
	}
	return std::move(out.bytes);
}

std::optional<InputBatch> DecodeInputs(std::span<const uint8_t> bytes) {
	Reader in { bytes };
	InputBatch batch {};
	if (bytes.size() == PrefixSize && in.header(Kind::Join, batch.session, batch.owner)) {
		return batch;
	}
	if (!in.header(Kind::Input, batch.session, batch.owner) || in.remaining.size() < 9) {
		return std::nullopt;
	}
	batch.first = in.number<uint64_t>();
	const auto count = in.number<uint8_t>();
	if (!batch.first || !count || count > InputWindow || in.remaining.size() != count * DirectionSize || batch.first > UINT64_MAX - count) {
		return std::nullopt;
	}
	batch.directions.reserve(count);
	for (size_t i = 0; i < count; ++i) {
		const auto input = in.vector();
		if (!Finite(input)) {
			return std::nullopt;
		}
		batch.directions.push_back(ClampDirection(input));
	}
	return batch;
}

std::vector<uint8_t> EncodeSnapshot(uint64_t session, NetworkId owner, uint64_t tick, uint64_t acknowledged, const ReplicatedWorld& world) {
	Writer out(Kind::Snapshot, session, owner);
	out.number(tick);
	out.number(acknowledged);
	out.bytes.push_back(static_cast<uint8_t>(world.size()));
	for (const auto& [id, state] : world) {
		out.number(id);
		out.vector(state.position);
		out.scalar(state.rotation.x);
		out.scalar(state.rotation.y);
		out.scalar(state.rotation.z);
		out.scalar(state.rotation.w);
		out.vector(state.velocity);
	}
	return std::move(out.bytes);
}

std::optional<WorldSnapshot> DecodeSnapshot(std::span<const uint8_t> bytes) {
	Reader in { bytes };
	WorldSnapshot snapshot {};
	if (!in.header(Kind::Snapshot, snapshot.session, snapshot.owner) || in.remaining.size() < 17) {
		return std::nullopt;
	}
	snapshot.tick = in.number<uint64_t>();
	snapshot.acknowledged = in.number<uint64_t>();
	const auto count = in.number<uint8_t>();
	if (!snapshot.tick || !count || count > MaxReplicatedEntities || in.remaining.size() != count * EntitySize) {
		return std::nullopt;
	}
	for (size_t i = 0; i < count; ++i) {
		const auto id = in.number<uint32_t>();
		ReplicatedState state {};
		state.position = in.vector();
		state.rotation = MATH::QuaternionF { in.scalar(), in.scalar(), in.scalar(), in.scalar() };
		state.velocity = in.vector();
		if (!id || !ValidState(state) || !snapshot.world.emplace(id, state).second) {
			return std::nullopt;
		}
	}
	if (!snapshot.world.contains(snapshot.owner)) {
		return std::nullopt;
	}
	return snapshot;
}
}
