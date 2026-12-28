#pragma once

#ifdef USE_EDITOR
#include <memory>
#include <string>

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}

namespace IKIGAI::EDITOR {
class CommandHistory;
struct LightingBakeResult;

class LightingBakeApply {
public:
	static void checkActiveReflections();
	LightingBakeApply(SCENE_SYSTEM::Scene& scene, const LightingBakeResult& result, const std::string& pipeline);
	~LightingBakeApply();
	void commit(CommandHistory& history);
	void preview(SCENE_SYSTEM::Scene& scene, const std::string& pipeline);
	void restore() noexcept;

private:
	struct State;
	std::unique_ptr<State> mState;
};
}
#endif
