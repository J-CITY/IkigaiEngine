#pragma once
#include "networkModule/localHttpServer.h"

namespace IKIGAI::EDITOR {
class EditorDispatcher;
std::unique_ptr<NETWORK::LocalHttpServer> startEditorMcp(NETWORK::NetworkRuntime& network, std::shared_ptr<EditorDispatcher> dispatcher);
}
