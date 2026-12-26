#pragma once

#include "profilerReport.h"

#include <cstddef>

#ifndef USE_PROFILER
#define USE_PROFILER 1
#endif

namespace IKIGAI::PROFILER {
struct ProfilerSpy;

// Restore the submitting frame for all zones inside a task. Zero suppresses recording.
class ProfilerTaskScope final {
public:
#if USE_PROFILER
	explicit ProfilerTaskScope(uint64_t frameId);
	~ProfilerTaskScope();
#else
	explicit ProfilerTaskScope(uint64_t) { }
#endif
	ProfilerTaskScope(const ProfilerTaskScope&) = delete;
	ProfilerTaskScope& operator=(const ProfilerTaskScope&) = delete;

private:
#if USE_PROFILER
	uint64_t mPreviousFrame = 0;
	bool mHadContext = false;
#endif
};

class Profiler final {
public:
	Profiler() = default;
#if USE_PROFILER
	ProfilerReport GenerateReport();
	void ClearHistory();
	void Update(float p_deltaTime);
	void UpdateEnd();

	// Use strictly increasing, nonzero IDs. Recording changes take effect here.
	static void BeginFrame(uint64_t frameId);
	static void EndFrame() noexcept;
	static uint64_t CurrentFrameId();
	static bool IsRecording();
	static bool IsEnabled();
	static void ToggleEnable();
	static void Enable();
	static void Disable();

	static void Save(ProfilerSpy& p_spy);
	static void IncreaseLevel();
	static void DecreaseLevel();

	static std::vector<ProfilerReport> getReportHistory();
	static ProfilerReport getReportAt(std::size_t index);
	static ProfilerReport getCompletedFrame(uint64_t id);
	static std::vector<float> getReportHistoryDurations();
#else
	ProfilerReport GenerateReport() {
		return {};
	}
	void ClearHistory() { }
	void Update(float) { }
	void UpdateEnd() { }
	static void BeginFrame(uint64_t) { }
	static void EndFrame() noexcept { }
	static uint64_t CurrentFrameId() {
		return 0;
	}
	static bool IsRecording() {
		return false;
	}
	static bool IsEnabled() {
		return false;
	}
	static void ToggleEnable() { }
	static void Enable() { }
	static void Disable() { }
	static void Save(ProfilerSpy&) { }
	static void IncreaseLevel() { }
	static void DecreaseLevel() { }
	static std::vector<ProfilerReport> getReportHistory() {
		return {};
	}
	static ProfilerReport getCompletedFrame(uint64_t) {
		return {};
	}
	static ProfilerReport getReportAt(std::size_t) {
		return {};
	}
	static std::vector<float> getReportHistoryDurations() {
		return {};
	}
#endif

private:
#if USE_PROFILER
	friend struct ProfilerSpy;
	static void BeginZone(ProfilerSpy& spy, uint64_t frameId, ZoneKind kind);
#endif
};
}
