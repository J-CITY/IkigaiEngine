#include "mcpProtocol.h"
#include "../api/editorDispatcher.h"
#include "toolCatalog.h"
#include "utilsModule/log/loggerDefine.h"
#include <algorithm>
#include <unordered_map>

namespace IKIGAI::EDITOR {
namespace {
	using Json = nlohmann::json;
	using Response = NETWORK::LocalHttpResponse;
	using Reply = NETWORK::LocalHttpServer::Reply;
	constexpr auto legacy = "2025-11-25";
	constexpr auto modern = "2026-07-28";
	constexpr auto protocolKey = "io.modelcontextprotocol/protocolVersion";
	constexpr auto clientKey = "io.modelcontextprotocol/clientInfo";
	constexpr auto capabilitiesKey = "io.modelcontextprotocol/clientCapabilities";

	std::string dump(const Json& value) {
		return value.dump(-1, ' ', false, Json::error_handler_t::replace);
	}
	Response success(const Json& id, Json result) {
		return { 200, dump({ { "jsonrpc", "2.0" }, { "id", id }, { "result", std::move(result) } }) };
	}
	Response failure(const Json& id, int code, const char* message, unsigned status = 400, Json data = nullptr) {
		Json error = { { "code", code }, { "message", message } };
		if (!data.is_null()) {
			error["data"] = std::move(data);
		}
		return { status, dump({ { "jsonrpc", "2.0" }, { "id", id }, { "error", std::move(error) } }) };
	}
	std::string base64(const std::vector<std::uint8_t>& bytes) {
		constexpr auto alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		std::string data;
		data.reserve((bytes.size() + 2) / 3 * 4);
		for (std::size_t i = 0; i < bytes.size(); i += 3) {
			std::uint32_t value = bytes[i] << 16;
			if (i + 1 < bytes.size()) {
				value |= bytes[i + 1] << 8;
			}
			if (i + 2 < bytes.size()) {
				value |= bytes[i + 2];
			}
			data += alphabet[value >> 18];
			data += alphabet[(value >> 12) & 63];
			data += i + 1 < bytes.size() ? alphabet[(value >> 6) & 63] : '=';
			data += i + 2 < bytes.size() ? alphabet[value & 63] : '=';
		}
		return data;
	}
	Response toolResult(const Json& id, bool direct, Json content, const std::vector<std::uint8_t>* png = nullptr) {
		Json result = { { "isError", content.contains("error") },
			{ "content", Json::array({ Json { { "type", "text" }, { "text", dump(content) } } }) }, { "structuredContent", std::move(content) } };
		if (png) {
			result["content"].push_back(Json { { "type", "image" }, { "mimeType", "image/png" }, { "data", base64(*png) } });
		}
		if (direct) {
			result["resultType"] = "complete";
		}
		return success(id, std::move(result));
	}
	bool validId(const Json& id) {
		return id.is_number_integer() || (id.is_string() && id.get_ref<const std::string&>().size() <= 128);
	}
	bool validClient(const Json& client) {
		return client.is_object() && client.contains("name") && client.at("name").is_string() && client.contains("version")
			&& client.at("version").is_string();
	}
	Json parse(const std::string& body) {
		return Json::parse(body, [](int depth, Json::parse_event_t, Json&) {
			if (depth > 24) {
				throw std::invalid_argument("Request nesting limit exceeded");
			}
			return true;
		});
	}

	class Protocol {
		std::shared_ptr<EditorDispatcher> mDispatcher;
		// Accessed exclusively on the I/O thread. Request IDs can overlap across stateless clients.
		std::unordered_multimap<std::string, std::weak_ptr<EditorDispatcher::Ticket>> mRequests {};
		std::uint64_t mSequence = 0;

		void cancel(const Json& id) {
			if (!validId(id)) {
				return;
			}
			const auto key = dump(id);
			if (mRequests.count(key) != 1) {
				return;
			}
			if (auto ticket = mRequests.find(key)->second.lock()) {
				ticket->cancel();
			}
		}

		void call(const Json& id, bool direct, const Json& params, const Reply& reply) {
			auto send = [&](Response response) { reply([response = std::move(response)] { return response; }); };
			if (!params.contains("name") || !params.at("name").is_string()) {
				return send(failure(id, -32602, "Invalid tool name"));
			}
			const auto catalog = MCP::tools();
			auto spec
				= std::find_if(catalog.begin(), catalog.end(), [&](const auto& tool) { return tool.definition.at("name") == params.at("name"); });
			if (spec == catalog.end()) {
				return send(failure(id, -32602, "Unknown tool"));
			}
			if (!mDispatcher->allows(spec->feature)) {
				return send(toolResult(id, direct, MCP::errorContent(EditorError::Forbidden)));
			}
			const auto args = params.value("arguments", Json::object());
			const auto invalid = MCP::invalidArgument(*spec, args);
			if (!invalid.empty()) {
				return send(toolResult(id, direct, MCP::errorContent(EditorError::InvalidArgument, invalid)));
			}
			const auto start = EditorDispatcher::Clock::now();
			const auto sequence = ++mSequence;
			auto ticket = mDispatcher->submit(
				spec->decode(args), [id, direct, reply, start, sequence, name = spec->definition.at("name").get<std::string>()](EditorResult result) {
					reply([id, direct, start, sequence, name, result = std::move(result)] {
						auto content = MCP::encodeReply(result);
						const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(EditorDispatcher::Clock::now() - start);
						if (name != "logs_tail") {
							LOG_INFO << "MCP #" << sequence << " " << name << " " << elapsed.count() << " ms "
									 << (content.contains("error") ? content.at("error").at("code").get<std::string>() : "ok");
						}
						if (name == "capture_get_result" && !result.isErr()) {
							auto value = result.unwrap();
							if (auto* diag = std::get_if<DiagnosticSnapshot>(&value.snapshot); diag && diag->png) {
								return toolResult(id, direct, std::move(content), diag->png.get());
							}
						}
						return toolResult(id, direct, std::move(content));
					});
				});
			if (!direct) {
				mRequests.emplace(dump(id), ticket);
			}
		}

	public:
		explicit Protocol(std::shared_ptr<EditorDispatcher> dispatcher)
			: mDispatcher(std::move(dispatcher)) { }
		void handle(NETWORK::LocalHttpRequest request, const Reply& reply) {
			std::erase_if(mRequests, [](const auto& entry) { return entry.second.expired(); });
			auto send = [&](Response response) { reply([response = std::move(response)] { return response; }); };
			Json message;
			try {
				message = parse(request.body);
			} catch (const std::exception&) {
				return send(failure(nullptr, -32700, "Parse error"));
			}
			if (!message.is_object() || !message.contains("jsonrpc") || message.at("jsonrpc") != "2.0" || !message.contains("method")
				|| !message.at("method").is_string() || (message.contains("id") && !validId(message.at("id")))) {
				return send(failure(nullptr, -32600, "Invalid request"));
			}
			const auto id = message.contains("id") ? message.at("id") : Json(nullptr);
			const auto method = message.at("method").get<std::string>();
			const auto params = message.value("params", Json::object());
			if (!params.is_object()) {
				return send(failure(id, -32602, "Expected object params"));
			}
			const auto meta = params.value("_meta", Json::object());
			if (!meta.is_object()) {
				return send(failure(id, -32602, "Invalid request metadata"));
			}
			const auto& version = request.headers["mcp-protocol-version"];
			const bool direct = version == modern || method == "server/discover" || meta.contains(protocolKey) || meta.contains(clientKey)
				|| meta.contains(capabilitiesKey) || request.headers.contains("mcp-method") || request.headers.contains("mcp-name");
			const Json versions = Json::array({ modern, legacy });
			if (!version.empty() && version != legacy && version != modern && (direct || method != "initialize")) {
				return send(failure(id, -32022, "Unsupported protocol version", 400, { { "requested", version }, { "supported", versions } }));
			}
			if (direct) {
				if (version != modern || !meta.contains(protocolKey) || meta.at(protocolKey) != version || request.headers["mcp-method"] != method
					|| (method == "tools/call"
						&& (!params.contains("name") || !request.headers.contains("mcp-name") || params.at("name") != request.headers.at("mcp-name")))
					|| (method != "tools/call" && request.headers.contains("mcp-name"))) {
					return send(failure(id, -32020, "MCP header validation failed"));
				}
				if (!meta.contains(clientKey) || !validClient(meta.at(clientKey)) || !meta.contains(capabilitiesKey)
					|| !meta.at(capabilitiesKey).is_object()) {
					return send(failure(id, -32602, "Missing client metadata"));
				}
			}
			else if (method != "initialize" && version != legacy) {
				return send(failure(id, -32020, "Missing MCP protocol version"));
			}
			if (id.is_null()) {
				if (!method.starts_with("notifications/")) {
					return send(failure(nullptr, -32600, "Expected a request id"));
				}
				if (!direct && method == "notifications/cancelled" && params.contains("requestId")) {
					cancel(params.at("requestId"));
				}
				return send({ 202 });
			}
			Json info
				= { { "serverInfo", { { "name", "ikigai-editor" }, { "version", "1.0.0" } } }, { "capabilities", { { "tools", Json::object() } } } };
			if (!direct && method == "initialize") {
				if (!params.contains("protocolVersion") || !params.at("protocolVersion").is_string() || !params.contains("clientInfo")
					|| !validClient(params.at("clientInfo")) || !params.contains("capabilities") || !params.at("capabilities").is_object()) {
					return send(failure(id, -32602, "Invalid initialize parameters"));
				}
				info["protocolVersion"] = legacy;
				return send(success(id, std::move(info)));
			}
			if (direct && method == "server/discover") {
				info["supportedVersions"] = versions;
				return send(success(id, std::move(info)));
			}
			if (method == "ping") {
				return send(success(id, Json::object()));
			}
			if (method == "tools/list") {
				Json entries = Json::array();
				for (const auto& spec : MCP::tools()) {
					if (mDispatcher->allows(spec.feature)) {
						entries.push_back(spec.definition);
					}
				}
				return send(success(id, { { "tools", std::move(entries) } }));
			}
			if (method == "tools/call") {
				return call(id, direct, params, reply);
			}
			if (!direct && method == "resources/list") {
				return send(success(id, { { "resources", Json::array() } }));
			}
			if (!direct && method == "resources/templates/list") {
				return send(success(id, { { "resourceTemplates", Json::array() } }));
			}
			send(failure(id, -32601, "Method not found", direct ? 404 : 200));
		}
	};
}
NETWORK::LocalHttpServer::Handler mcpHandler(std::shared_ptr<EditorDispatcher> dispatcher) {
	return [protocol = std::make_shared<Protocol>(std::move(dispatcher))](NETWORK::LocalHttpRequest request, NETWORK::LocalHttpServer::Reply reply) {
		try {
			protocol->handle(std::move(request), reply);
		} catch (const std::exception&) {
			reply([] { return failure(nullptr, -32603, "Internal error", 500); });
		}
	};
}
}
