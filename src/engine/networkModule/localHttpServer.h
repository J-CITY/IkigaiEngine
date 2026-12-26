#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>

namespace IKIGAI::NETWORK {
class NetworkRuntime;
struct LocalHttpRequest {
	std::unordered_map<std::string, std::string> headers {};
	std::string body {};
};
struct LocalHttpResponse {
	unsigned status = 200;
	std::string body {};
};

// Fixed loopback, bearer-protected POST endpoint. One JSON message per connection.
class LocalHttpServer {
public:
	using Encode = std::function<LocalHttpResponse()>;
	using Reply = std::function<void(Encode)>;
	using Handler = std::function<void(LocalHttpRequest, Reply)>;
	LocalHttpServer(NetworkRuntime& runtime, std::uint16_t port, std::string path, std::string token, Handler handler);
	~LocalHttpServer();
	LocalHttpServer(const LocalHttpServer&) = delete;
	LocalHttpServer& operator=(const LocalHttpServer&) = delete;
	void requestStop();
	[[nodiscard]] bool finished() const;

private:
	struct Impl;
	std::shared_ptr<Impl> mImpl {};
};
}
