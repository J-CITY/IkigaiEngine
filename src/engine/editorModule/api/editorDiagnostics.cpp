#include "editorDiagnostics.h"
#include "captureModule/screenshot.h"
#include "profilerModule/profiler.h"
#include "renderModule/gameRenderer.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/scene.h"
#include "utilsModule/log/logger.h"
#include <algorithm>
#include <cctype>
#include <deque>
#include <mutex>
namespace IKIGAI::EDITOR {
namespace {
	namespace Log = UTILS::LOGG;
	using Clock = std::chrono::steady_clock;
	std::string bounded(std::string_view value, std::size_t limit) {
		if (value.size() > limit) {
			while (limit && (static_cast<unsigned char>(value[limit]) & 0xc0) == 0x80) {
				--limit;
			}
			value = value.substr(0, limit);
		}
		return std::string(value);
	}
	bool sensitive(std::string_view value, std::string_view secret) {
		if (!secret.empty() && value.find(secret) != value.npos) {
			return true;
		}
		auto lower = bounded(value, 1024);
		for (auto& c : lower) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		for (auto word : { "bearer", "password", "secret", "authorization", "token", "cookie", "api_key", "api-key", "apikey", "private key", ":\\",
			 ":/", "/home/", "/users/" }) {
			if (lower.find(word) != lower.npos) {
				return true;
			}
		}
		return false;
	}
	RENDER::GameRenderer* renderer() {
		if (!RESOURCES::ServiceManager::Check<RENDER::GameRendererInterface>()) {
			return nullptr;
		}
		return dynamic_cast<RENDER::GameRenderer*>(&RESOURCES::ServiceManager::Get<RENDER::GameRendererInterface>());
	}
	void gpuInfo(DiagnosticSnapshot& result, RENDER::GameRenderer& game) {
		const auto profile = game.gpuProfile();
		result.pendingSamples = profile.PendingSamples;
		result.gpuStatus = !profile.Supported ? "unsupported"
			: !profile.Enabled				  ? "disabled"
			: profile.PendingSamples		  ? "pending"
			: profile.Stages.empty()		  ? "unavailable"
											  : "aggregate";
		if (!profile.Supported || !profile.Enabled) {
			return;
		}
		for (const auto& stage : profile.Stages) {
			if (result.gpuAverages.size() == 64) {
				result.truncated = true;
				break;
			}
			if (stage.Samples) {
				result.gpuAverages.push_back({ bounded(stage.Name, 128), stage.MeanMilliseconds, stage.Samples });
			}
		}
	}
}
class EditorDiagnostics::LogRing final : public Log::Output {
	mutable std::mutex mMutex;
	mutable std::deque<LogLine> mLines {};
	mutable std::uint64_t mSequence = 0;
	const std::string mSecret;
	const std::string mName = "Editor diagnostics";

public:
	explicit LogRing(std::string secret)
		: mSecret(std::move(secret)) { }
	const std::string& name() const override {
		return mName;
	}
	void output(const Log::Channel::Ptr& channel, const Log::Log& log) const override {
		try {
			auto message = log.getStream().view();
			auto& name = channel->getName();
			LogLine line { 0, static_cast<int>(log.getLevel()), sensitive(name, mSecret) ? "[redacted]" : bounded(name, 64),
				sensitive(message, mSecret) ? "[redacted]" : bounded(message, 512), message.size() > 512 || name.size() > 64 };
			std::lock_guard lock(mMutex);
			line.sequence = ++mSequence;
			if (mLines.size() == 256) {
				mLines.pop_front();
			}
			mLines.push_back(std::move(line));
		} catch (...) { }
	}
	void read(const Diagnostic& query, DiagnosticSnapshot& out) const {
		std::lock_guard lock(mMutex);
		out.status = "ready";
		out.next = std::min(query.after, mSequence);
		out.lost = query.after > mSequence || (!mLines.empty() && query.after < mLines.front().sequence - 1);
		for (const auto& line : mLines) {
			if (line.sequence <= query.after) {
				continue;
			}
			if (line.level >= query.minLevel && (query.channel.empty() || query.channel == line.channel)) {
				if (out.logs.size() >= query.limit) {
					out.truncated = true;
					break;
				}
				out.logs.push_back(line);
			}
			out.next = line.sequence;
		}
	}
};
EditorDiagnostics::~EditorDiagnostics() {
	if (mLogs) {
		Log::Manager::RemoveOutput(mLogs);
	}
}
void EditorDiagnostics::enableLogs(std::string secret) {
	if (mLogs) {
		Log::Manager::RemoveOutput(mLogs);
	}
	mLogs = std::make_shared<LogRing>(std::move(secret));
	Log::Manager::AddOutput(mLogs);
}
void EditorDiagnostics::update(bool changed) {
	if (changed) {
		// Returning from Play can reuse the document lifetime. Exclude snapshots from the preceding epoch.
		if (auto* game = renderer()) {
			mPriorInspection = game->latestPassInspection();
			mPriorCapture = game->capturedFrame();
		}
		mFirstCpuFrame = PROFILER::Profiler::CurrentFrameId();
		if (!mFirstCpuFrame) {
			mFirstCpuFrame = PROFILER::Profiler::getCompletedFrame(0).mFrameId + 1;
		}
	}
	if (changed || (mPreview && Clock::now() >= mExpiry)) {
		mPreview.reset();
		mJob.clear();
	}
}
UTILS::Result<EditorSnapshot, EditorError> EditorDiagnostics::query(SCENE_SYSTEM::Scene& scene, const Diagnostic& request, const std::string& jobId) {
	DiagnosticSnapshot result;
	result.feature = request.feature;
	auto* game = renderer();
	if (request.feature == Feature::Logs) {
		if (request.limit < 1 || request.limit > 32) {
			return UTILS::Err(EditorError::InvalidArgument);
		}
		if (mLogs) {
			mLogs->read(request, result);
		}
		else {
			result.reason = "logs_disabled";
		}
	}
	else if (request.feature == Feature::Passes) {
		if (!game) {
			result.reason = "renderer_unavailable";
		}
		else if (!scene.findRenderCamera()) {
			result.reason = "no_camera";
		}
		else {
			gpuInfo(result, *game);
			game->requestPassInspection();
			const auto live = game->latestPassInspection();
			const auto recorded = game->capturedFrame();
			if (recorded && recorded != mPriorCapture.lock() && recorded->SceneLifetime.lock() == scene.lifetime) {
				result.capturedFrame = recorded->Frame;
			}
			if (!live || live == mPriorInspection.lock() || live->SceneLifetime.lock() != scene.lifetime) {
				result.status = "pending";
				result.reason = "awaiting_render";
			}
			else {
				result.status = "ready";
				result.frame = live->Frame;
				if (live->CpuFrameId) {
					result.cpuFrame = live->CpuFrameId;
				}
				result.pipeline = bounded(live->Pipeline, 256);
				result.backend = bounded(live->Backend, 64);
				for (const auto& pass : live->Passes) {
					if (result.passes.size() >= 128) {
						result.truncated = true;
						break;
					}
					result.passes.push_back({ bounded(pass.Name, 128), bounded(pass.Group, 64), pass.Culled ? "culled" : "not_invoked" });
				}
				for (const auto& event : live->Events) {
					if (event.Pass >= result.passes.size()) {
						continue;
					}
					auto& status = result.passes[event.Pass].status;
					if (event.Status == RENDER::PassExecutionStatus::Executed) {
						status = "recorded";
					}
					else if (status != "recorded") {
						status = "skipped";
					}
				}
			}
		}
	}
	else if (request.feature == Feature::Profiler) {
		if (game) {
			gpuInfo(result, *game);
		}
		if (!PROFILER::Profiler::IsEnabled()) {
			result.reason = "recording_disabled";
		}
		else {
			auto report = PROFILER::Profiler::getCompletedFrame(request.frameId);
			if (report.mFrameId && report.mFrameId >= mFirstCpuFrame) {
				result.status = "ready";
				result.cpuFrame = report.mFrameId;
				result.milliseconds = report.mTime * 1000;
				for (const auto& action : report.mActions) {
					if (result.actions.size() >= 64) {
						result.truncated = true;
						break;
					}
					result.actions.push_back({ bounded(action.mName, 128), action.mDuration * 1000, action.mCalls });
				}
			}
			else if (!request.frameId || request.frameId == PROFILER::Profiler::CurrentFrameId()) {
				result.status = "pending";
				result.reason = "frame_in_progress";
			}
			else {
				result.reason = "frame_not_retained";
			}
		}
	}
	else if (request.feature == Feature::Capture) {
#if USE_CAPTURE
		if (request.jobId.empty()) {
			if (!game || !scene.findRenderCamera()) {
				result.reason = "no_scene_output";
			}
			else {
				if (mPreview && !mPreview->png && !mPreview->failed) {
					return UTILS::Err(EditorError::CaptureBusy);
				}
				auto ticket = std::make_shared<CAPTURE::ScenePreview>();
				ticket->scene = scene.lifetime;
				if (!CAPTURE::ScreenshotService::Get().requestPreview(ticket)) {
					return UTILS::Err(EditorError::CaptureBusy);
				}
				mPreview = std::move(ticket);
				mExpiry = Clock::now() + std::chrono::seconds(30);
				mJob = jobId;
				result.jobId = mJob;
				result.status = "pending";
			}
		}
		else if (!mPreview || request.jobId != mJob || mPreview->scene.lock() != scene.lifetime) {
			return UTILS::Err(EditorError::StaleRef);
		}
		else {
			result.jobId = mJob;
			if (mPreview->failed) {
				result.reason = "scene_source_unavailable";
			}
			else if (!mPreview->png) {
				result.status = "pending";
			}
			else {
				result.status = "ready";
				result.frame = mPreview->frame;
				result.png = mPreview->png;
			}
		}
#else
		result.reason = "capture_disabled";
#endif
	}
	else {
		return UTILS::Err(EditorError::InvalidArgument);
	}
	return UTILS::Ok(EditorSnapshot { std::move(result) });
}
}
