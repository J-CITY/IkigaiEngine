#pragma once

#if defined(USE_EDITOR) && USE_IKIGAI_SCRIPT
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace IKIGAI::SCRIPTING::VISUAL_DEBUG {
struct WatchValue {
	std::string name;
	std::string value;
};

struct Snapshot {
	int lastNodeId = 0;
	std::string callback;
	std::string diagnostic;
	std::vector<WatchValue> watches;
	bool breakpointHit = false;
	std::uint64_t runtimeId = 0;
};

bool hasBreakpoint(std::string_view scriptPath, int nodeId);
void setBreakpoint(std::string_view scriptPath, int nodeId, bool enabled);
Snapshot readSnapshot(std::string_view scriptPath);

// Activate before loading the play world. A pending pause is handled at a frame boundary.
void setSessionActive(bool active);
bool consumePauseRequest();
std::string breakpointScript();
void resume();

namespace DETAIL {
	std::uint64_t activeSession() noexcept;
	bool claimBreakpoint(std::uint64_t session, std::string_view path, std::uint64_t runtimeId, int nodeId);
	void publish(std::uint64_t session, std::string_view path, Snapshot snapshot);
}
}
#endif
