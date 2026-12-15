#pragma once
#include <cstddef>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <vector>

namespace IKIGAI::ECS {
class Object;
}

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
class SceneManager;
struct StreamingGrid;

enum class CellStatus { Unloaded, Preparing, Activating, Loaded, Failed, Unloading };

struct StreamingProfile {
	double LastActivationMs = 0;
	double PeakActivationMs = 0;
	double LastSnapshotMs = 0;
	double PeakSnapshotMs = 0;
	double LastUnloadMs = 0;
	double PeakUnloadMs = 0;
	std::size_t ActivatedCells = 0;
	std::size_t UnloadedCells = 0;
};

// One sparse XZ grid per opted-in scene. Save games are separate from scene assets.
class SceneStreaming final {
public:
	~SceneStreaming();
	[[nodiscard]] bool owns(const ECS::Object& object) const;
	[[nodiscard]] std::size_t loadedCellCount() const;
	[[nodiscard]] bool loading() const;
	[[nodiscard]] CellStatus status(int x, int z) const;
	[[nodiscard]] const StreamingGrid& configuration() const;
	[[nodiscard]] const StreamingProfile& profile() const;
	static void configure(SceneManager& manager, const StreamingGrid* grid);
	static void validate(const nlohmann::json& document, const nlohmann::json& expandedObjects);
	[[nodiscard]] nlohmann::json captureState(const Scene& scene) const;
	static void restoreState(SceneManager& manager, const nlohmann::json& state);

private:
	friend class Scene;
	friend class SceneManager;
	struct Impl;
	explicit SceneStreaming(std::unique_ptr<Impl> impl);
	static std::unique_ptr<SceneStreaming> read(const nlohmann::json& document, const nlohmann::json& objects);
	void write(nlohmann::json& document) const;
	void update(Scene& scene);
	void cancelPending();
	void clear(Scene& scene);
	void removeMembers(Scene& scene, const std::vector<int>& ids);
	void advanceUnload(Scene& scene);
	std::unique_ptr<Impl> mImpl;
};
}
