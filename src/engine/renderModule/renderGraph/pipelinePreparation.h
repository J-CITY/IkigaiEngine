#pragma once
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/gameRenderer.h"

namespace IKIGAI::RENDER {
// CPU-only preparation shared by runtime construction, settings reload and the editor.
// The target argument never changes the active device.
struct PreparedPipeline {
	RenderGraphPipeline::Descriptor descriptor {};
	GRAPH::Plan plan {};
	std::string visibilityIds {};
	bool compatibleGBuffer = false;
};

[[nodiscard]] GRAPH::Plan CompilePipelineGraph(const RenderGraphPipeline::Descriptor& descriptor, RenderSettings::Backend backend);
[[nodiscard]] PreparedPipeline PreparePipeline(const RenderGraphPipeline::Descriptor& source, RenderSettings::Backend backend);
}
