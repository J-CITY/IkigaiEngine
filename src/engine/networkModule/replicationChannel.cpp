#include "replication.h"

namespace IKIGAI::NETWORK {
ReplicationChannel::ReplicationChannel(std::shared_ptr<UdpSocket> socket)
	: mSocket(std::move(socket)) {
	if (!mSocket) {
		throw std::invalid_argument("Replication requires a bound UDP socket");
	}
}

template <class Step> void ReplicationChannel::exchange(Step simulate) {
	std::span<const Datagram> incoming {};
	if (mExchange.valid()) {
		if (mExchange.wait_for(Timeout::zero()) != std::future_status::ready) {
			// Backpressure: skip sending this tick. The next batch repeats all outstanding input.
			simulate(incoming);
			return;
		}
		incoming = mExchange.get();
	}
	mExchange = mSocket->exchange(simulate(incoming)).result;
}

void ReplicationChannel::step(ReplicationServer& server) {
	exchange([&server](auto incoming) { return server.step(incoming); });
}

void ReplicationChannel::step(ReplicationClient& client, MATH::Vector3f direction) {
	exchange([&client, direction](auto incoming) { return client.step(direction, incoming); });
}
}
