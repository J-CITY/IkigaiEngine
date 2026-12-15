#include "replicationProtocol.h"
#include <algorithm>

namespace IKIGAI::NETWORK {
ReplicatedState MoveKinematic(ReplicatedState state, MATH::Vector3f direction, float seconds) {
	constexpr float speed = 5.0f;
	state.velocity = direction * speed;
	state.position += state.velocity * seconds;
	return state;
}

ReplicationServer::ReplicationServer(MovementStep move)
	: mMove(move) {
	if (!move) {
		throw std::invalid_argument("Replication requires a movement step");
	}
}

NetworkId ReplicationServer::spawn(const ReplicatedState& initial) {
	if (mWorld.size() >= MaxReplicatedEntities || !mNextId || !DETAIL::ValidState(initial)) {
		return 0;
	}
	const auto id = mNextId++;
	mWorld.emplace(id, initial);
	return id;
}

bool ReplicationServer::setState(NetworkId id, const ReplicatedState& state) {
	auto it = mWorld.find(id);
	if (it == mWorld.end() || !DETAIL::ValidState(state)) {
		return false;
	}
	it->second = state;
	return true;
}

bool ReplicationServer::despawn(NetworkId id) {
	mPlayers.erase(id);
	return mWorld.erase(id) != 0;
}

const ReplicatedWorld& ReplicationServer::world() const {
	return mWorld;
}

void ReplicationServer::receive(const Datagram& packet) {
	const auto batch = DETAIL::DecodeInputs(packet.bytes);
	if (!batch || packet.sender.address.empty() || !packet.sender.port) {
		return;
	}
	if (!batch->owner) {
		// Retransmitted joins are idempotent. Never reassign an active endpoint.
		for (auto& [id, player] : mPlayers) {
			if (DETAIL::SameEndpoint(packet.sender, player.endpoint)) {
				if (player.session == batch->session && !player.acknowledged) {
					player.lastHeard = mTick;
				}
				return;
			}
		}
		if (const auto id = spawn()) {
			mPlayers.emplace(id, Player { packet.sender, batch->session, mTick });
		}
		return;
	}
	auto it = mPlayers.find(batch->owner);
	if (it == mPlayers.end()) {
		return;
	}
	auto& player = it->second;
	if (player.session != batch->session || !DETAIL::SameEndpoint(player.endpoint, packet.sender)) {
		return;
	}

	// Every datagram repeats the unacknowledged prefix. Only append contiguous new commands.
	const auto next = player.acknowledged + player.inputs.size() + 1;
	const auto end = batch->first + batch->directions.size();
	if (batch->first > next || end <= next || end - next > DETAIL::InputWindow - player.inputs.size()) {
		return;
	}
	player.inputs.insert(player.inputs.end(), batch->directions.begin() + (next - batch->first), batch->directions.end());
	player.lastHeard = mTick;
}

std::vector<OutgoingDatagram> ReplicationServer::step(std::span<const Datagram> incoming) {
	++mTick;
	for (const auto& packet : incoming) {
		receive(packet);
	}
	std::erase_if(mPlayers, [this](const auto& entry) {
		if (mTick - entry.second.lastHeard < DETAIL::TimeoutTicks) {
			return false;
		}
		mWorld.erase(entry.first);
		return true;
	});
	for (auto& [id, player] : mPlayers) {
		// A burst of packets cannot grant more than one simulation step per tick.
		if (!player.inputs.empty()) {
			setState(id, mMove(mWorld.at(id), player.inputs.front(), ReplicationStepSeconds));
			player.inputs.pop_front();
			++player.acknowledged;
		}
	}
	std::vector<OutgoingDatagram> outgoing;
	if (mTick % DETAIL::SnapshotInterval == 0) {
		outgoing.reserve(mPlayers.size());
		for (const auto& [id, player] : mPlayers) {
			// Until the peer echoes its assigned ID, only reply to a recent join.
			if (!player.acknowledged && mTick - player.lastHeard >= DETAIL::SnapshotInterval) {
				continue;
			}
			outgoing.push_back({ player.endpoint, DETAIL::EncodeSnapshot(player.session, id, mTick, player.acknowledged, mWorld) });
		}
	}
	return outgoing;
}
}
