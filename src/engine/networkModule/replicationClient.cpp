#include "replicationProtocol.h"
#include <algorithm>
#include <iterator>

namespace IKIGAI::NETWORK {
namespace {
	constexpr double InterpolationDelay = 2.0 * DETAIL::SnapshotInterval;
	constexpr size_t SnapshotHistory = 16;

	ReplicatedState Interpolate(const ReplicatedState& a, const ReplicatedState& b, float alpha) {
		return { MATH::Vector3f::Lerp(a.position, b.position, alpha),
			MATH::QuaternionF::Normalize(MATH::QuaternionF::Slerp(a.rotation, b.rotation, alpha)),
			MATH::Vector3f::Lerp(a.velocity, b.velocity, alpha) };
	}
}

ReplicationClient::ReplicationClient(Endpoint server, uint64_t session, MovementStep move)
	: mServer(std::move(server))
	, mSession(session)
	, mMove(move) {
	if (mServer.address.empty() || !mServer.port || !session || !move) {
		throw std::invalid_argument("Replication requires a server, nonzero session and movement step");
	}
}

ReplicationStatus ReplicationClient::status() const {
	if (mSilentTicks >= DETAIL::TimeoutTicks) {
		return ReplicationStatus::TimedOut;
	}
	return mOwner ? ReplicationStatus::Connected : ReplicationStatus::Connecting;
}

NetworkId ReplicationClient::localId() const {
	return mOwner;
}

size_t ReplicationClient::pendingInputs() const {
	return mPending.size();
}

void ReplicationClient::receive(const Datagram& packet) {
	if (!DETAIL::SameEndpoint(mServer, packet.sender)) {
		return;
	}
	auto snapshot = DETAIL::DecodeSnapshot(packet.bytes);
	if (!snapshot || snapshot->session != mSession || (mOwner && snapshot->owner != mOwner)
		|| (!mSnapshots.empty() && snapshot->tick <= mSnapshots.back().tick) || snapshot->acknowledged < mAcknowledged
		|| snapshot->acknowledged - mAcknowledged > mPending.size()) {
		return;
	}
	mSilentTicks = 0;
	mOwner = snapshot->owner;
	while (mAcknowledged < snapshot->acknowledged) {
		mPending.pop_front();
		++mAcknowledged;
	}
	// Rewind to the authoritative state, then reapply only inputs newer than its ACK.
	mPredicted = snapshot->world.at(mOwner);
	for (const auto& input : mPending) {
		mPredicted = mMove(mPredicted, input, ReplicationStepSeconds);
	}
	// Start a full interpolation delay behind even if the server just started.
	const double target = static_cast<double>(snapshot->tick) - InterpolationDelay;
	mRenderTick = mSnapshots.empty() ? target : std::max(mRenderTick, target);
	mSnapshots.push_back({ snapshot->tick, std::move(snapshot->world) });
	while (mSnapshots.size() > SnapshotHistory) {
		mSnapshots.pop_front();
	}
}

std::vector<OutgoingDatagram> ReplicationClient::step(MATH::Vector3f direction, std::span<const Datagram> incoming) {
	if (status() == ReplicationStatus::TimedOut) {
		return {};
	}
	++mSilentTicks;
	if (!mSnapshots.empty()) {
		mRenderTick = std::min(mRenderTick + 1.0, static_cast<double>(mSnapshots.back().tick));
	}
	for (const auto& packet : incoming) {
		receive(packet);
	}
	if (status() == ReplicationStatus::TimedOut) {
		mOwner = 0;
		mPending.clear();
		mSnapshots.clear();
		return {};
	}
	if (mOwner && mPending.size() < DETAIL::InputWindow) {
		direction = DETAIL::ClampDirection(direction);
		mPending.push_back(direction);
		mPredicted = mMove(mPredicted, direction, ReplicationStepSeconds);
	}
	std::vector<OutgoingDatagram> outgoing;
	outgoing.push_back({ mServer, DETAIL::EncodeInputs(mSession, mOwner, mAcknowledged + 1, mPending) });
	return outgoing;
}

ReplicatedWorld ReplicationClient::sample(double fixedStepAlpha) const {
	if (mSnapshots.empty()) {
		return {};
	}
	const double time = mRenderTick + std::clamp(fixedStepAlpha, 0.0, 1.0);
	auto older = mSnapshots.begin();
	auto newer = std::next(older);
	while (newer != mSnapshots.end() && newer->tick <= time) {
		older = newer++;
	}
	// Membership changes at the snapshot boundary. Never extrapolate beyond the newest sample.
	auto result = older->world;
	if (newer != mSnapshots.end() && time > older->tick) {
		const auto alpha = static_cast<float>((time - older->tick) / (newer->tick - older->tick));
		for (auto& [id, state] : result) {
			const auto it = newer->world.find(id);
			if (id != mOwner && it != newer->world.end()) {
				state = Interpolate(state, it->second, alpha);
			}
		}
	}
	result[mOwner] = mPredicted;
	return result;
}
}
