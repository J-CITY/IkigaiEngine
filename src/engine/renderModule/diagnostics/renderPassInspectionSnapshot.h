#pragma once
#include "renderModule/renderGraph/renderGraphCompiler.h"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace IKIGAI::RENDER {
enum class DrawContent;

// CPU recording order. Execution means the stage's work was recorded, without
// implying GPU completion or that a draw produced pixels.
enum class PassExecutionStatus { Executed, Skipped };

struct RenderPassSnapshot {
	std::string Name;
	std::string Group;
	DrawContent Content {};
	std::optional<GRAPH::PassId> GraphPass;
	std::optional<size_t> ScheduleIndex;
	GRAPH::Queue PlannedQueue = GRAPH::Queue::GRAPHICS;
	bool WaitForCompute = false;
	bool Culled = false;
	bool PresentationOutput = false;
	std::vector<std::string> Outputs;
	std::vector<std::string> BarrierResources;
};

struct RenderPassEvent {
	size_t Pass = 0;
	PassExecutionStatus Status = PassExecutionStatus::Executed;
	GRAPH::Queue Queue = GRAPH::Queue::GRAPHICS;
	std::string Detail;
};

struct RenderPassInspectionSnapshot {
	uint64_t Frame = 0;
	uint64_t CpuFrameId = 0;
	std::weak_ptr<void> SceneLifetime {};
	uint64_t PipelineRevision = 0;
	std::string Pipeline;
	std::string Scene;
	std::string Backend;
	bool ExplicitGraph = false;
	bool EditorViewport = false;
	std::vector<RenderPassSnapshot> Passes;
	std::vector<RenderPassEvent> Events;
};
}
