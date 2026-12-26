#include "editorMcpHost.h"
#include "../api/editorDispatcher.h"
#include "mcpProtocol.h"
#include "toolCatalog.h"
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#ifdef _WIN32
#include <windows.h>

#include <bcrypt.h>
#endif

namespace IKIGAI::EDITOR {
namespace {
	// Keep Extended explicit. New tools must not silently grant new permissions.
	const Features extendedFeatures { Feature::Transform, Feature::Create, Feature::Add, Feature::Remove, Feature::Delete, Feature::Logs,
		Feature::Passes, Feature::Profiler, Feature::Capture };

	EditorMcpHost::Profile identifyProfile(EditorAccess access, const Features& features) {
		using Profile = EditorMcpHost::Profile;
		if (features.empty()) {
			return access == EditorAccess::EditScene ? Profile::EditScene : Profile::ReadOnly;
		}
		return access == EditorAccess::EditScene && features == extendedFeatures ? Profile::Extended : Profile::Custom;
	}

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

	std::string sessionToken() {
		std::array<unsigned char, 32> bytes {};
#ifdef _WIN32
		if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
#else
		std::ifstream random("/dev/urandom", std::ios::binary);
		if (!random.read(reinterpret_cast<char*>(bytes.data()), bytes.size())) {
#endif
			throw std::runtime_error("Cannot generate an MCP session token");
		}
		constexpr char hex[] = "0123456789abcdef";
		std::string token;
		token.reserve(bytes.size() * 2);
		for (const auto byte : bytes) {
			token += hex[byte >> 4];
			token += hex[byte & 15];
		}
		return token;
	}
}

EditorMcpHost::EditorMcpHost(NETWORK::NetworkRuntime& network, SCENE_SYSTEM::SceneManager& scenes, CommandHistory& history)
	: mNetwork(network)
	, mScenes(scenes)
	, mHistory(history) {
	const auto* path = std::getenv("IKIGAI_EDITOR_MCP_CONFIG");
	if (path && *path) {
		mConfigPath = path;
		start();
	}
}

EditorMcpHost::~EditorMcpHost() {
	stop();
}

EditorMcpHost::Profile EditorMcpHost::profile() const {
	return mProfile;
}

bool EditorMcpHost::configured() const {
	return !mConfigPath.empty();
}

void EditorMcpHost::selectProfile(Profile profile) {
	if (mServer || configured() || profile == Profile::Custom) {
		return;
	}
	mProfile = profile;
	mStatus.error.clear();
}

bool EditorMcpHost::running() const {
	return mApi != nullptr;
}

bool EditorMcpHost::stopping() const {
	return mServer && !running();
}

const EditorMcpHost::Status& EditorMcpHost::status() const {
	return mStatus;
}

void EditorMcpHost::fail(std::string message) {
	mStatus = {};
	mStatus.error = std::move(message);
	LOG_WARNING << "Editor MCP: " << mStatus.error;
}

void EditorMcpHost::start() {
	if (mServer) {
		return;
	}
	EditorMcpSettings settings;
	Features features;
	if (configured()) {
		try {
			std::ifstream file(std::filesystem::path(mConfigPath), std::ios::binary);
			if (!file || std::filesystem::file_size(mConfigPath) > 8192) {
				throw std::runtime_error("Invalid MCP settings file");
			}
			const auto document = nlohmann::json::parse(file);
			settings = DATA::readDescriptor<EditorMcpSettings>(document);
			if (!settings.enabled) {
				return fail("MCP is disabled in the settings file.");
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
				return fail("Unknown MCP access profile.");
			}
		} catch (const std::exception&) {
			return fail("Check IKIGAI_EDITOR_MCP_CONFIG and the MCP settings file.");
		}
	}
	else if (mProfile == Profile::EditScene || mProfile == Profile::Extended) {
		settings.access = "editScene";
		if (mProfile == Profile::Extended) {
			features = extendedFeatures;
		}
	}

	Status status;
	status.url = "http://127.0.0.1:" + std::to_string(settings.port) + "/mcp";
	status.access = settings.access;
	const char* token = std::getenv(settings.tokenEnv.c_str());
	if (!configured() && (!token || !*token)) {
		try {
			status.sessionToken = sessionToken();
		} catch (const std::exception&) {
			return fail("Cannot generate an MCP session token.");
		}
		token = status.sessionToken.c_str();
	}
	else {
		if (!token || !*token || std::string_view(token).size() > 1024
			|| std::string_view(token).find_first_of(" \t\r\n") != std::string_view::npos) {
			return fail("Set a valid bearer token in " + settings.tokenEnv + " before launching the editor.");
		}
		status.tokenEnv = settings.tokenEnv;
	}
	try {
		// References, history ownership, log subscriptions and pending commands belong to this listener only.
		auto api = std::make_unique<EditorApi>(mScenes, &mHistory);
		const auto access = settings.access == "editScene" ? EditorAccess::EditScene : EditorAccess::ReadOnly;
		auto endpoint = std::make_shared<EditorDispatcher>(api->instanceId(), access, features);
		status.toolCount = std::ranges::count_if(MCP::tools(), [&](const auto& tool) { return endpoint->allows(tool.feature); });
		if (features.contains(Feature::Logs)) {
			api->enableLogTail(token);
		}
		mServer
			= std::make_unique<NETWORK::LocalHttpServer>(mNetwork, static_cast<std::uint16_t>(settings.port), "/mcp", token, mcpHandler(endpoint));
		mDispatcher = std::move(endpoint);
		mApi = std::move(api);
		mProfile = identifyProfile(access, features);
	} catch (const std::exception&) {
		return fail("Cannot start " + status.url + ". Check whether the port is in use.");
	}
	mStatus = std::move(status);
	LOG_INFO << "Editor MCP (" << mStatus.access << ") listening on " << mStatus.url;
}

void EditorMcpHost::stop() noexcept {
	if (!running()) {
		return;
	}
	mDispatcher->shutdown();
	mServer->requestStop();
	mDispatcher.reset();
	mApi.reset();
	mStatus = {};
}

void EditorMcpHost::beginFrame() {
	// Listener cancellation runs on the network thread. Do not block the frame or rebind the port until it finishes.
	if (mServer && mServer->finished()) {
		if (running()) {
			stop();
			fail("The MCP listener stopped unexpectedly.");
		}
		mServer.reset();
	}
	if (mApi) {
		mApi->beginFrame();
	}
}

void EditorMcpHost::pump(const EditorFrameState& frame) {
	if (mDispatcher) {
		mDispatcher->pump(*mApi, frame);
	}
}
}
