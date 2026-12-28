#pragma once

#ifdef USE_EDITOR
#include "buildPipelineRunner.h"

namespace IKIGAI::EDITOR {
class LightingBakeProcess {
public:
	~LightingBakeProcess();
	static std::filesystem::path findBlender();
	void start(const std::filesystem::path& blender, const std::filesystem::path& script, const std::filesystem::path& jobFile, bool validateOnly);
	// Cancellation is asynchronous. Keep polling until running() is false before removing the job directory.
	void cancel();
	void poll();
	bool running() const;
	int exitCode() const;
	const std::string& output() const;

private:
	EditorProcess mProcess {};
};
}
#endif
