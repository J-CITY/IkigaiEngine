#pragma once
#include "utilsModule/result.h"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace IKIGAI::SCENE_SYSTEM {
class SceneManager;
}

namespace IKIGAI::EDITOR {
class CommandHistory;
enum class EditorAccess { ReadOnly, EditScene };
// Identity belongs to the authenticated endpoint, never to a client-supplied field.
enum class Feature { Read, Edit, Transform, Create, Add, Remove, Delete, Logs, Passes, Profiler, Capture };
using Features = std::set<Feature>;
struct EditorPrincipal final {
	Features enabled {};
};
using EditorOwner = std::shared_ptr<const EditorPrincipal>;
inline constexpr std::size_t MaxPropertyEdits = 32;
enum class HistoryDirection { Undo, Redo };
enum class WriteAccess { Allowed, ReadOnly, Unsupported, NotAuthoring, Prefab, Streamed, Busy, Blocked };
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
	Forbidden,
	EditorBusy,
	Prefab,
	Streamed,
	OperationIdReused,
	ApplyFailed,
	RollbackFailed,
	EditConflict,
	HistoryConflict,
	DuplicateTarget,
	CaptureBusy,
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
struct SetProperty {
	std::string instanceId {};
	std::string sceneRef {};
	std::string operationId {};
	std::string propertyRef {};
	std::uint64_t expectedRevision = 0;
	float expectedValue = 0.0f;
	float value = 0.0f;
	bool operator==(const SetProperty&) const = default;
};
struct PropertyEdit {
	std::string propertyRef {};
	float expectedValue = 0.0f;
	float value = 0.0f;
	bool operator==(const PropertyEdit&) const = default;
};
struct ApplyEdits {
	std::string instanceId {};
	std::string sceneRef {};
	std::string operationId {};
	std::uint64_t expectedRevision = 0;
	std::vector<PropertyEdit> edits {};
	bool dryRun = false;
	bool operator==(const ApplyEdits&) const = default;
};
struct HistoryStep {
	std::string instanceId {};
	std::string sceneRef {};
	std::string operationId {};
	std::uint64_t expectedRevision = 0;
	std::string entryId {};
	HistoryDirection direction = HistoryDirection::Undo;
	bool operator==(const HistoryStep&) const = default;
};
struct LocalTransform {
	std::array<float, 3> position {};
	std::array<float, 4> rotation { 0, 0, 0, 1 };
	std::array<float, 3> scale { 1, 1, 1 };
	bool operator==(const LocalTransform&) const = default;
};
struct SceneEdit {
	std::string instanceId {};
	std::string sceneRef {};
	std::string operationId {};
	std::uint64_t expectedRevision = 0;
	Feature action = Feature::Read;
	std::string objectRef {};
	std::string parentRef {};
	std::string name {};
	int position = -1;
	std::string component {};
	LocalTransform expected {};
	LocalTransform value {};
	bool dryRun = false;
	std::string previewId {};
	bool operator==(const SceneEdit&) const = default;
};
struct Diagnostic {
	std::string sceneRef {};
	Feature feature = Feature::Read;
	std::uint64_t after = 0;
	std::size_t limit = 32;
	std::string channel {};
	int minLevel = 0;
	std::uint64_t frameId = 0;
	std::string jobId {};
};
using EditorMutation = std::variant<SetProperty, ApplyEdits, HistoryStep, SceneEdit>;
struct GetOperation {
	std::string instanceId {};
	std::string operationId {};
};
using EditorQuery
	= std::variant<GetStatus, GetSelection, ListObjects, GetSceneObject, DescribeComponent, GetProperty, EditorMutation, GetOperation, Diagnostic>;

struct EditorStatus {
	std::string instanceId {};
	std::string sceneRef {};
	std::string scenePath {};
	EditorMode mode = EditorMode::NoScene;
	std::uint64_t historyRevision = 0;
	bool dirty = false;
	bool transient = false;
	EditorAccess access = EditorAccess::ReadOnly;
	Features permissions {};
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
	LocalTransform localTransform {};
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
	WriteAccess access = WriteAccess::ReadOnly;
};
struct ComponentSchema {
	std::string component {};
	std::vector<PropertyInfo> properties {};
};
struct PropertySnapshot {
	std::string propertyRef {};
	std::variant<float, std::array<float, 3>> value {};
	WriteAccess access = WriteAccess::ReadOnly;
};
enum class EditStatus { Unknown, Pending, Applied, Unchanged, Conflict, Preview, Undone, Redone, HistoryConflict };
struct PropertyChange {
	std::string propertyRef {};
	float before = 0.0f;
	float value = 0.0f;
};
struct EditReceipt {
	EditStatus status = EditStatus::Unknown;
	std::string operationId {};
	std::string entryId {};
	float before = 0.0f;
	float value = 0.0f;
	bool dirty = false;
	bool replayed = false;
	std::vector<PropertyChange> changes {};
	std::size_t historyPosition = 0;
	std::string conflictProperty {};
	std::string objectRef {};
	std::vector<std::string> affected {};
	std::string previewId {};
};
struct LogLine {
	std::uint64_t sequence = 0;
	int level = 0;
	std::string channel {};
	std::string message {};
	bool truncated = false;
};
struct PassInfo {
	std::string name {};
	std::string group {};
	std::string status {};
};
struct CpuAction {
	std::string name {};
	double milliseconds = 0;
	std::uint64_t calls = 0;
};
struct GpuMean {
	std::string name {};
	double meanMilliseconds = 0;
	std::uint64_t samples = 0;
};
struct DiagnosticSnapshot {
	Feature feature = Feature::Read;
	std::string status = "unavailable";
	std::string reason {};
	std::uint64_t next = 0;
	bool lost = false;
	bool truncated = false;
	std::vector<LogLine> logs {};
	std::string backend {};
	std::string pipeline {};
	std::optional<std::uint64_t> frame {};
	std::optional<std::uint64_t> capturedFrame {};
	std::optional<std::uint64_t> cpuFrame {};
	std::vector<PassInfo> passes {};
	std::string gpuStatus = "unavailable";
	std::size_t pendingSamples = 0;
	std::vector<GpuMean> gpuAverages {};
	double milliseconds = 0;
	std::vector<CpuAction> actions {};
	std::string jobId {};
	std::shared_ptr<const std::vector<std::uint8_t>> png {};
};
using EditorSnapshot
	= std::variant<EditorStatus, SelectionSnapshot, ObjectPage, ObjectSnapshot, ComponentSchema, PropertySnapshot, EditReceipt, DiagnosticSnapshot>;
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
	explicit EditorApi(SCENE_SYSTEM::SceneManager& manager, CommandHistory* history = nullptr);
	~EditorApi();
	const std::string& instanceId() const;
	void beginFrame();
	void enableLogTail(std::string secret) const;
	std::optional<EditorError> writeBarrier(const EditorFrameState& frame);
	EditorResult query(
		const EditorQuery& request, const EditorFrameState& frame, EditorAccess access = EditorAccess::ReadOnly, const EditorOwner& owner = {});

private:
	struct Session;
	std::unique_ptr<Session> mSession;
};
}
