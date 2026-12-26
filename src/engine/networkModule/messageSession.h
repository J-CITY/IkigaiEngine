#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace IKIGAI::NETWORK {
class NetworkRuntime;

// Best-effort UDP messages for trusted LANs. Use from one thread while runtime is alive.
class MessageSession {
public:
	explicit MessageSession(NetworkRuntime& runtime);
	~MessageSession();

	// True means startup was queued. Poll until HOST or CONNECTED before sending.
	bool host(uint16_t port, int capacity);
	bool join(const std::string& address, uint16_t port);
	void close();
	void poll();

	int localId() const;
	bool peerActive(int id) const;
	std::string status() const;

	// Host sends to a client or broadcasts to -1. A client sends to host 0.
	// Messages up to 1100 bytes are queued for the next exchange.
	bool send(int destination, std::vector<uint8_t> payload);
	bool receive(int& sender, std::vector<uint8_t>& payload);

private:
	struct Impl;
	std::unique_ptr<Impl> mImpl;
};
}
