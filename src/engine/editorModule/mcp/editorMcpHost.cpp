#include "editorMcpHost.h"
#include "../api/editorDispatcher.h"
#include "mcpProtocol.h"
#include "toolCatalog.h"
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include <algorithm>

#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace IKIGAI::EDITOR {
namespace {
	struct EditorMcpSettings {
		bool enabled = false;
		std::vector<std::string> permissions {};
		int port = 8765;
		std::string access = "readOnly";
		std::string tokenEnv = "IKIGAI_EDITOR_MCP_TOKEN";

		template <class Context> static void serde(Context& context, EditorMcpSettings& value) {
			using Self = EditorMcpSettings;
			serde::serde_struct(context, value)
				.field(&Self::enabled, "enabled")
				.field(&Self::port, "port")
				.field(&Self::access, "access")
				.field(&Self::permissions, "permissions", serde::attribute::default_ { std::vector<std::string> {} })
				.field(&Self::tokenEnv, "tokenEnv");
		}
	};
}
std::unique_ptr<NETWORK::LocalHttpServer> startEditorMcp(
	NETWORK::NetworkRuntime& network, const EditorApi& api, std::shared_ptr<EditorDispatcher>& dispatcher) {
	const auto* path = std::getenv("IKIGAI_EDITOR_MCP_CONFIG");
	if (!path || !*path) {
		return {};
	}
	EditorMcpSettings settings;
	Features features;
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
		for (const auto& name : settings.permissions) {
			auto catalog = MCP::tools();
			auto spec = std::ranges::find_if(catalog, [&](const auto& tool) { return tool.definition.at("name") == name; });
			if (spec == catalog.end() || spec->feature == Feature::Read || spec->feature == Feature::Edit || name == "capture_get_result"
				|| (spec->feature < Feature::Logs && settings.access != "editScene") || !features.insert(spec->feature).second) {
				throw std::runtime_error("Invalid MCP permission");
			}
		}
		if (settings.access != "readOnly" && settings.access != "editScene") {
			LOG_WARNING << "MCP disabled. Unknown access profile.";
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
		auto endpoint = std::make_shared<EditorDispatcher>(
			api.instanceId(), settings.access == "editScene" ? EditorAccess::EditScene : EditorAccess::ReadOnly, features);
		auto server
			= std::make_unique<NETWORK::LocalHttpServer>(network, static_cast<std::uint16_t>(settings.port), "/mcp", token, mcpHandler(endpoint));
		if (features.contains(Feature::Logs)) {
			api.enableLogTail(token);
		}
		dispatcher = std::move(endpoint);
		LOG_INFO << "Editor MCP (" << settings.access << ") listening on 127.0.0.1:" << settings.port << "/mcp";
		return server;
	} catch (const std::exception&) {
		LOG_WARNING << "MCP disabled. Cannot start listener on 127.0.0.1:" << settings.port;
		return {};
	}
}
}
