#pragma once
#include "utilsModule/result.h"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace IKIGAI::SCENE_SYSTEM {
class SceneManager;
}

namespace IKIGAI::EDITOR {
struct EditorFrameState {
	std::span<const int> selection {};
	std::uint64_t historyRevision = 0;
	bool dirty = false;
	bool transient = false;
};

enum class EditorMode { NoScene, Loading, Failed, Editing, Playing, Paused };
enum class EditorError {
	NoScene,
	SceneBusy,
	SceneChanged,
	StaleRef,
	StaleCursor,
	UnknownComponent,
	UnknownProperty,
	MissingComponent,
	InvalidArgument,
	QueueFull,
	Timeout,
	Cancelled,
	ShuttingDown,
	Internal
};

struct GetStatus { };
struct GetSelection {
	std::string sceneRef {};
};
struct ListObjects {
	std::string sceneRef {};
	std::optional<int> parentId {};
	std::string nameContains {};
	std::size_t limit = 50;
	std::string cursor {};
};
struct GetSceneObject {
	std::string sceneRef {};
	std::string objectRef {};
};
struct DescribeComponent {
	std::string sceneRef {};
	std::string component {};
};
struct GetProperty {
	std::string sceneRef {};
	std::string objectRef {};
	std::string component {};
	std::string property {};
};
using EditorQuery = std::variant<GetStatus, GetSelection, ListObjects, GetSceneObject, DescribeComponent, GetProperty>;

struct EditorStatus {
	std::string instanceId {};
	std::string sceneRef {};
	std::string scenePath {};
	EditorMode mode = EditorMode::NoScene;
	std::uint64_t historyRevision = 0;
	bool dirty = false;
	bool transient = false;
};
struct SelectionSnapshot {
	std::vector<std::string> objects {};
	bool truncated = false;
};
struct ObjectRow {
	std::string objectRef {};
	int objectId = 0;
	int parentId = -1;
	std::string name {};
	bool truncated = false;
	bool activeSelf = false;
	bool visibleSelf = false;
};
struct ObjectPage {
	std::vector<ObjectRow> objects {};
	std::string nextCursor {};
};
struct ObjectSnapshot {
	ObjectRow object {};
	bool active = false;
	bool visible = false;
	bool prefabMember = false;
	bool prefabRoot = false;
	bool streamed = false;
	std::vector<std::string> components {};
};
enum class FieldType { Float, Vector3 };
struct PropertyInfo {
	std::string name {};
	FieldType type = FieldType::Float;
	std::string units {};
};
struct ComponentSchema {
	std::string component {};
	std::vector<PropertyInfo> properties {};
};
struct PropertySnapshot {
	std::string propertyRef {};
	std::variant<float, std::array<float, 3>> value {};
};
using EditorSnapshot = std::variant<EditorStatus, SelectionSnapshot, ObjectPage, ObjectSnapshot, ComponentSchema, PropertySnapshot>;
struct EditorReply {
	std::string sceneRef {};
	std::uint64_t historyRevision = 0;
	bool transient = false;
	EditorSnapshot snapshot {};
};
using EditorResult = UTILS::Result<EditorReply, EditorError>;

// Only the editor thread may access the live world. Replies own all their data.
class EditorApi {
public:
	explicit EditorApi(SCENE_SYSTEM::SceneManager& manager);
	~EditorApi();
	void beginFrame();
	EditorResult query(const EditorQuery& request, const EditorFrameState& frame);

private:
	struct Session;
	std::unique_ptr<Session> mSession;
};
}
