#include "editorMcpHost.h"
#include "mcpProtocol.h"
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/serialization/typedDescriptor.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace IKIGAI::EDITOR {
namespace {
	struct EditorMcpSettings {
		bool enabled = false;
		int port = 8765;
		std::string access = "readOnly";
		std::string tokenEnv = "IKIGAI_EDITOR_MCP_TOKEN";

		template <class Context> static void serde(Context& context, EditorMcpSettings& value) {
			using Self = EditorMcpSettings;
			serde::serde_struct(context, value)
				.field(&Self::enabled, "enabled")
				.field(&Self::port, "port")
				.field(&Self::access, "access")
				.field(&Self::tokenEnv, "tokenEnv");
		}
	};
}
std::unique_ptr<NETWORK::LocalHttpServer> startEditorMcp(NETWORK::NetworkRuntime& network, std::shared_ptr<EditorDispatcher> dispatcher) {
	const auto* path = std::getenv("IKIGAI_EDITOR_MCP_CONFIG");
	if (!path || !*path) {
		return {};
	}
	EditorMcpSettings settings;
	try {
		std::ifstream file(std::filesystem::path(path), std::ios::binary);
		if (!file || std::filesystem::file_size(path) > 8192) {
			throw std::runtime_error("Invalid MCP settings file");
		}
		const auto document = nlohmann::json::parse(file);
		settings = DATA::readDescriptor<EditorMcpSettings>(document);
		if (!settings.enabled) {
			return {};
		}
		if (settings.port < 1 || settings.port > 65535 || !document.at("port").is_number_integer() || document.at("port") != settings.port
			|| settings.tokenEnv.empty() || settings.tokenEnv.size() > 128
			|| settings.tokenEnv.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") != std::string::npos) {
			throw std::runtime_error("Invalid port or token variable");
		}
		if (settings.access != "readOnly") {
			LOG_WARNING << "MCP disabled. Only the readOnly profile is supported.";
			return {};
		}
	} catch (const std::exception&) {
		LOG_WARNING << "MCP disabled. Check IKIGAI_EDITOR_MCP_CONFIG and the settings file.";
		return {};
	}
	const auto* token = std::getenv(settings.tokenEnv.c_str());
	if (!token || !*token || std::string_view(token).size() > 1024 || std::string_view(token).find_first_of(" \t\r\n") != std::string_view::npos) {
		LOG_WARNING << "MCP disabled. Set a valid bearer token in the configured environment variable.";
		return {};
	}
	try {
		auto server = std::make_unique<NETWORK::LocalHttpServer>(
			network, static_cast<std::uint16_t>(settings.port), "/mcp", token, mcpHandler(std::move(dispatcher)));
		LOG_INFO << "Read-only editor MCP listening on 127.0.0.1:" << settings.port << "/mcp";
		return server;
	} catch (const std::exception&) {
		LOG_WARNING << "MCP disabled. Cannot start listener on 127.0.0.1:" << settings.port;
		return {};
	}
}
}
