#pragma once
#include "mathModule/math.h"
#include "networkRuntime.h"
#include <deque>

namespace IKIGAI::NETWORK {
using NetworkId = uint32_t;
inline constexpr float ReplicationStepSeconds = 1.0f / 50.0f;
inline constexpr size_t MaxReplicatedEntities = 24;

struct ReplicatedState {
	MATH::Vector3f position {};
	MATH::QuaternionF rotation {};
	MATH::Vector3f velocity {};
};
using ReplicatedWorld = std::map<NetworkId, ReplicatedState>;

// Called for one fixed step, including during replay. Keep side effects outside this function.
using MovementStep = ReplicatedState (*)(ReplicatedState state, MATH::Vector3f direction, float seconds);
ReplicatedState MoveKinematic(ReplicatedState state, MATH::Vector3f direction, float seconds);

class ReplicationServer {
	struct Player {
		Endpoint endpoint {};
		uint64_t session = 0;
		uint64_t lastHeard = 0;
		uint64_t acknowledged = 0;
		std::deque<MATH::Vector3f> inputs {};
	};
	MovementStep mMove;
	uint64_t mTick = 0;
	NetworkId mNextId = 1;
	ReplicatedWorld mWorld {};
	std::map<NetworkId, Player> mPlayers {};

	void receive(const Datagram& packet);

public:
	explicit ReplicationServer(MovementStep move = MoveKinematic);
	// Call once per fixed step, including when there are no packets.
	std::vector<OutgoingDatagram> step(std::span<const Datagram> incoming = {});
	// Server-owned entities share the same ID space as players. Zero indicates failure.
	NetworkId spawn(const ReplicatedState& initial = {});
	bool setState(NetworkId id, const ReplicatedState& state);
	bool despawn(NetworkId id);
	[[nodiscard]] const ReplicatedWorld& world() const;
};

enum class ReplicationStatus { Connecting, Connected, TimedOut };

class ReplicationClient {
	struct Snapshot {
		uint64_t tick = 0;
		ReplicatedWorld world {};
	};
	Endpoint mServer;
	uint64_t mSession;
	MovementStep mMove;
	NetworkId mOwner = 0;
	uint64_t mAcknowledged = 0;
	uint64_t mSilentTicks = 0;
	ReplicatedState mPredicted {};
	std::deque<MATH::Vector3f> mPending {};
	std::deque<Snapshot> mSnapshots {};
	double mRenderTick = 0.0;

	void receive(const Datagram& packet);

public:
	// Use a fresh nonzero session nonce for every connection and a numeric server address.
	ReplicationClient(Endpoint server, uint64_t session, MovementStep move = MoveKinematic);
	std::vector<OutgoingDatagram> step(MATH::Vector3f direction, std::span<const Datagram> incoming = {});
	[[nodiscard]] ReplicationStatus status() const;
	[[nodiscard]] NetworkId localId() const;
	[[nodiscard]] size_t pendingInputs() const;
	// The local pose is predicted. Other poses are sampled at a delayed server tick.
	[[nodiscard]] ReplicatedWorld sample(double fixedStepAlpha = 0.0) const;
};

// One channel per bound socket. The simulation never waits for the I/O thread.
class ReplicationChannel {
	std::shared_ptr<UdpSocket> mSocket;
	std::shared_future<std::vector<Datagram>> mExchange {};
	template <class Step> void exchange(Step simulate);

public:
	explicit ReplicationChannel(std::shared_ptr<UdpSocket> socket);
	ReplicationChannel(const ReplicationChannel&) = delete;
	ReplicationChannel& operator=(const ReplicationChannel&) = delete;
	void step(ReplicationServer& server);
	void step(ReplicationClient& client, MATH::Vector3f direction);
};
}
