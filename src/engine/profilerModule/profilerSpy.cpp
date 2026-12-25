#include "profilerSpy.h"

#if USE_PROFILER
#include <functional>

using namespace IKIGAI::PROFILER;

ProfilerSpy::ProfilerSpy(std::string_view name, ZoneKind kind)
	: ProfilerSpy(name, Profiler::CurrentFrameId(), kind) { }

ProfilerSpy::ProfilerSpy(std::string_view name, uint64_t frameId, ZoneKind kind)
	: mName(frameId ? name : std::string_view {})
	, mThreadId(frameId ? static_cast<unsigned>(std::hash<std::thread::id> {}(std::this_thread::get_id())) : 0)
	, mStart(frameId ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point {}) {
	if (frameId) {
		Profiler::BeginZone(*this, frameId, kind);
	}
}

ProfilerSpy::~ProfilerSpy() {
	if (mFrameId) {
		mEnd = std::chrono::steady_clock::now();
		Profiler::Save(*this);
	}
}
#endif
