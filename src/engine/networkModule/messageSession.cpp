#include "messageSession.h"
#include "networkRuntime.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <deque>
#include <random>
#include <string_view>
#include <utility>

namespace IKIGAI::NETWORK {
namespace {
	using Clock = std::chrono::steady_clock;
	using Bytes = std::vector<uint8_t>;
	using namespace std::chrono_literals;
	constexpr int MaxPeers = 24;
	constexpr size_t MaxPayload = 1100;
	constexpr size_t BatchLimit = 64;
	constexpr size_t HeaderSize = 21;
	enum class Kind : uint8_t { Hello = 1, Welcome, Full, Heartbeat, Data, Goodbye };

	bool validAddress(std::string_view address) {
		for (int i = 0; i < 4; ++i) {
			auto part = address.substr(0, address.find('.'));
			unsigned octet = 0;
			auto parsed = std::from_chars(part.data(), part.data() + part.size(), octet);
			if (parsed.ec != std::errc() || parsed.ptr != part.data() + part.size() || octet > 255 || (part.size() > 1 && part.front() == '0')
				|| (i == 0 && (octet == 0 || octet >= 224))) {
				return false;
			}
			if (i == 3) {
				return part.size() == address.size();
			}
			if (part.size() == address.size()) {
				return false;
			}
			address.remove_prefix(part.size() + 1);
		}
		return false;
	}

	uint64_t nonce() {
		std::random_device device;
		return std::uniform_int_distribution<uint64_t> { 1 }(device);
	}

	struct Header {
		Kind kind;
		uint8_t id;
		uint64_t session;
		uint64_t sequence;
	};

	// IM v1. Control packets have no body. UDP supplies the payload boundary.
	Bytes encode(Header header, const Bytes& payload = {}) {
		Bytes bytes { 'I', 'M', 1, static_cast<uint8_t>(header.kind), header.id };
		bytes.reserve(HeaderSize + payload.size());
		for (uint64_t value : { header.session, header.sequence }) {
			for (int shift = 0; shift < 64; shift += 8) {
				bytes.push_back(static_cast<uint8_t>(value >> shift));
			}
		}
		bytes.insert(bytes.end(), payload.begin(), payload.end());
		return bytes;
	}

	Header decode(const Bytes& bytes) {
		if (bytes.size() < HeaderSize || bytes.size() > HeaderSize + MaxPayload || bytes[0] != 'I' || bytes[1] != 'M' || bytes[2] != 1
			|| bytes[3] < uint8_t(Kind::Hello) || bytes[3] > uint8_t(Kind::Goodbye) || bytes[4] >= MaxPeers
			|| (bytes[3] != uint8_t(Kind::Data) && bytes.size() != HeaderSize)) {
			return {};
		}
		Header header { static_cast<Kind>(bytes[3]), bytes[4], 0, 0 };
		for (int i = 0; i < 8; ++i) {
			header.session |= uint64_t(bytes[5 + i]) << (8 * i);
			header.sequence |= uint64_t(bytes[13 + i]) << (8 * i);
		}
		return header;
	}

	struct Peer {
		Endpoint endpoint {};
		uint64_t request = 0;
		uint64_t session = 0;
		uint64_t sent = 0;
		uint64_t received = 0;
		Clock::time_point lastHeard {};
		Clock::time_point nextHeartbeat {};
		bool matches(const Endpoint& sender) const {
			return endpoint.port == sender.port && endpoint.address == sender.address;
		}
	};
}

struct MessageSession::Impl {
	NetworkRuntime& runtime;
	std::shared_future<std::shared_ptr<UdpSocket>> binding {};
	std::shared_ptr<UdpSocket> socket {};
	std::shared_future<std::vector<Datagram>> exchange {};
	std::array<Peer, MaxPeers> peers {};
	std::vector<OutgoingDatagram> outgoing {};
	std::deque<std::pair<int, Bytes>> incoming {};
	int capacity = 0;
	int local = -1;
	const char* state = "CLOSED";

	explicit Impl(NetworkRuntime& runtime)
		: runtime(runtime) { }

	bool bind(uint16_t port) {
		if (!runtime.capabilities().udp) {
			state = "UDP UNAVAILABLE";
			return false;
		}
		try {
			binding = runtime.bindUdp({ "0.0.0.0", port }).result;
			state = "CONNECTING";
			return true;
		} catch (const std::exception&) {
			state = "BIND FAILED";
			return false;
		}
	}

	void enqueue(Peer& peer, Kind kind, const Bytes& payload = {}) {
		outgoing.push_back({ peer.endpoint, encode({ kind, uint8_t(local), peer.session, ++peer.sent }, payload) });
		peer.nextHeartbeat = Clock::now() + 500ms;
	}

	void disconnect(int id) {
		std::erase_if(incoming, [id](const auto& message) { return message.first == id; });
		peers[id] = {};
		if (id == 0) {
			local = -1;
			state = "TIMEOUT";
			socket.reset();
			outgoing.clear();
		}
	}

	void accept(const Endpoint& endpoint, uint64_t request, Clock::time_point now) {
		if (!endpoint.port || endpoint.address.empty() || outgoing.size() == BatchLimit) {
			return;
		}
		int slot = -1;
		for (int id = 1; id < capacity; ++id) {
			auto& peer = peers[id];
			if (!peer.session && slot < 0) {
				slot = id;
			}
			if (peer.session && peer.matches(endpoint)) {
				if (peer.request != request || peer.received) {
					return;
				}
				slot = id;
				break;
			}
		}
		if (slot < 0) {
			outgoing.push_back({ endpoint, encode({ Kind::Full, 0, request, 0 }) });
			return;
		}
		auto& peer = peers[slot];
		if (!peer.session) {
			peer = Peer { endpoint, request, nonce() };
		}
		peer.lastHeard = now;
		peer.nextHeartbeat = now + 500ms;
		outgoing.push_back({ endpoint, encode({ Kind::Welcome, uint8_t(slot), request, peer.session }) });
	}

	void process(const Datagram& datagram, Clock::time_point now) {
		const auto header = decode(datagram.bytes);
		if (!header.session) {
			return;
		}
		if (local == 0 && header.kind == Kind::Hello && !header.id && !header.sequence) {
			accept(datagram.sender, header.session, now);
			return;
		}
		if (local < 0) {
			auto& host = peers[0];
			if (!host.matches(datagram.sender) || header.session != host.request) {
				return;
			}
			if (header.kind == Kind::Full && !header.id && !header.sequence) {
				host.lastHeard = now;
				state = "SERVER FULL";
			}
			if (header.kind == Kind::Welcome && header.id && header.sequence) {
				local = header.id;
				host.session = header.sequence;
				host.lastHeard = now;
				host.nextHeartbeat = now;
				state = "CONNECTED";
			}
			return;
		}
		const int id = header.id;
		if ((local == 0 ? id == 0 || id >= capacity : id != 0) || header.kind < Kind::Heartbeat) {
			return;
		}
		auto& peer = peers[id];
		if (header.session != peer.session || !peer.matches(datagram.sender) || header.sequence <= peer.received) {
			return;
		}
		peer.received = header.sequence;
		peer.lastHeard = now;
		if (header.kind == Kind::Goodbye) {
			disconnect(id);
		}
		else if (header.kind == Kind::Data) {
			if (incoming.size() == BatchLimit) {
				incoming.pop_front();
			}
			incoming.emplace_back(id, Bytes(datagram.bytes.begin() + HeaderSize, datagram.bytes.end()));
		}
	}

	void poll() {
		const auto now = Clock::now();
		if (binding.valid() && binding.wait_for(0ms) == std::future_status::ready) {
			socket = binding.get();
			binding = {};
			if (capacity) {
				local = 0;
				state = "HOST";
			}
			else {
				peers[0].lastHeard = now;
			}
		}
		if (!socket || (exchange.valid() && exchange.wait_for(0ms) != std::future_status::ready)) {
			return;
		}
		if (exchange.valid()) {
			for (const auto& datagram : exchange.get()) {
				process(datagram, now);
				if (!socket) {
					break;
				}
			}
			exchange = {};
		}
		for (int id = 0; id < MaxPeers && socket; ++id) {
			auto& peer = peers[id];
			if (!peer.request) {
				continue;
			}
			if (now - peer.lastHeard >= 5s) {
				disconnect(id);
			}
			else if (now >= peer.nextHeartbeat && outgoing.size() < BatchLimit) {
				if (local < 0) {
					outgoing.push_back({ peer.endpoint, encode({ Kind::Hello, 0, peer.request, 0 }) });
					peer.nextHeartbeat = now + 500ms;
				}
				else {
					enqueue(peer, Kind::Heartbeat);
				}
			}
		}
		if (socket) {
			exchange = socket->exchange(std::exchange(outgoing, {})).result;
		}
	}
};

MessageSession::MessageSession(NetworkRuntime& runtime)
	: mImpl(std::make_unique<Impl>(runtime)) { }

MessageSession::~MessageSession() {
	close();
}

void MessageSession::close() {
	auto& impl = *mImpl;
	if (impl.socket && impl.local >= 0) {
		impl.outgoing.clear();
		for (auto& peer : impl.peers) {
			if (peer.session) {
				impl.enqueue(peer, Kind::Goodbye);
			}
		}
		if (!impl.outgoing.empty()) {
			impl.socket->exchange(std::move(impl.outgoing));
		}
	}
	impl.binding = {};
	impl.exchange = {};
	impl.socket.reset();
	impl.peers = {};
	impl.incoming.clear();
	impl.outgoing.clear();
	impl.capacity = 0;
	impl.local = -1;
	impl.state = "CLOSED";
}

bool MessageSession::host(uint16_t port, int capacity) {
	close();
	if (!port || capacity < 1 || capacity > MaxPeers) {
		mImpl->state = "BIND FAILED";
		return false;
	}
	mImpl->capacity = capacity;
	return mImpl->bind(port);
}

bool MessageSession::join(const std::string& address, uint16_t port) {
	close();
	if (!port || !validAddress(address)) {
		mImpl->state = "INVALID ADDRESS";
		return false;
	}
	mImpl->peers[0] = Peer { { address, port }, nonce() };
	return mImpl->bind(0);
}

void MessageSession::poll() {
	try {
		mImpl->poll();
	} catch (const std::exception&) {
		const bool binding = mImpl->binding.valid();
		close();
		mImpl->state = binding ? "BIND FAILED" : "UDP ERROR";
	}
}

int MessageSession::localId() const {
	return mImpl->local;
}

bool MessageSession::peerActive(int id) const {
	return mImpl->local >= 0 && id >= 0 && id < MaxPeers && (id == mImpl->local || mImpl->peers[id].session);
}

std::string MessageSession::status() const {
	return mImpl->state;
}

bool MessageSession::send(int destination, std::vector<uint8_t> payload) {
	auto& impl = *mImpl;
	if (impl.local < 0 || payload.size() > MaxPayload || (destination == -1 && impl.local != 0)) {
		return false;
	}
	const auto target = [&](const Peer& peer) { return peer.session && (destination == -1 || &peer == &impl.peers[destination]); };
	if (destination < -1 || destination >= MaxPeers) {
		return false;
	}
	const auto count = std::count_if(impl.peers.begin(), impl.peers.end(), target);
	if (!count || impl.outgoing.size() + count > BatchLimit) {
		return false;
	}
	for (auto& peer : impl.peers) {
		if (target(peer)) {
			impl.enqueue(peer, Kind::Data, payload);
		}
	}
	return true;
}

bool MessageSession::receive(int& sender, std::vector<uint8_t>& payload) {
	auto& incoming = mImpl->incoming;
	if (incoming.empty()) {
		return false;
	}
	sender = incoming.front().first;
	payload = std::move(incoming.front().second);
	incoming.pop_front();
	return true;
}
}
