#pragma once
#ifdef USE_EDITOR
#include "lightingBakeTypes.h"
#include <filesystem>
#include <memory>

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}
namespace IKIGAI::EDITOR {
class CommandHistory;
struct LightingBakeScene;

enum class LightingPreview { Original, Baked, Indirect };

struct LightingBakeTarget {
	std::string name {};
	std::filesystem::path directory {};
	bool sceneRoot = false;
};
std::vector<LightingBakeTarget> LightingBakeTargets(const std::string& scenePath);
std::string LightingBakePipeline(const SCENE_SYSTEM::Scene& scene, bool useProfile);

class LightingBakeSession {
public:
	LightingBakeSession();
	~LightingBakeSession();
	void start(SCENE_SYSTEM::Scene& scene, const LightingBakeJob& job, const LightingBakeTarget& target, const std::filesystem::path& blender,
		bool useProfile, bool validateOnly, uint64_t revision);
	void poll(SCENE_SYSTEM::Scene* scene, uint64_t revision);
	void cancel();
	void discard();
	void commit(SCENE_SYSTEM::Scene& scene, CommandHistory& history);
	void preview(SCENE_SYSTEM::Scene& scene, LightingPreview mode);
	void restore() noexcept;
	bool running() const;
	bool ready() const;
	bool hasIndirectPreview() const;
	bool stale() const;
	double seconds() const;
	const std::string& status() const;
	const std::string& log() const;
	const LightingBakeResult& result() const;
	const LightingBakeJob& job() const;
	std::string pipeline() const;
	std::string texture(const std::string& name) const;

private:
	struct State;
	std::unique_ptr<State> mState {};
};
}
#endif
