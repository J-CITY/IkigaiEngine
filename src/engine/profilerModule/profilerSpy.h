#pragma once

#include "profiler.h"

#include <chrono>
#include <string_view>

#if USE_PROFILER
#define PROFILER_EVENT() IKIGAI::PROFILER::ProfilerSpy profilerSpyScope(__FUNCTION__)
#else
#define PROFILER_EVENT() ((void)0)
#endif

namespace IKIGAI::PROFILER {
struct ProfilerSpy {
#if USE_PROFILER
	ProfilerSpy(std::string_view name, ZoneKind kind = ZoneKind::Work);
	ProfilerSpy(std::string_view name, uint64_t frameId, ZoneKind kind = ZoneKind::Work);
	~ProfilerSpy();
#else
	ProfilerSpy(std::string_view, ZoneKind = ZoneKind::Work) { }
	ProfilerSpy(std::string_view, uint64_t, ZoneKind = ZoneKind::Work) { }
#endif
	ProfilerSpy(const ProfilerSpy&) = delete;
	ProfilerSpy& operator=(const ProfilerSpy&) = delete;

	const std::string mName {};
	const unsigned mThreadId = 0;
	const std::chrono::steady_clock::time_point mStart {};
	std::chrono::steady_clock::time_point mEnd {};

private:
#if USE_PROFILER
	friend class Profiler;
	uint64_t mFrameId = 0;
	std::thread::id mOwner {};
	std::size_t mIndex = 0;
#endif
};
}
