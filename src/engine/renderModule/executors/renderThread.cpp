#include "renderThread.h"
#include "coroutineModule/awaitables.h"
#include "profilerModule/profilerSpy.h"
#include "traceModule/trace.h"
#include <chrono>
#include <new>
#include <optional>
#include <stdexcept>

namespace IKIGAI::RENDER {
#ifdef METAL_BACKEND
void RunMetalRenderJob(const std::function<void()>& work);
#endif
COROUTINE::Task<void> AwaitRender(RenderTicket ticket) {
	while (ticket.valid() && ticket.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
		co_await COROUTINE::NextFrame();
	}
	if (ticket.valid()) {
		ticket.get();
	}
}

RenderThread::RenderThread(size_t capacity, Role role)
	: mCapacity(capacity ? capacity : throw std::invalid_argument("Render thread capacity must be positive"))
	, mThread([this, role] {
		PROFILER::TRACE::setThreadName(role == Role::REPLAY ? "Render Replay" : "GPU Completion Wait");
		run(role);
	}) { }

RenderThread::~RenderThread() {
	{
		std::lock_guard lock(mMutex);
		mStopping = true;
	}
	mWake.notify_one();
	mThread.join();
}

RenderTicket RenderThread::post(std::function<void()> work) {
	mProducer.requireCurrentThread();
	std::lock_guard lock(mMutex);
	if (mOutstanding == mCapacity || mStopping) {
		throw std::logic_error("Render thread slot is unavailable");
	}
	Job job { std::move(work), {}, PROFILER::Profiler::CurrentFrameId() };
	auto ticket = job.Completion.get_future().share();
	mJobs.push_back(std::move(job));
	++mOutstanding;
	mWake.notify_one();
	return ticket;
}

void RenderThread::run(Role role) {
	for (;;) {
		Job job;
		{
			std::unique_lock lock(mMutex);
			mWake.wait(lock, [this] { return !mJobs.empty() || mStopping; });
			if (mJobs.empty()) {
				return;
			}
			job = std::move(mJobs.front());
			mJobs.pop_front();
		}
		std::exception_ptr failure;
		try {
			PROFILER::ProfilerTaskScope taskScope(job.CpuFrameId);
			const bool waiting = role == Role::GPU_COMPLETION;
			std::optional<PROFILER::ProfilerSpy> zone;
			try {
				zone.emplace(
					waiting ? "Wait for Present GPU Completion" : "Render Replay", waiting ? PROFILER::ZoneKind::Wait : PROFILER::ZoneKind::Work);
			} catch (const std::bad_alloc&) {
				// The render job must still run if its profiling name could not be allocated.
			}
#ifdef METAL_BACKEND
			RunMetalRenderJob(job.Work);
#else
			job.Work();
#endif
		} catch (...) {
			failure = std::current_exception();
		}
		job.Work = {};
		std::lock_guard lock(mMutex);
		--mOutstanding;
		if (failure) {
			job.Completion.set_exception(failure);
		}
		else {
			job.Completion.set_value();
		}
	}
}
}
