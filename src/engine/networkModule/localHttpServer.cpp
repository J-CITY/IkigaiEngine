#include "localHttpServer.h"
#include "networkAsioInternal.h"
#include <algorithm>
#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <cctype>

namespace IKIGAI::NETWORK {
namespace {
	namespace asio = boost::asio;
	namespace beast = boost::beast;
	namespace http = beast::http;
	using Tcp = asio::ip::tcp;
	using namespace std::chrono_literals;

	bool matches(std::string_view supplied, std::string_view expected) {
		if (supplied.size() != expected.size()) {
			return false;
		}
		unsigned difference = 0;
		for (std::size_t i = 0; i < expected.size(); ++i) {
			difference |= static_cast<unsigned char>(supplied[i] ^ expected[i]);
		}
		return difference == 0;
	}
	struct EndpointPolicy {
		std::string host {};
		std::string path {};
		std::string bearer {};
		LocalHttpServer::Handler handler {};
		std::chrono::steady_clock::time_point window {};
		unsigned requests = 0;

		unsigned validate(const http::request<http::string_body>& request) {
			const auto now = std::chrono::steady_clock::now();
			if (now - window >= 1s) {
				window = now;
				requests = 0;
			}
			if (++requests > 120) {
				return 429;
			}
			if (request.count(http::field::host) != 1 || request[http::field::host] != host) {
				return 400;
			}
			// Native clients have no Origin. No browser origin is allowed.
			if (request.count(http::field::origin)) {
				return 403;
			}
			if (request.count(http::field::authorization) != 1 || !matches(request[http::field::authorization], bearer)) {
				return 401;
			}
			if (request.target() != path) {
				return 404;
			}
			if (request.method() != http::verb::post) {
				return 405;
			}
			const auto content = request[http::field::content_type];
			if (request.count(http::field::content_type) != 1 || !beast::iequals(content.substr(0, content.find(';')), "application/json")) {
				return 415;
			}
			return 200;
		}
	};

	struct Connection : std::enable_shared_from_this<Connection> {
		std::shared_ptr<DETAIL::AsioState> runtime;
		std::shared_ptr<EndpointPolicy> policy;
		beast::tcp_stream stream;
		asio::steady_timer timeout;
		LocalHttpServer::Encode encode {};
		bool closed = false;

		Connection(std::shared_ptr<DETAIL::AsioState> state, std::shared_ptr<EndpointPolicy> endpoint, Tcp::socket socket)
			: runtime(std::move(state))
			, policy(std::move(endpoint))
			, stream(std::move(socket))
			, timeout(runtime->io) { }
		void close() {
			closed = true;
			timeout.cancel();
			boost::system::error_code ignored;
			stream.socket().close(ignored);
		}
		asio::awaitable<LocalHttpResponse> receive() {
			beast::flat_buffer buffer;
			http::request_parser<http::string_body> parser;
			parser.header_limit(8192);
			parser.body_limit(65536);
			stream.expires_after(4s);
			boost::system::error_code error;
			co_await http::async_read_header(stream, buffer, parser, asio::redirect_error(asio::use_awaitable, error));
			if (error == http::error::body_limit) {
				co_return LocalHttpResponse { 413 };
			}
			if (error) {
				co_return LocalHttpResponse { 400 };
			}
			auto& message = parser.get();
			const auto status = policy->validate(message);
			if (status != 200) {
				co_return LocalHttpResponse { status };
			}
			LocalHttpRequest request;
			// Only forward protocol metadata. Credentials never leave the transport.
			for (const auto& header : message) {
				std::string name(header.name_string());
				std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
				if (name.starts_with("mcp-") && !request.headers.emplace(name, std::string(header.value())).second) {
					co_return LocalHttpResponse { 400 };
				}
			}
			co_await http::async_read(stream, buffer, parser, asio::redirect_error(asio::use_awaitable, error));
			if (error == http::error::body_limit) {
				co_return LocalHttpResponse { 413 };
			}
			if (error) {
				co_return LocalHttpResponse { 400 };
			}
			request.body = std::move(message.body());
			timeout.expires_after(4s);
			policy->handler(std::move(request), [weak = weak_from_this()](LocalHttpServer::Encode build) {
				if (auto connection = weak.lock()) {
					connection->runtime->post([weak, build = std::move(build)]() mutable {
						if (auto target = weak.lock(); target && !target->closed && !target->encode) {
							target->encode = std::move(build);
							target->timeout.cancel();
						}
					});
				}
			});
			co_await timeout.async_wait(asio::redirect_error(asio::use_awaitable, error));
			if (!encode) {
				co_return LocalHttpResponse { 504 };
			}
			co_return encode();
		}
		asio::awaitable<void> run() {
			auto result = co_await receive();
			if (closed) {
				co_return;
			}
			if (result.body.size() > 256 * 1024) {
				result = { 500 };
			}
			http::response<http::string_body> response { static_cast<http::status>(result.status), 11 };
			response.keep_alive(false);
			response.set(http::field::cache_control, "no-store");
			if (result.status == 401) {
				response.set(http::field::www_authenticate, "Bearer");
			}
			if (result.status == 405) {
				response.set(http::field::allow, "POST");
			}
			if (!result.body.empty()) {
				response.set(http::field::content_type, "application/json");
				response.body() = std::move(result.body);
			}
			response.prepare_payload();
			stream.expires_after(3s);
			co_await http::async_write(stream, response, asio::use_awaitable);
		}
	};
}

struct LocalHttpServer::Impl {
	std::shared_ptr<DETAIL::AsioState> runtime;
	Tcp::acceptor listener;
	std::shared_ptr<EndpointPolicy> policy;
	std::vector<std::weak_ptr<Connection>> active {};
	Operation<void> listening {};

	Impl(NetworkRuntime& network, std::uint16_t port, std::string path, std::string token, Handler handler)
		: runtime(NativeAccess::state(network))
		, listener(runtime->io)
		, policy(std::make_shared<EndpointPolicy>()) {
		if (!port || token.empty() || !handler) {
			throw std::invalid_argument("Invalid local endpoint");
		}
		policy->host = "127.0.0.1:" + std::to_string(port);
		policy->path = std::move(path);
		policy->bearer = "Bearer " + token;
		policy->handler = std::move(handler);
		listener.open(Tcp::v4());
#ifndef _WIN32
		listener.set_option(Tcp::acceptor::reuse_address(true));
#endif
		listener.bind({ asio::ip::address_v4::loopback(), port });
		listener.listen(32);
	}
	asio::awaitable<void> accept() {
		while (listener.is_open()) {
			auto socket = co_await listener.async_accept(asio::use_awaitable);
			std::erase_if(active, [](const auto& weak) { return weak.expired(); });
			if (active.size() >= 32) {
				continue;
			}
			auto connection = std::make_shared<Connection>(runtime, policy, std::move(socket));
			active.emplace_back(connection);
			asio::co_spawn(runtime->io, connection->run(), [connection](std::exception_ptr) { connection->close(); });
		}
	}
	void close() {
		boost::system::error_code ignored;
		listener.close(ignored);
		for (auto& weak : active) {
			if (auto connection = weak.lock()) {
				connection->close();
			}
		}
	}
};

LocalHttpServer::LocalHttpServer(NetworkRuntime& runtime, std::uint16_t port, std::string path, std::string token, Handler handler)
	: mImpl(std::make_shared<Impl>(runtime, port, std::move(path), std::move(token), std::move(handler))) {
	// The runtime cancels the listener on shutdown, including outstanding sockets.
	mImpl->listening
		= DETAIL::Start<void>(mImpl->runtime, Timeout::max(), [server = mImpl] { return server->accept(); }, [server = mImpl] { server->close(); });
}
LocalHttpServer::~LocalHttpServer() {
	requestStop();
}
void LocalHttpServer::requestStop() {
	mImpl->listening.cancel();
}
bool LocalHttpServer::finished() const {
	return mImpl->listening.result.wait_for(std::chrono::seconds::zero()) == std::future_status::ready;
}
}
