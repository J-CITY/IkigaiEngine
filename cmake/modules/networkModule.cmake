# Explicit source manifest for networkModule.
# Add new production files here; generated reflection files are owned by Codegen.cmake.
set(IKIGAI_LOCAL_HTTP_SOURCES
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/localHttpServer.h"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/localHttpServer.cpp"
)
set(IKIGAI_MANIFEST_networkModule
    ${IKIGAI_LOCAL_HTTP_SOURCES}
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/downloadManager.cpp"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/downloadManager.h"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/httpClient.cpp"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/httpClient.h"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/httpClientBeast.cpp"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/httpClientWeb.cpp"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/httpUrl.h"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/networkAsioInternal.h"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/networkRuntime.cpp"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/networkRuntime.h"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/replication.h"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/replicationChannel.cpp"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/replicationClient.cpp"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/replicationProtocol.cpp"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/replicationProtocol.h"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/replicationServer.cpp"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/webSocket.cpp"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/webSocket.h"
    "${IKIGAI_SOURCE_ROOT}/engine/networkModule/webSocketWeb.cpp"
)
