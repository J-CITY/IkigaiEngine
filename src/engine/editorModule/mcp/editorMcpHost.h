#pragma once
#include "networkModule/localHttpServer.h"

namespace IKIGAI::EDITOR {
class EditorDispatcher;
class EditorApi;
std::unique_ptr<NETWORK::LocalHttpServer> startEditorMcp(
	NETWORK::NetworkRuntime& network, const EditorApi& api, std::shared_ptr<EditorDispatcher>& dispatcher);
}
