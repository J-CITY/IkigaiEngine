#pragma once
#include "../api/editorApi.h"
#include "networkModule/localHttpServer.h"

namespace IKIGAI::EDITOR {
class EditorDispatcher;

class EditorMcpHost {
public:
	struct Status {
		std::string url {};
		std::string access {};
		std::string tokenEnv {};
		std::string sessionToken {};
		std::string error {};
	};

	EditorMcpHost(NETWORK::NetworkRuntime& network, SCENE_SYSTEM::SceneManager& scenes, CommandHistory& history);
	~EditorMcpHost();
	void start();
	void stop() noexcept;
	void beginFrame();
	void pump(const EditorFrameState& frame);
	[[nodiscard]] bool running() const;
	[[nodiscard]] bool stopping() const;
	[[nodiscard]] const Status& status() const;

private:
	NETWORK::NetworkRuntime& mNetwork;
	SCENE_SYSTEM::SceneManager& mScenes;
	CommandHistory& mHistory;
	std::unique_ptr<EditorApi> mApi {};
	std::shared_ptr<EditorDispatcher> mDispatcher {};
	std::unique_ptr<NETWORK::LocalHttpServer> mServer {};
	Status mStatus {};
	void fail(std::string message);
};
}
