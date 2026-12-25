#pragma once

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)

#include <memory>
#include <string>
#include <vector>

namespace IKIGAI::EDITOR {
class BuildPipelineRunner {
public:
	BuildPipelineRunner();
	~BuildPipelineRunner();
	BuildPipelineRunner(const BuildPipelineRunner&) = delete;
	BuildPipelineRunner& operator=(const BuildPipelineRunner&) = delete;

	// Arguments follow utils/assets/asset_pipeline.py and are passed without a shell.
	bool start(const std::vector<std::string>& arguments);
	void poll();
	bool running() const;
	int exitCode() const;
	const std::string& output() const;

private:
	struct Process;
	std::unique_ptr<Process> mProcess {};
	std::string mOutput {};
	int mExitCode = 0;
};
}

#endif
