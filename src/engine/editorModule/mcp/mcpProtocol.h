#pragma once
#include "networkModule/localHttpServer.h"
namespace IKIGAI::EDITOR {
class EditorDispatcher;
NETWORK::LocalHttpServer::Handler mcpHandler(std::shared_ptr<EditorDispatcher> dispatcher);
}
