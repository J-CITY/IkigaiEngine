#pragma once
#include "editorApi.h"
#include <chrono>
namespace IKIGAI::RENDER {
struct RenderPassInspectionSnapshot;
}
namespace IKIGAI::CAPTURE {
struct ScenePreview;
}
namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::EDITOR {
class EditorDiagnostics {
	class LogRing;
	std::shared_ptr<LogRing> mLogs {};
	std::shared_ptr<CAPTURE::ScenePreview> mPreview {};
	std::string mJob {};
	std::chrono::steady_clock::time_point mExpiry {};
	std::uint64_t mFirstCpuFrame = 0;
	std::weak_ptr<const RENDER::RenderPassInspectionSnapshot> mPriorInspection {};
	std::weak_ptr<const RENDER::RenderPassInspectionSnapshot> mPriorCapture {};

public:
	~EditorDiagnostics();
	void enableLogs(std::string secret);
	void update(bool changed);
	UTILS::Result<EditorSnapshot, EditorError> query(SCENE_SYSTEM::Scene& scene, const Diagnostic& request, const std::string& jobId);
};
}
