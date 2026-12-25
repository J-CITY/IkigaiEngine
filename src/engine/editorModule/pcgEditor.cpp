#include "pcgEditor.h"

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/surfaceComponent.h"
#include "coreModule/ecs/surface/surfaceJob.h"
#include "coreModule/ecs/surface/surfaceRuntime.h"
#include "editorRender.h"
#include "imguiViewsModule/viewHost.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"
#include "pcgBake.h"
#include "pcgGraph.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/sceneManager.h"
#include "utilsModule/stringUtils.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	using Json = ResourceDocument::Json;
	using Graph = PCG::Graph;
	using Node = PCG::Node;
	using NodeKind = PCG::NodeKind;
	using Canvas = NodeGraphEditor;

	constexpr auto ViewPath = "/ui/windows/pcg-editor.json";
	constexpr auto WindowId = "###json-view/pcg_editor";
	constexpr std::string_view Extension = ".pcg";
	constexpr auto DefaultPath = "/procedural.pcg";
	constexpr size_t PreviewPointLimit = 2000;
	constexpr std::array Kinds { NodeKind::Grid, NodeKind::NoiseFilter, NodeKind::DensityFilter, NodeKind::RandomTransform, NodeKind::Merge,
		NodeKind::Output, NodeKind::ProjectToSurface, NodeKind::SurfaceFilter };

	std::string graphPath(const std::string& path) {
		auto target = RESOURCES::FileSystem::normalizePath(path);
		if (!UTILS::ToLower(target).ends_with(Extension)) {
			throw std::invalid_argument("Choose a .pcg path.");
		}
		return target;
	}

	bool playing() {
		using SceneManager = SCENE_SYSTEM::SceneManager;
		return RESOURCES::ServiceManager::Check<SceneManager>() && RESOURCES::ServiceManager::Get<SceneManager>().isPlaying();
	}

	SCENE_SYSTEM::Scene* editScene() {
		using SceneManager = SCENE_SYSTEM::SceneManager;
		if (!RESOURCES::ServiceManager::Check<SceneManager>()) {
			return nullptr;
		}
		auto& manager = RESOURCES::ServiceManager::Get<SceneManager>();
		return manager.hasCurrentScene() && manager.isAuthoring() && !manager.isEditingLocked() ? &manager.getCurrentScene() : nullptr;
	}

	struct PreviewInputs {
		std::weak_ptr<void> scene {};
		UTILS::WeakPtr<ECS::SurfaceComponent> surface {};
		uint64_t revision = 0;
		MATH::Matrix4f world {};
		uint32_t node = 0;
		std::string error {};

		bool operator==(const PreviewInputs& other) const {
			return !scene.owner_before(other.scene) && !other.scene.owner_before(scene) && surface == other.surface && revision == other.revision
				&& node == other.node && error == other.error && std::memcmp(world.getData(), other.world.getData(), 16 * sizeof(float)) == 0;
		}
	};

	uint32_t nodeId(std::string_view text) {
		if (text.empty()) {
			return 0;
		}
		uint32_t id = 0;
		const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
		return error == std::errc() && end == text.data() + text.size() ? id : 0;
	}

	std::string linkId(const PCG::Link& link) {
		return std::to_string(link.fromNode) + '/' + std::to_string(link.toNode);
	}

	auto findNode(Graph& graph, uint32_t id) {
		return std::ranges::find(graph.nodes, id, &Node::id);
	}

	std::optional<NodeKind> kindMenu() {
		for (const auto kind : Kinds) {
			if (ImGui::MenuItem(PCG::name(kind).data())) {
				return kind;
			}
		}
		return {};
	}

	ImVec2 autoPlace(const Graph& graph) {
		if (graph.nodes.empty()) {
			return { 32.f, 32.f };
		}
		const auto& last = graph.nodes.back();
		return { last.x, last.y + 108.f };
	}

	uint32_t insertNode(Graph& graph, Node node, ImVec2 position) {
		node.id = PCG::nextNodeId(graph);
		node.x = position.x;
		node.y = position.y;
		graph.nodes.push_back(std::move(node));
		return graph.nodes.back().id;
	}

	bool drawAssetPath(const char* label, const char* payloadType, std::string& path, std::string& alternative) {
		bool changed = ImGui::InputText(label, &path);
		if (ImGui::BeginDragDropTarget()) {
			if (const auto* payload = ImGui::AcceptDragDropPayload(payloadType); payload && payload->DataSize > 1) {
				const std::string dropped(static_cast<const char*>(payload->Data), static_cast<size_t>(payload->DataSize - 1));
				changed |= dropped != path;
				path = dropped;
			}
			ImGui::EndDragDropTarget();
		}
		if (changed && !path.empty()) {
			alternative.clear();
		}
		return changed;
	}

	void previewLabel(const char* description, size_t points) {
		ImGui::TextDisabled("%s  |  %zu points  |  XZ%s", description, points, points > PreviewPointLimit ? " (sampled)" : "");
	}

	void pointPreview(std::span<const PCG::Point> points) {
		const auto position = ImGui::GetCursorScreenPos();
		const auto remaining = ImGui::GetContentRegionAvail();
		const ImVec2 size { std::max(64.f, remaining.x), std::max(64.f, remaining.y) };
		const ImVec2 limit { position.x + size.x, position.y + size.y };
		ImGui::Dummy(size);
		auto* drawList = ImGui::GetWindowDrawList();
		drawList->PushClipRect(position, limit, true);
		drawList->AddRectFilled(position, limit, ImGui::GetColorU32(ImGuiCol_FrameBg), ImGui::GetStyle().FrameRounding);
		drawList->AddRect(position, limit, ImGui::GetColorU32(ImGuiCol_Border), ImGui::GetStyle().FrameRounding);

		float minX = points.empty() ? -1.f : points.front().x;
		float maxX = minX;
		float minZ = points.empty() ? -1.f : points.front().z;
		float maxZ = minZ;
		for (const auto& point : points) {
			minX = std::min(minX, point.x);
			maxX = std::max(maxX, point.x);
			minZ = std::min(minZ, point.z);
			maxZ = std::max(maxZ, point.z);
		}
		const ImVec2 center { position.x + size.x * .5f, position.y + size.y * .5f };
		const float centerX = minX + .5f * (maxX - minX);
		const float centerZ = minZ + .5f * (maxZ - minZ);
		const float scale = .86f * std::min(size.x / std::max(1.f, maxX - minX), size.y / std::max(1.f, maxZ - minZ));
		const ImU32 axisColor = ImGui::GetColorU32(ImGuiCol_Border);
		const float worldZeroX = center.x - centerX * scale;
		const float worldZeroZ = center.y + centerZ * scale;
		if (worldZeroX >= position.x && worldZeroX <= limit.x) {
			drawList->AddLine({ worldZeroX, position.y }, { worldZeroX, limit.y }, axisColor);
		}
		if (worldZeroZ >= position.y && worldZeroZ <= limit.y) {
			drawList->AddLine({ position.x, worldZeroZ }, { limit.x, worldZeroZ }, axisColor);
		}
		const ImU32 color = ImGui::GetColorU32(ImGuiCol_CheckMark);
		const size_t samples = std::min(points.size(), PreviewPointLimit);
		const bool hovered = ImGui::IsItemHovered();
		const auto mouse = ImGui::GetMousePos();
		const PCG::Point* nearest = nullptr;
		float bestDistanceSquared = 36.f;
		for (size_t index = 0; index < samples; ++index) {
			const auto& point = points[index * points.size() / samples];
			const ImVec2 pixel { center.x + (point.x - centerX) * scale, center.y - (point.z - centerZ) * scale };
			const float radius = std::clamp(2.5f * point.scale, 1.5f, 5.f);
			drawList->AddCircleFilled(pixel, radius, color, 8);
			if (samples <= 256) {
				const float yaw = point.yawDegrees * std::numbers::pi_v<float> / 180.f;
				drawList->AddLine(pixel, { pixel.x + std::sin(yaw) * (radius + 4.f), pixel.y - std::cos(yaw) * (radius + 4.f) }, color);
			}
			if (hovered) {
				const float dx = pixel.x - mouse.x;
				const float dy = pixel.y - mouse.y;
				const float distanceSquared = dx * dx + dy * dy;
				if (distanceSquared < bestDistanceSquared) {
					bestDistanceSquared = distanceSquared;
					nearest = &point;
				}
			}
		}
		drawList->PopClipRect();
		if (nearest) {
			ImGui::SetTooltip(
				"XYZ  %.2f, %.2f, %.2f\nYaw  %.1f deg    Scale  %.2f", nearest->x, nearest->y, nearest->z, nearest->yawDegrees, nearest->scale);
		}
	}
}

struct PcgEditor::GraphState {
	bool focusRequested = false;
	bool showScene = true;
	Graph graph {};
	std::vector<PCG::Diagnostic> graphErrors {};
	std::weak_ptr<void> scene {};
	std::weak_ptr<ECS::Object> target {};
	std::optional<int> targetId {};
	std::optional<PreviewInputs> inputs {};
	std::unique_ptr<SURFACE::BackgroundJob> job {};
	uint64_t generation = 0;
	uint64_t jobGeneration = 0;
	bool pending = false;
	PCG::Evaluation evaluation {};
	std::optional<Node> clipboard {};
	ImVec2 insertPosition {};
	std::vector<PCG::Point> allOutputPoints {};

	PreviewInputs readInputs(uint32_t node) const {
		PreviewInputs result {};
		result.node = node;
		if (!PCG::requiresSurface(graph)) {
			return result;
		}
		auto* current = editScene();
		if (!current) {
			result.error = "Open an Edit scene to select a Surface.";
			return result;
		}
		result.scene = current->lifetime;
		if (scene.lock() != current->lifetime || !targetId) {
			result.error = "Select a Surface for this graph.";
			return result;
		}
		const auto object = current->findObjectByID(ECS::Entity(ECS::Entity::ID(*targetId)));
		if (!object || object != target.lock() || !object->getComponent<ECS::SurfaceComponent>() || !object->getTransform()) {
			result.error = "The selected Surface is missing. Select another target.";
			return result;
		}
		result.surface = object->getComponent<ECS::SurfaceComponent>();
		result.revision = result.surface->revision();
		result.world = object->getTransform()->getWorldMatrix();
		if (!result.surface->isReady()) {
			const auto& error = result.surface->updateError();
			result.error = error.empty() ? "Waiting for the terrain edit and publication." : "Surface update failed: " + error;
		}
		return result;
	}

	bool previewCurrent() const {
		return inputs && !pending && *inputs == readInputs(inputs->node);
	}

	void invalidate() {
		++generation;
		if (job) {
			job->cancel();
		}
		inputs.reset();
		evaluation = {};
		allOutputPoints.clear();
		pending = false;
	}
};

PcgEditor::PcgEditor()
	: mGraph(std::make_unique<GraphState>()) { }
PcgEditor::~PcgEditor() = default;

bool PcgEditor::editable() const {
	return !busy() && !playing();
}

bool PcgEditor::visible() const {
	return mVisible;
}

bool PcgEditor::focused() const {
	return mVisible && resourceWindowFocused(WindowId);
}

void PcgEditor::setVisible(bool value) {
	mVisible = value;
	mGraph->focusRequested = value;
	if (!mHost) {
		return;
	}
	auto found = mHost->store.windows.find(ViewPath);
	if (found != mHost->store.windows.end() && found->second.instance) {
		found->second.instance->open = value;
	}
	else if (value) {
		mHost->open(ViewPath);
	}
}

void PcgEditor::open(std::string path) {
	setVisible(true);
	requestOpen(std::move(path));
}

void PcgEditor::newGraph(std::string path) {
	setVisible(true);
	requestNew(std::move(path));
}

void PcgEditor::requestOpen(std::string path) {
	if (!editable()) {
		return;
	}
	run([&] {
		auto target = graphPath(path);
		if (mDocument.empty() || target != mDocument.path()) {
			requestReplace([this, target = std::move(target)] { load(target); });
		}
	});
}

void PcgEditor::requestNew(std::string path) {
	if (!editable()) {
		return;
	}
	requestReplace([this, path = std::move(path)] {
		const auto target = path.empty() ? std::string {} : graphPath(path);
		mDocument.reset(target, PCG::writeGraph(PCG::makeExampleGraph()), {});
		mPath = target.empty() ? DefaultPath : target;
		mCanvas.reset();
		mCanvas.fitContent();
		mStatus = "New graph. Change the seed or select a node to inspect its points.";
		refresh();
	});
}

void PcgEditor::load(const std::string& path) {
	auto bytes = ResourceDocument::read(path);
	const auto graph = PCG::readGraph(Json::parse(bytes));
	mDocument.reset(path, PCG::writeGraph(graph), std::move(bytes));
	mPath = path;
	mCanvas.reset();
	mCanvas.fitContent();
	mStatus = "Opened " + path;
	refresh();
}

void PcgEditor::dispatch(ResourceAction action) {
	if (editable()) {
		ResourceEditor::dispatch(action);
	}
}

void PcgEditor::refresh() {
	mGraph->graph = PCG::readGraph(mDocument.current());
	mGraph->target.reset();
	mGraph->targetId.reset();
	graphChanged();
}

void PcgEditor::graphChanged() {
	mGraph->invalidate();
	mGraph->graphErrors = PCG::validateGraph(mGraph->graph);
	evaluatePreview();
}

void PcgEditor::evaluatePreview() {
	auto& state = *mGraph;
	if (auto* scene = editScene(); scene && state.scene.lock() != scene->lifetime) {
		state.scene = scene->lifetime;
		state.target.reset();
		state.targetId.reset();
	}
	const auto id = nodeId(mCanvas.selectedNode());
	const auto node = findNode(state.graph, id) == state.graph.nodes.end() ? 0 : id;
	auto inputs = state.readInputs(node);
	if (state.inputs != inputs) {
		state.invalidate();
		state.inputs = std::move(inputs);
		if (!state.graphErrors.empty()) {
			state.evaluation.diagnostics = state.graphErrors;
		}
		else if (!state.inputs->error.empty()) {
			state.evaluation.diagnostics.push_back({ 0, state.inputs->error });
		}
		else if (state.inputs->surface) {
			state.pending = true;
		}
		else {
			state.evaluation = PCG::evaluate(state.graph, node);
		}
	}

	// Keep at most one job in flight. A cancelled job can finish after a newer
	// request, but its result is never read or installed in the editor.
	if (state.job && state.job->ready()) {
		if (state.jobGeneration == state.generation) {
			try {
				state.evaluation = std::any_cast<PCG::Evaluation>(state.job->take());
			} catch (const std::exception& error) {
				state.evaluation.diagnostics.push_back({ 0, error.what() });
			}
			state.pending = false;
		}
		state.job.reset();
	}
	if (state.pending && !state.job) {
		const auto& input = *state.inputs;
		PCG::SurfaceSnapshot snapshot { input.surface->terrain().settings(), input.revision, input.world };
		state.job = std::make_unique<SURFACE::BackgroundJob>(
			[graph = state.graph, node, snapshot = std::move(snapshot)](
				const std::atomic_bool& cancellation) { return PCG::evaluate(graph, node, &snapshot, &cancellation); });
		state.jobGeneration = state.generation;
	}
	if (!state.pending && node == 0 && state.allOutputPoints.empty()) {
		for (const auto& output : state.evaluation.outputs) {
			state.allOutputPoints.insert(state.allOutputPoints.end(), output.points.begin(), output.points.end());
		}
	}
}

void PcgEditor::record(PCG::Graph graph, unsigned gesture) {
	run([&] {
		auto snapshot = PCG::writeGraph(graph);
		auto parsed = PCG::readGraph(snapshot);
		mDocument.record(std::move(snapshot), gesture);
		mGraph->graph = std::move(parsed);
		graphChanged();
		mStatus.clear();
	});
}

void PcgEditor::save(const std::string& path, SaveMode mode) {
	if (playing()) {
		throw std::runtime_error("Stop Play before saving the graph.");
	}
	if (!mGraph->graphErrors.empty() || (!PCG::requiresSurface(mGraph->graph) && !mGraph->evaluation.succeeded())) {
		throw std::runtime_error("Resolve graph diagnostics before saving.");
	}
	const auto target = graphPath(path);
	if (mode != SaveMode::Save && target == mDocument.path()) {
		throw std::invalid_argument("Choose a new path for Save As.");
	}
	const auto& snapshot = mDocument.current();
	mDocument.write(target, snapshot.dump(2), snapshot);
	mStatus = "Saving " + target;
}

void PcgEditor::restored() {
	mGraph->graph = PCG::readGraph(mDocument.current());
	graphChanged();
	mStatus.clear();
}

void PcgEditor::saved() {
	mPath = mDocument.path();
}

std::string PcgEditor::suggestedPath() const {
	if (mDocument.path().empty()) {
		return DefaultPath;
	}
	return mDocument.path().substr(0, mDocument.path().size() - Extension.size()) + "-copy.pcg";
}

void PcgEditor::bake() {
	if (!editable() || mDocument.empty()) {
		return;
	}
	run([&] {
		const auto reason = bakeBlockReason();
		if (!reason.empty()) {
			throw std::runtime_error(reason);
		}
		const auto generation = mGraph->generation;
		const int id = PCG::Bake(mGraph->evaluation, mDocument.path(), [this, generation] {
			mDocument.verifySource();
			return generation == mGraph->generation && mGraph->previewCurrent() && !mDocument.dirty();
		});
		mStatus = "Baked scene group " + std::to_string(id) + ". Undo is available in the scene history.";
	});
}

std::string PcgEditor::bakeBlockReason() const {
	if (mDocument.dirty()) {
		return "Save the graph before baking.";
	}
	if (!mGraph->previewCurrent()) {
		return "Waiting for the current preview.";
	}
	if (!mGraph->evaluation.succeeded()) {
		return "Resolve graph diagnostics before baking.";
	}
	size_t pointCount = 0;
	for (const auto& output : mGraph->evaluation.outputs) {
		pointCount += output.points.size();
	}
	if (!pointCount) {
		return "No output points to bake. Check grid and filter settings.";
	}
	if (pointCount > PCG::BakePointLimit) {
		return "Bake supports up to " + std::to_string(PCG::BakePointLimit) + " output points. Current count is " + std::to_string(pointCount) + ".";
	}
	return PCG::BakeBlockReason(mDocument.path());
}

void PcgEditor::drawCanvas() {
	if (mDocument.empty()) {
		ImGui::TextUnformatted("Create a graph or open a .pcg asset.");
		return;
	}
	const auto& graph = mGraph->graph;
	auto next = graph;
	bool changed = false;
	uint32_t newSelection = 0;
	auto addNode = [&](Node node, ImVec2 position) {
		newSelection = insertNode(next, std::move(node), position);
		changed = true;
	};
	ImGui::BeginDisabled(!editable());
	if (ImGui::Button("Add node")) {
		mGraph->insertPosition = autoPlace(graph);
		ImGui::OpenPopup("PCG add node");
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::Button("Fit graph")) {
		mCanvas.fitContent();
	}
	ImGui::SameLine();
	ImGui::TextDisabled("Wheel to zoom, middle mouse to pan");

	std::vector<Canvas::Node> nodes;
	nodes.reserve(graph.nodes.size());
	for (const auto& node : graph.nodes) {
		Canvas::Node tile;
		tile.id = std::to_string(node.id);
		tile.title = PCG::name(node.kind);
		tile.position = { node.x, node.y };
		const auto preview = std::ranges::find(mGraph->evaluation.previews, node.id, &PCG::NodePreview::nodeId);
		if (preview != mGraph->evaluation.previews.end()) {
			tile.subtitle = std::to_string(preview->pointCount) + " points";
		}
		if (PCG::hasInput(node.kind)) {
			tile.ports.push_back({ "in", "In", "points", Canvas::Direction::Input });
		}
		if (PCG::hasOutput(node.kind)) {
			tile.ports.push_back({ "out", "Out", "points", Canvas::Direction::Output });
		}
		nodes.push_back(std::move(tile));
	}
	std::vector<Canvas::Link> links;
	links.reserve(graph.links.size());
	for (const auto& link : graph.links) {
		links.push_back({ linkId(link), { std::to_string(link.fromNode), "out" }, { std::to_string(link.toNode), "in" } });
	}
	const auto result = mCanvas.draw("##pcg_graph", nodes, links,
		{ .editable = editable(), .copy = true, .paste = mGraph->clipboard.has_value(), .duplicate = true, .backgroundContext = false });
	if (const auto& context = mCanvas.openedContext(); context && context->node.empty() && context->link.empty() && editable()) {
		mGraph->insertPosition = context->position;
		ImGui::OpenPopup("PCG add node");
	}
	if (ImGui::BeginPopup("PCG add node")) {
		if (const auto kind = kindMenu()) {
			addNode(Node { .kind = *kind }, mGraph->insertPosition);
		}
		if (mGraph->clipboard) {
			ImGui::Separator();
			if (ImGui::MenuItem("Paste node")) {
				addNode(*mGraph->clipboard, mGraph->insertPosition);
			}
		}
		ImGui::EndPopup();
	}
	if (result.moved) {
		const auto node = findNode(next, nodeId(result.moved->node));
		if (node != next.nodes.end()) {
			node->x = result.moved->position.x;
			node->y = result.moved->position.y;
			changed = true;
		}
	}
	if (result.connected) {
		const PCG::Link link { nodeId(result.connected->source.node), nodeId(result.connected->target.node) };
		std::string reason;
		if (PCG::canConnect(next, link, reason)) {
			next.links.push_back(link);
			changed = true;
		}
		else {
			mStatus = std::move(reason);
		}
	}
	if (result.command) {
		const auto& command = *result.command;
		const auto id = nodeId(command.node);
		const auto node = findNode(next, id);
		switch (command.action) {
		case Canvas::Action::Copy:
			if (node != next.nodes.end()) {
				mGraph->clipboard = *node;
			}
			break;
		case Canvas::Action::Duplicate:
			if (node != next.nodes.end()) {
				addNode(*node, { node->x + 36.f, node->y + 36.f });
			}
			break;
		case Canvas::Action::Paste:
			if (mGraph->clipboard) {
				addNode(*mGraph->clipboard, command.position);
			}
			break;
		case Canvas::Action::Delete:
			if (node != next.nodes.end()) {
				next.nodes.erase(node);
				std::erase_if(next.links, [id](const PCG::Link& link) { return link.fromNode == id || link.toNode == id; });
				changed = true;
			}
			else if (!command.link.empty()) {
				changed |= std::erase_if(next.links, [&](const PCG::Link& link) { return linkId(link) == command.link; }) > 0;
			}
			break;
		}
	}
	if (newSelection != 0) {
		mCanvas.selectNode(std::to_string(newSelection));
	}
	if (changed) {
		record(std::move(next));
	}
	else if (mGraph->inputs->node != nodeId(mCanvas.selectedNode())) {
		evaluatePreview();
	}
}

void PcgEditor::drawSurfaceBinding() {
	auto* scene = editScene();
	if (!scene) {
		ImGui::TextDisabled("Open an Edit scene to select a Surface.");
		return;
	}
	const auto target = mGraph->target.lock();
	const auto label = target && target->isAlive() ? target->getName() + " #" + std::to_string(target->getIDInt()) : "Select a Surface";
	if (!ImGui::BeginCombo("Surface", label.c_str())) {
		return;
	}
	if (ImGui::Selectable("None", !mGraph->targetId)) {
		mGraph->target.reset();
		mGraph->targetId.reset();
		evaluatePreview();
	}
	for (const auto& object : scene->getObjects()) {
		if (!object->getComponent<ECS::SurfaceComponent>()) {
			continue;
		}
		const auto name = object->getName() + " #" + std::to_string(object->getIDInt());
		ImGui::PushID(object->getIDInt());
		if (ImGui::Selectable(name.c_str(), target == object)) {
			mGraph->target = object;
			mGraph->targetId = object->getIDInt();
			evaluatePreview();
		}
		ImGui::PopID();
	}
	ImGui::EndCombo();
}

void PcgEditor::drawInspector() {
	ImGui::SeparatorText("Inspector");
	if (mDocument.empty()) {
		return;
	}
	auto next = mGraph->graph;
	unsigned gesture = 0;
	auto edited = [&](bool modified) {
		if (modified) {
			gesture = ImGui::GetItemID();
		}
		if (ImGui::IsItemDeactivatedAfterEdit()) {
			mDocument.endGesture();
		}
	};
	ImGui::BeginDisabled(!editable());
	edited(ImGui::InputScalar("Seed", ImGuiDataType_U32, &next.seed));
	if (PCG::requiresSurface(next)) {
		drawSurfaceBinding();
	}

	const auto node = findNode(next, nodeId(mCanvas.selectedNode()));
	if (node == next.nodes.end()) {
		ImGui::TextDisabled("Select a node to edit its parameters.");
	}
	else {
		ImGui::PushID(mCanvas.selectedNode().c_str());
		ImGui::SeparatorText(PCG::name(node->kind).data());
		ImGui::TextDisabled("Node %u", node->id);
		switch (node->kind) {
		case NodeKind::Grid:
			edited(ImGui::InputScalar("Columns", ImGuiDataType_U32, &node->columns));
			edited(ImGui::InputScalar("Rows", ImGuiDataType_U32, &node->rows));
			edited(ImGui::InputFloat("Spacing", &node->spacing));
			{
				float center[] { node->originX, node->originY, node->originZ };
				const bool moved = ImGui::InputFloat3("World center", center);
				if (moved) {
					node->originX = center[0];
					node->originY = center[1];
					node->originZ = center[2];
				}
				edited(moved);
			}
			break;
		case NodeKind::NoiseFilter:
			edited(ImGui::InputFloat("Frequency", &node->frequency));
			edited(ImGui::SliderFloat("Threshold", &node->threshold, 0.f, 1.f));
			break;
		case NodeKind::DensityFilter:
			edited(ImGui::SliderFloat("Density", &node->density, 0.f, 1.f));
			break;
		case NodeKind::RandomTransform:
			edited(ImGui::InputFloat("Jitter", &node->jitter));
			edited(ImGui::InputFloat("Yaw (degrees)", &node->yaw));
			edited(ImGui::InputFloat("Minimum scale", &node->minScale));
			edited(ImGui::InputFloat("Maximum scale", &node->maxScale));
			break;
		case NodeKind::ProjectToSurface:
			ImGui::TextWrapped("Projects along the Surface local Y axis. Apply XZ jitter before projection.");
			break;
		case NodeKind::SurfaceFilter: {
			const auto heightLimit = [&](const char* label, float& height, float unlimited) {
				bool enabled = height != unlimited;
				if (ImGui::Checkbox(label, &enabled)) {
					height = enabled ? 0.f : unlimited;
					edited(true);
				}
				if (enabled) {
					ImGui::SameLine();
					ImGui::PushID(label);
					edited(ImGui::InputFloat("##height", &height));
					ImGui::PopID();
				}
			};
			heightLimit("Min local height", node->minHeight, std::numeric_limits<float>::lowest());
			heightLimit("Max local height", node->maxHeight, std::numeric_limits<float>::max());
			edited(ImGui::SliderFloat("Max slope (degrees)", &node->maxSlope, 0.f, 90.f));
			edited(ImGui::Checkbox("Allow underwater", &node->allowUnderwater));
			edited(ImGui::Checkbox("Use FoliageDensity", &node->useFoliageDensity));
			ImGui::SeparatorText("Coverage");
			if (node->layerIds.empty()) {
				ImGui::TextDisabled("All layers");
			}
			const auto surface = mGraph->inputs->surface;
			auto missing = node->layerIds;
			if (surface) {
				const auto& settings = surface->terrain().settings();
				for (unsigned index = 0; index < settings.Layers.size(); ++index) {
					const unsigned id = settings.stableLayerId(index);
					std::erase(missing, id);
					const auto name = settings.Layers[index].Name + " #" + std::to_string(id);
					bool selected = std::ranges::find(node->layerIds, id) != node->layerIds.end();
					ImGui::PushID(static_cast<int>(id));
					if (ImGui::Checkbox(name.c_str(), &selected)) {
						if (selected) {
							node->layerIds.push_back(id);
						}
						else {
							std::erase(node->layerIds, id);
						}
						edited(true);
					}
					ImGui::PopID();
				}
			}
			for (const unsigned id : missing) {
				const auto label = "Remove layer #" + std::to_string(id);
				if (ImGui::SmallButton(label.c_str())) {
					std::erase(node->layerIds, id);
					edited(true);
				}
			}
			break;
		}
		case NodeKind::Merge:
			ImGui::TextWrapped("Connect multiple point streams to combine them.");
			break;
		case NodeKind::Output:
			edited(drawAssetPath("Prefab VFS path", "DND_PREFAB_PATH", node->prefabPath, node->modelPath));
			edited(drawAssetPath("Model VFS path", "DND_MODEL_PATH", node->modelPath, node->prefabPath));
			ImGui::TextWrapped("Set one path to spawn a prefab or model. Leave both empty to bake scene objects.");
			break;
		}
		ImGui::PopID();
	}
	ImGui::EndDisabled();
	if (gesture) {
		record(std::move(next), gesture);
	}
}

void PcgEditor::drawPreview() {
	ImGui::SeparatorText("Point preview");
	if (mDocument.empty()) {
		return;
	}
	ImGui::Checkbox("Show output in scene", &mGraph->showScene);
	if (mGraph->pending) {
		ImGui::TextDisabled("Updating points...");
		return;
	}
	const auto& evaluation = mGraph->evaluation;
	if (!evaluation.succeeded()) {
		ImGui::TextDisabled("Resolve graph diagnostics to preview points.");
		return;
	}
	const auto node = std::ranges::find(evaluation.previews, mGraph->inputs->node, &PCG::NodePreview::nodeId);
	if (node != evaluation.previews.end()) {
		previewLabel(("Node " + std::to_string(node->nodeId)).c_str(), node->pointCount);
		pointPreview(node->points);
		return;
	}
	const auto& points = mGraph->allOutputPoints;
	previewLabel("All outputs", points.size());
	pointPreview(points);
}

void PcgEditor::drawScenePreview() {
	if (!mVisible || !mGraph->showScene || !mGraph->previewCurrent() || !mGraph->evaluation.succeeded()) {
		return;
	}
	auto* scene = editScene();
	if (!scene) {
		return;
	}
	const auto camera = scene->findRenderCamera();
	if (!camera) {
		return;
	}
	const auto& viewport = EditorRender::GlobalState;
	const auto* main = ImGui::GetMainViewport();
	ImVec2 origin = main->Pos;
	ImVec2 size = main->Size;
	auto* overlay = ImGui::GetBackgroundDrawList();
	if (viewport.mViewportMode) {
		auto* game = ImGui::FindWindowByName("Game");
		if (!game || !game->Active || game->Hidden || viewport.mViewportExtent.x <= 0 || viewport.mViewportExtent.y <= 0) {
			return;
		}
		origin = { viewport.mViewportOrigin.x, viewport.mViewportOrigin.y };
		size = { viewport.mViewportExtent.x, viewport.mViewportExtent.y };
		overlay = game->DrawList;
	}
	const auto& view = camera->getCamera();
	const auto viewProjection = view.getProjectionMatrix() * view.getViewMatrix();
	const auto& outputs = mGraph->evaluation.outputs;
	size_t count = 0;
	for (const auto& output : outputs) {
		count += output.points.size();
	}
	const size_t samples = std::min(count, PreviewPointLimit);
	overlay->PushClipRect(origin, { origin.x + size.x, origin.y + size.y });
	size_t offset = 0;
	size_t sample = 0;
	for (const auto& output : outputs) {
		while (sample < samples && sample * count / samples < offset + output.points.size()) {
			const auto& point = output.points[sample * count / samples - offset];
			++sample;
			const auto clip = viewProjection * MATH::Vector4f { point.x, point.y, point.z, 1.f };
			if (!(clip.w > 0.f && std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w && std::abs(clip.z) <= clip.w)) {
				continue;
			}
			const ImVec2 pixel { origin.x + (clip.x / clip.w + 1.f) * size.x * .5f, origin.y + (1.f - clip.y / clip.w) * size.y * .5f };
			// Two filled rectangles use eight vertices even with anti-aliasing.
			if (sizeof(ImDrawIdx) == 2 && !(overlay->Flags & ImDrawListFlags_AllowVtxOffset) && overlay->VtxBuffer.Size + 8 >= 65536) {
				overlay->PopClipRect();
				return;
			}
			overlay->AddRectFilled({ pixel.x - 4.f, pixel.y - 4.f }, { pixel.x + 4.f, pixel.y + 4.f }, IM_COL32(16, 32, 40, 230));
			overlay->AddRectFilled({ pixel.x - 3.f, pixel.y - 3.f }, { pixel.x + 3.f, pixel.y + 3.f }, IM_COL32(60, 240, 210, 255));
		}
		offset += output.points.size();
	}
	overlay->PopClipRect();
}

void PcgEditor::drawDiagnostics() {
	ImGui::SeparatorText("Diagnostics");
	if (mDocument.empty()) {
		return;
	}
	const auto& diagnostics = mGraph->evaluation.diagnostics;
	if (diagnostics.empty()) {
		const auto reason = bakeBlockReason();
		ImGui::TextWrapped("%s",
			reason.empty() ? "Ready. Bake creates a group in the scene. Undo or delete that group before baking this graph again." : reason.c_str());
		return;
	}
	for (size_t index = 0; index < diagnostics.size(); ++index) {
		const auto& diagnostic = diagnostics[index];
		ImGui::PushID(static_cast<int>(index));
		if (diagnostic.nodeId != 0) {
			const auto label = "Node " + std::to_string(diagnostic.nodeId);
			if (ImGui::SmallButton(label.c_str())) {
				mCanvas.selectNode(std::to_string(diagnostic.nodeId));
			}
			ImGui::SameLine();
		}
		ImGui::TextWrapped("%s", diagnostic.message.c_str());
		ImGui::PopID();
	}
}

void PcgEditor::registerView(UI::ViewHost& host) {
	mHost = &host;
	auto controller = std::make_shared<UI::Controller>();
	host.store.factories["pcg_editor"] = [controller] { return controller; };
	controller->properties["pcg.path"]
		= { UI::ValueType::String, [this] { return mPath; }, [this](const Json& value) { mPath = value.get<std::string>(); }, {} };
	controller->properties["pcg.title"] = { UI::ValueType::String,
		[this] {
			return mDocument.empty() ? std::string("Procedural Content Graph")
									 : (mDocument.path().empty() ? std::string("Untitled") : mDocument.path()) + (mDocument.dirty() ? " *" : "");
		},
		{}, {} };
	controller->properties["pcg.status"] = { UI::ValueType::String, [this] { return mStatus; }, {}, {} };
	controller->properties["pcg.editable"] = { UI::ValueType::Boolean, [this] { return editable(); }, {}, {} };
	controller->properties["pcg.canSave"] = { UI::ValueType::Boolean,
		[this] {
			return editable() && !mDocument.empty() && mGraph->graphErrors.empty()
				&& (PCG::requiresSurface(mGraph->graph) || mGraph->evaluation.succeeded());
		},
		{}, {} };
	controller->properties["pcg.canReload"] = { UI::ValueType::Boolean, [this] { return editable() && !mDocument.path().empty(); }, {}, {} };
	controller->properties["pcg.canUndo"] = { UI::ValueType::Boolean, [this] { return editable() && mDocument.canUndo(); }, {}, {} };
	controller->properties["pcg.canRedo"] = { UI::ValueType::Boolean, [this] { return editable() && mDocument.canRedo(); }, {}, {} };
	controller->properties["pcg.canBake"]
		= { UI::ValueType::Boolean, [this] { return editable() && !mDocument.empty() && bakeBlockReason().empty(); }, {}, {} };
	controller->commands["pcg.new"] = { {}, [this](const Json&) { requestNew({}); } };
	controller->commands["pcg.open"] = { {}, [this](const Json&) { requestOpen(mPath); } };
	controller->commands["pcg.reload"] = { {}, [this](const Json&) {
											  if (editable() && !mDocument.path().empty()) {
												  requestReplace([this, path = mDocument.path()] { load(path); });
											  }
										  } };
	controller->commands["pcg.save"] = { {}, [this](const Json&) { dispatch(ResourceAction::Save); } };
	controller->commands["pcg.saveAs"] = { {}, [this](const Json&) { dispatch(ResourceAction::SaveAs); } };
	controller->commands["pcg.undo"] = { {}, [this](const Json&) { dispatch(ResourceAction::Undo); } };
	controller->commands["pcg.redo"] = { {}, [this](const Json&) { dispatch(ResourceAction::Redo); } };
	controller->commands["pcg.bake"] = { {}, [this](const Json&) { bake(); } };
	host.registerWidget("pcg.canvas", [this](const UI::Node&, UI::Controller&) { drawCanvas(); });
	host.registerWidget("pcg.inspector", [this](const UI::Node&, UI::Controller&) { drawInspector(); });
	host.registerWidget("pcg.preview", [this](const UI::Node&, UI::Controller&) { drawPreview(); });
	host.registerWidget("pcg.diagnostics", [this](const UI::Node&, UI::Controller&) { drawDiagnostics(); });
	host.manageWindow(ViewPath);
}

void PcgEditor::draw() {
	if (mHost) {
		const auto found = mHost->store.windows.find(ViewPath);
		if (found != mHost->store.windows.end() && found->second.instance) {
			if (found->second.instance->open) {
				if (!mDocument.empty()) {
					evaluatePreview();
				}
				if (std::exchange(mGraph->focusRequested, false)) {
					ImGui::SetNextWindowFocus();
				}
				mHost->drawWindow(ViewPath);
			}
			mVisible = found->second.instance->open;
		}
	}
	drawDialogs();
	if (mVisible && !mDocument.empty()) {
		drawScenePreview();
	}
}
}
#endif
