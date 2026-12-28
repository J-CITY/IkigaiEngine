#pragma once

#ifdef USE_EDITOR

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace IKIGAI::EDITOR {
// Native arguments and a shared, bounded stdout/stderr stream for desktop editor tools.
class EditorProcess {
public:
	EditorProcess();
	~EditorProcess();
	EditorProcess(const EditorProcess&) = delete;
	EditorProcess& operator=(const EditorProcess&) = delete;

	void start(const std::filesystem::path& executable, const std::filesystem::path& directory, const std::vector<std::filesystem::path>& arguments);
	void cancel();
	void stop() noexcept;
	void poll();
	bool running() const;
	int exitCode() const;
	const std::string& output() const;

private:
	struct Process;
	std::unique_ptr<Process> mProcess {};
	std::string mOutput {};
	int mExitCode = 0;
	bool mCancelled = false;
};

#if USE_JSON_VIEWS && !defined(OCULUS)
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
	EditorProcess mProcess {};
	std::string mError {};
};
#endif
}

#endif
