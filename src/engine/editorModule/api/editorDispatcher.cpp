#include "editorDispatcher.h"
#include <algorithm>

namespace IKIGAI::EDITOR {
namespace {
	const std::string& operationId(const EditorMutation& mutation) {
		return std::visit([](const auto& request) -> const std::string& { return request.operationId; }, mutation);
	}
	EditorResult operationState(const std::string& id, EditStatus status) {
		return UTILS::Ok(EditorReply { {}, 0, false, EditReceipt { status, id } });
	}
}
EditorDispatcher::EditorDispatcher(std::string instanceId, EditorAccess access, Features features)
	: mInstanceId(std::move(instanceId))
	, mAccess(access)
	, mOwner(std::make_shared<EditorPrincipal>(EditorPrincipal { std::move(features) })) { }
bool EditorDispatcher::allows(Feature feature) const {
	if (feature == Feature::Read) {
		return true;
	}
	if (feature == Feature::Edit) {
		return mAccess == EditorAccess::EditScene;
	}
	return (feature >= Feature::Logs || mAccess == EditorAccess::EditScene) && mOwner->enabled.contains(feature);
}
EditorAccess EditorDispatcher::access() const noexcept {
	return mAccess;
}

bool EditorDispatcher::Ticket::cancel() {
	auto expected = Phase::Waiting;
	return phase.compare_exchange_strong(expected, Phase::Cancelled);
}

// One dispatcher per authenticated endpoint. Never inspect the world on the I/O thread.
std::optional<EditorResult> EditorDispatcher::lookup(const std::string& id, const EditorMutation* edit) {
	const auto cutoff = Clock::now() - std::chrono::minutes(10);
	mOperations.remove_if([&](const Operation& entry) { return entry.result && entry.finished <= cutoff; });
	for (const auto& entry : mOperations) {
		if (operationId(entry.request) != id) {
			continue;
		}
		if (edit && entry.request != *edit) {
			return EditorResult(UTILS::Err(EditorError::OperationIdReused));
		}
		if (!entry.result) {
			return operationState(id, EditStatus::Pending);
		}
		if (!edit || entry.result->isErr()) {
			return entry.result;
		}
		auto reply = entry.result->unwrap();
		std::get<EditReceipt>(reply.snapshot).replayed = true;
		return EditorResult(UTILS::Ok(std::move(reply)));
	}
	if (!edit) {
		return operationState(id, EditStatus::Unknown);
	}
	return {};
}

EditorDispatcher::Handle EditorDispatcher::submit(EditorQuery query, Completion completion) {
	auto ticket = std::make_shared<Ticket>();
	std::optional<EditorResult> immediate;
	{
		std::lock_guard lock(mMutex);
		const auto* edit = std::get_if<EditorMutation>(&query);
		const auto* status = std::get_if<GetOperation>(&query);
		if (mClosed) {
			immediate.emplace(UTILS::Err(EditorError::ShuttingDown));
		}
		else if ((edit || status) && mAccess != EditorAccess::EditScene) {
			immediate.emplace(UTILS::Err(EditorError::Forbidden));
		}
		else if (const auto* diag = std::get_if<Diagnostic>(&query); diag && !allows(diag->feature)) {
			immediate.emplace(UTILS::Err(EditorError::Forbidden));
		}
		else if (edit && std::holds_alternative<SceneEdit>(*edit) && !allows(std::get<SceneEdit>(*edit).action)) {
			immediate.emplace(UTILS::Err(EditorError::Forbidden));
		}
		else if (status) {
			immediate
				= status->instanceId == mInstanceId ? lookup(status->operationId, nullptr) : operationState(status->operationId, EditStatus::Unknown);
		}
		else if (edit) {
			if (!std::visit([&](const auto& request) { return request.instanceId == mInstanceId; }, *edit)) {
				immediate.emplace(UTILS::Err(EditorError::SceneChanged));
			}
			else {
				immediate = lookup(operationId(*edit), edit);
			}
		}
		if (!immediate) {
			if (mPending.size() >= 32) {
				immediate.emplace(UTILS::Err(EditorError::QueueFull));
			}
			else {
				auto* entry = edit ? &mOperations.emplace_back(Operation { *edit }) : nullptr;
				try {
					mPending.push_back({ std::move(query), std::move(completion), ticket, Clock::now() + std::chrono::seconds(3), entry });
				} catch (...) {
					if (entry) {
						mOperations.pop_back();
					}
					throw;
				}
				return ticket;
			}
		}
		ticket->phase = Ticket::Phase::Running;
	}
	completion(std::move(*immediate));
	return ticket;
}

void EditorDispatcher::complete(Pending& request, EditorResult result) {
	try {
		if (auto* entry = request.operation) {
			std::lock_guard lock(mMutex);
			entry->result.emplace(std::move(result));
			entry->finished = Clock::now();
			// Evict only finished operations. Queued and running entries have stable addresses.
			if (mOperations.size() > 256) {
				auto oldest = mOperations.end();
				std::size_t count = 0;
				for (auto it = mOperations.begin(); it != mOperations.end(); ++it) {
					if (!it->result) {
						continue;
					}
					++count;
					if (&*it == entry) {
						continue;
					}
					if (oldest == mOperations.end() || it->finished < oldest->finished) {
						oldest = it;
					}
				}
				if (count > 256) {
					mOperations.erase(oldest);
				}
			}
			result = *entry->result;
		}
		request.completion(std::move(result));
	} catch (...) {
		// The journal owns the outcome even if the client has disconnected.
	}
}

void EditorDispatcher::pump(EditorApi& api, const EditorFrameState& frame) {
	const auto until = Clock::now() + std::chrono::milliseconds(1);
	const auto barrier = mAccess == EditorAccess::EditScene ? api.writeBarrier(frame) : std::nullopt;
	std::size_t count = 0;
	{
		std::lock_guard lock(mMutex);
		count = std::min<std::size_t>(8, mPending.size());
		// A request seen during a gesture must not silently run when that gesture ends.
		if (barrier) {
			for (auto& pending : mPending) {
				if (pending.operation && !pending.rejected) {
					pending.rejected = barrier;
				}
			}
		}
	}
	while (count-- && Clock::now() < until) {
		Pending request;
		{
			std::lock_guard lock(mMutex);
			if (mPending.empty()) {
				return;
			}
			request = std::move(mPending.front());
			mPending.pop_front();
			auto expected = Ticket::Phase::Waiting;
			if (!request.ticket->phase.compare_exchange_strong(expected, Ticket::Phase::Running)) {
				request.rejected = EditorError::Cancelled;
			}
			else if (Clock::now() >= request.deadline) {
				request.rejected = EditorError::Timeout;
			}
		}
		const auto run = [&]() -> EditorResult {
			if (request.rejected) {
				return UTILS::Err(*request.rejected);
			}
			try {
				return api.query(request.query, frame, mAccess, mOwner);
			} catch (...) {
				return UTILS::Err(EditorError::Internal);
			}
		};
		complete(request, run());
		// The next request needs a fresh revision and saved position.
		if (request.operation) {
			break;
		}
	}
}

void EditorDispatcher::shutdown() noexcept {
	std::deque<Pending> remaining;
	{
		std::lock_guard lock(mMutex);
		mClosed = true;
		remaining.swap(mPending);
	}
	for (auto& request : remaining) {
		auto expected = Ticket::Phase::Waiting;
		const bool stopped = request.ticket->phase.compare_exchange_strong(expected, Ticket::Phase::Cancelled);
		complete(request, UTILS::Err(stopped ? EditorError::ShuttingDown : EditorError::Cancelled));
	}
}
}
