#pragma once
#include "editorApi.h"
#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <list>
#include <mutex>

namespace IKIGAI::EDITOR {
class EditorDispatcher {
public:
	using Completion = std::function<void(EditorResult)>;
	using Clock = std::chrono::steady_clock;
	explicit EditorDispatcher(std::string instanceId = {}, EditorAccess access = EditorAccess::ReadOnly, Features features = {});
	bool allows(Feature feature) const;
	EditorAccess access() const noexcept;
	struct Ticket {
		enum class Phase { Waiting, Running, Cancelled };
		std::atomic<Phase> phase { Phase::Waiting };
		bool cancel();
	};
	using Handle = std::shared_ptr<Ticket>;
	Handle submit(EditorQuery query, Completion completion);
	void pump(EditorApi& api, const EditorFrameState& frame);
	void shutdown() noexcept;

private:
	struct Operation {
		EditorMutation request;
		std::optional<EditorResult> result {};
		Clock::time_point finished {};
	};
	struct Pending {
		EditorQuery query;
		Completion completion;
		Handle ticket;
		Clock::time_point deadline;
		Operation* operation = nullptr;
		std::optional<EditorError> rejected {};
	};
	const std::string mInstanceId;
	const EditorAccess mAccess;
	const EditorOwner mOwner;
	std::list<Operation> mOperations {};
	void complete(Pending& request, EditorResult result);
	std::optional<EditorResult> lookup(const std::string& id, const EditorMutation* edit);
	std::mutex mMutex;
	std::deque<Pending> mPending;
	bool mClosed = false;
};
}
