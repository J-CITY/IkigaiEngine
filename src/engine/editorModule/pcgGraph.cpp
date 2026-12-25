#include "pcgGraph.h"
#ifdef USE_EDITOR
#include "surfaceModule/surfaceGenerator.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

namespace IKIGAI::EDITOR::PCG {
namespace {
	constexpr std::array kinds { NodeKind::Grid, NodeKind::NoiseFilter, NodeKind::DensityFilter, NodeKind::RandomTransform, NodeKind::Merge,
		NodeKind::Output, NodeKind::ProjectToSurface, NodeKind::SurfaceFilter };
	constexpr uint32_t surfaceVersion = 2;
	constexpr size_t maxNodes = 256;
	constexpr size_t maxLinks = 1024;
	constexpr size_t maxNodePoints = 16'384;
	constexpr size_t maxEvaluationPoints = 262'144;

	enum class ProjectionState { Unbound, Projected, Mixed, Stale };

	struct CompiledNode {
		const Node* descriptor = nullptr;
		std::vector<uint32_t> inputs {};
		std::vector<uint32_t> users {};
		size_t remainingInputs = 0;
		size_t remainingUsers = 0;
		ProjectionState projection = ProjectionState::Unbound;
	};

	bool isSurfaceNode(const Node& node) {
		return node.kind == NodeKind::ProjectToSurface || node.kind == NodeKind::SurfaceFilter;
	}

	bool supportedVersion(uint32_t version) {
		return version == 1 || version == surfaceVersion;
	}

	struct CompiledGraph {
		std::map<uint32_t, CompiledNode> nodes {};
		std::vector<uint32_t> order {};
		std::vector<Diagnostic> diagnostics {};
	};

	ProjectionState projectionState(const CompiledGraph& plan, const CompiledNode& node) {
		const auto& descriptor = *node.descriptor;
		if (descriptor.kind == NodeKind::ProjectToSurface) {
			return ProjectionState::Projected;
		}
		if (node.inputs.empty()) {
			return ProjectionState::Unbound;
		}
		// A mixed stream is valid for Output, but Surface Filter needs a sample on every branch.
		auto state = plan.nodes.at(node.inputs.front()).projection;
		for (const auto input : node.inputs) {
			const auto incoming = plan.nodes.at(input).projection;
			if (incoming == ProjectionState::Stale) {
				return incoming;
			}
			if (incoming != state) {
				state = ProjectionState::Mixed;
			}
		}
		if (descriptor.kind == NodeKind::RandomTransform && descriptor.jitter > 0.f && state != ProjectionState::Unbound) {
			return ProjectionState::Stale;
		}
		return state;
	}

	bool within(float value, float lower, float upper) {
		return std::isfinite(value) && lower <= value && value <= upper;
	}

	bool hasValidCanvasPosition(const Node& node) {
		return within(node.x, -100'000.f, 100'000.f) && within(node.y, -100'000.f, 100'000.f);
	}

	bool isResourcePath(std::string_view path) {
		if (path.empty()) {
			return true;
		}
		if (path.size() > 1024 || path.front() != '/' || path.find_first_of("\\:") != std::string_view::npos
			|| std::ranges::any_of(path, [](unsigned char c) { return c < 32 || c == 127; })) {
			return false;
		}
		path.remove_prefix(1);
		for (;;) {
			const auto separator = path.find('/');
			const auto part = path.substr(0, separator);
			if (part.empty() || part == "." || part == "..") {
				return false;
			}
			if (separator == std::string_view::npos) {
				return true;
			}
			path.remove_prefix(separator + 1);
		}
	}

	std::string validateNode(const Node& node) {
		if (!hasValidCanvasPosition(node)) {
			return "Canvas position must be finite and between -100000 and 100000.";
		}
		switch (node.kind) {
		case NodeKind::Grid:
			if (!node.columns || !node.rows || uint64_t(node.columns) * node.rows > maxNodePoints) {
				return "Grid dimensions must produce between 1 and 16384 points.";
			}
			if (!within(node.spacing, 0.001f, 10'000.f)) {
				return "Grid spacing must be between 0.001 and 10000.";
			}
			if (!within(node.originX, -1'000'000.f, 1'000'000.f) || !within(node.originY, -1'000'000.f, 1'000'000.f)
				|| !within(node.originZ, -1'000'000.f, 1'000'000.f)) {
				return "Grid origin coordinates must be between -1000000 and 1000000.";
			}
			break;
		case NodeKind::NoiseFilter:
			if (!within(node.frequency, 0.0001f, 128.f) || !within(node.threshold, 0.f, 1.f)) {
				return "Noise frequency must be between 0.0001 and 128. Threshold must be between 0 and 1.";
			}
			break;
		case NodeKind::DensityFilter:
			if (!within(node.density, 0.f, 1.f)) {
				return "Density must be between 0 and 1.";
			}
			break;
		case NodeKind::RandomTransform:
			if (!within(node.jitter, 0.f, 10'000.f) || !within(node.yaw, 0.f, 360.f) || !within(node.minScale, 0.001f, 100.f)
				|| !within(node.maxScale, node.minScale, 100.f)) {
				return "Jitter must be between 0 and 10000, yaw between 0 and 360 degrees, and 0.001 <= min scale <= max scale <= 100.";
			}
			break;
		case NodeKind::Output:
			if (!node.prefabPath.empty() && !node.modelPath.empty()) {
				return "Choose a prefab or a model for this output.";
			}
			if (!isResourcePath(node.prefabPath) || !isResourcePath(node.modelPath)) {
				return "Asset paths must be absolute VFS paths, for example /models/example.glb.";
			}
			break;
		case NodeKind::SurfaceFilter:
			if (!std::isfinite(node.minHeight) || !std::isfinite(node.maxHeight) || node.minHeight > node.maxHeight
				|| !within(node.maxSlope, 0.f, 90.f)) {
				return "Surface Filter needs an ordered, finite height range and a maximum slope between 0 and 90 degrees.";
			}
			if (node.layerIds.size() > 32 || std::ranges::find(node.layerIds, 0u) != node.layerIds.end()
				|| std::set<unsigned>(node.layerIds.begin(), node.layerIds.end()).size() != node.layerIds.size()) {
				return "Surface Filter supports up to 32 unique, nonzero coating IDs.";
			}
			break;
		case NodeKind::ProjectToSurface:
		case NodeKind::Merge:
			break;
		}
		return {};
	}

	CompiledGraph compile(const Graph& graph, bool validateForEvaluation) {
		CompiledGraph plan;
		auto& diagnostics = plan.diagnostics;
		if (!supportedVersion(graph.version)) {
			diagnostics.push_back({ 0, "Unsupported PCG graph version: " + std::to_string(graph.version) });
			return plan;
		}
		if (graph.nodes.size() > maxNodes || graph.links.size() > maxLinks) {
			diagnostics.push_back({ 0, "A graph supports up to 256 nodes and 1024 links." });
			return plan;
		}
		for (const auto& node : graph.nodes) {
			if (node.id == 0 || !plan.nodes.emplace(node.id, CompiledNode { &node }).second) {
				diagnostics.push_back({ node.id, "Node IDs must be unique and nonzero." });
			}
			if (std::ranges::find(kinds, node.kind) == kinds.end()) {
				diagnostics.push_back({ node.id, "Unknown node kind." });
			}
			else if (validateForEvaluation) {
				auto error = validateNode(node);
				if (!error.empty()) {
					diagnostics.push_back({ node.id, std::move(error) });
				}
			}
		}
		if (!diagnostics.empty()) {
			return plan;
		}
		std::set<std::pair<uint32_t, uint32_t>> connected;
		for (const auto [fromNode, toNode] : graph.links) {
			const auto source = plan.nodes.find(fromNode);
			const auto target = plan.nodes.find(toNode);
			if (source == plan.nodes.end() || target == plan.nodes.end()) {
				diagnostics.push_back({ target == plan.nodes.end() ? fromNode : toNode, "Link refers to a missing node." });
				continue;
			}
			auto& from = source->second;
			auto& to = target->second;
			if (!hasOutput(from.descriptor->kind) || !hasInput(to.descriptor->kind)) {
				diagnostics.push_back({ toNode, "Link must connect a Points output to a Points input." });
				continue;
			}
			if (!connected.emplace(fromNode, toNode).second) {
				diagnostics.push_back({ toNode, "This link already exists." });
				continue;
			}
			if (!to.inputs.empty() && to.descriptor->kind != NodeKind::Merge) {
				diagnostics.push_back({ toNode, "This node accepts one input. Use Merge to combine streams." });
				continue;
			}
			from.users.push_back(toNode);
			to.inputs.push_back(fromNode);
		}
		if (!diagnostics.empty()) {
			return plan;
		}
		std::set<uint32_t> ready;
		bool hasOutputNode = false;
		for (auto& [id, node] : plan.nodes) {
			hasOutputNode |= node.descriptor->kind == NodeKind::Output;
			node.remainingInputs = node.inputs.size();
			node.remainingUsers = node.users.size();
			std::ranges::sort(node.inputs);
			if (node.inputs.empty()) {
				if (validateForEvaluation && hasInput(node.descriptor->kind)) {
					diagnostics.push_back({ id, "Connect the Points input before generating." });
				}
				ready.insert(id);
			}
		}
		if (validateForEvaluation && !hasOutputNode) {
			diagnostics.push_back({ 0, "Add an Output node to generate scene content." });
		}
		while (!ready.empty()) {
			const auto id = *ready.begin();
			ready.erase(ready.begin());
			plan.order.push_back(id);
			auto& node = plan.nodes.at(id);
			const auto& descriptor = *node.descriptor;
			node.projection = projectionState(plan, node);
			if (validateForEvaluation && descriptor.kind == NodeKind::SurfaceFilter && node.projection != ProjectionState::Projected) {
				diagnostics.push_back({ id, "Surface Filter requires Project to Surface on every input path after the last position change." });
			}
			if (validateForEvaluation && descriptor.kind == NodeKind::Output && node.projection == ProjectionState::Stale) {
				diagnostics.push_back({ id, "Add Project to Surface after the last position change and before Output." });
			}
			for (const auto user : node.users) {
				if (--plan.nodes.at(user).remainingInputs == 0) {
					ready.insert(user);
				}
			}
		}
		if (plan.order.size() != plan.nodes.size()) {
			diagnostics.push_back({ 0, "PCG graph contains a cycle." });
		}
		return plan;
	}

	// Each draw depends on the graph seed, node ID, and point identity. Evaluation order and layout are independent.
	uint64_t mix(uint64_t value) {
		value += 0x9e3779b97f4a7c15ull;
		value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
		value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
		return value ^ (value >> 31);
	}

	float uniform01(uint64_t stream, uint64_t key, uint64_t lane = 0) {
		return static_cast<float>(mix(stream ^ mix(key) ^ mix(lane + 1)) >> 40) * 0x1p-24f;
	}

	float noise2D(const Point& point, float frequency, uint64_t stream) {
		const auto x = static_cast<double>(point.x) * frequency;
		const auto z = static_cast<double>(point.z) * frequency;
		const auto cellX = static_cast<int64_t>(std::floor(x));
		const auto cellZ = static_cast<int64_t>(std::floor(z));
		const auto sx = static_cast<float>(x - cellX);
		const auto sz = static_cast<float>(z - cellZ);
		const auto interpolateX = sx * sx * (3.f - 2.f * sx);
		const auto interpolateZ = sz * sz * (3.f - 2.f * sz);
		auto sample = [stream](int64_t ix, int64_t iz) {
			const auto key = static_cast<uint64_t>(ix) ^ mix(static_cast<uint64_t>(iz));
			return uniform01(stream, key);
		};
		const auto firstRow = std::lerp(sample(cellX, cellZ), sample(cellX + 1, cellZ), interpolateX);
		const auto secondRow = std::lerp(sample(cellX, cellZ + 1), sample(cellX + 1, cellZ + 1), interpolateX);
		return std::lerp(firstRow, secondRow, interpolateZ);
	}

	struct Candidate {
		Point point {};
		const SURFACE::Sample* sample = nullptr;
	};

	bool finite(const MATH::Vector3f& value) {
		return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
	}

	struct SurfaceBinding {
		const SURFACE::Settings& settings;
		MATH::Vector3f origin {};
		MATH::Matrix3f toWorld {};
		MATH::Matrix3f toLocal {};
		MATH::Matrix3f normalMatrix {};
		// Appending to a deque keeps sample addresses stable across branches and repeated projections.
		std::deque<SURFACE::Sample> samples {};

		explicit SurfaceBinding(const SurfaceSnapshot& surface)
			: settings(surface.settings) {
			settings.validate();
			const auto* m = surface.world.getData();
			if (!std::all_of(m, m + 16, [](float value) { return std::isfinite(value); }) || m[12] != 0.f || m[13] != 0.f || m[14] != 0.f
				|| m[15] != 1.f) {
				throw std::invalid_argument("Surface world transform must be finite and affine.");
			}
			// Invert the linear part separately. Matrix4f::Inverse substitutes identity for small determinants.
			origin = { m[3], m[7], m[11] };
			toWorld = MATH::Matrix3f { m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10] };
			const auto determinant = MATH::Matrix3f::Determinant(toWorld);
			if (!std::isfinite(determinant) || determinant == 0.f) {
				throw std::invalid_argument("Surface world transform is not invertible.");
			}
			toLocal = MATH::Matrix3f::Inverse(toWorld);
			if (!std::all_of(toLocal.getData(), toLocal.getData() + 9, [](float value) { return std::isfinite(value); })) {
				throw std::invalid_argument("Surface world transform has a non-finite inverse.");
			}
			normalMatrix = MATH::Matrix3f::Transpose(toLocal);
		}

		bool project(Candidate& candidate) {
			auto& point = candidate.point;
			const auto local = toLocal * (MATH::Vector3f { point.x, point.y, point.z } - origin);
			if (!finite(local)) {
				throw std::runtime_error("Surface projection produced non-finite local coordinates.");
			}
			if (!SURFACE::contains(settings, local.x, local.z)) {
				return false;
			}
			const auto& sample = samples.emplace_back(SURFACE::sample(settings, local.x, local.z, 0));
			const auto position = toWorld * sample.Position + origin;
			const auto normal = normalMatrix * sample.Normal;
			const float length = std::hypot(normal.x, normal.y, normal.z);
			if (!finite(position) || !std::isfinite(length) || length == 0.f || !std::isfinite(sample.Slope)) {
				throw std::runtime_error("Surface projection produced an invalid position or normal.");
			}
			point.x = position.x;
			point.y = position.y;
			point.z = position.z;
			point.worldNormal = { normal.x / length, normal.y / length, normal.z / length };
			candidate.sample = &sample;
			return true;
		}
	};

	SURFACE::PlacementRules bindRules(const Node& node, const SURFACE::Settings& settings) {
		SURFACE::PlacementRules rules;
		rules.MinHeight = node.minHeight;
		rules.MaxHeight = node.maxHeight;
		rules.MaxSlope = node.maxSlope;
		rules.AllowUnderwater = node.allowUnderwater;
		rules.UseFoliageDensity = node.useFoliageDensity;
		for (const auto id : node.layerIds) {
			rules.LayerIndices.push_back(settings.layerIndex(id));
		}
		return rules;
	}

	using PointStreams = std::map<uint32_t, std::vector<Candidate>>;

	void checkCancellation(const std::atomic_bool* cancellation) {
		if (cancellation && cancellation->load(std::memory_order_relaxed)) {
			throw std::runtime_error("PCG evaluation cancelled.");
		}
	}

	std::vector<Point> publicPoints(const std::vector<Candidate>& candidates) {
		std::vector<Point> points;
		points.reserve(candidates.size());
		for (const auto& candidate : candidates) {
			points.push_back(candidate.point);
		}
		return points;
	}

	std::vector<Candidate> executeNode(const CompiledNode& compiled, uint32_t seed, const PointStreams& streams, size_t remainingPoints,
		SurfaceBinding* surface, const std::atomic_bool* cancellation) {
		const auto& node = *compiled.descriptor;
		const auto stream = mix((uint64_t(seed) << 32) | node.id);
		std::vector<Candidate> points;
		auto reserve = [&](size_t count) {
			if (count > maxNodePoints || count > remainingPoints) {
				throw std::runtime_error("Point budget exceeded. Reduce the grid dimensions or split the graph into smaller graphs.");
			}
			points.reserve(count);
		};
		if (node.kind == NodeKind::Grid) {
			reserve(static_cast<size_t>(node.columns) * node.rows);
			const auto centerX = static_cast<float>(node.columns - 1) * 0.5f;
			const auto centerZ = static_cast<float>(node.rows - 1) * 0.5f;
			for (uint32_t row = 0; row < node.rows; ++row) {
				checkCancellation(cancellation);
				for (uint32_t column = 0; column < node.columns; ++column) {
					const auto key = (uint64_t(node.id) << 32) | (uint64_t(row) << 16) | column;
					points.push_back({ Point { node.originX + (static_cast<float>(column) - centerX) * node.spacing, node.originY,
						node.originZ + (static_cast<float>(row) - centerZ) * node.spacing, 0.f, 1.f, key } });
				}
			}
			return points;
		}
		if (node.kind == NodeKind::Merge) {
			size_t count = 0;
			for (const auto input : compiled.inputs) {
				count += streams.at(input).size();
			}
			reserve(count);
			for (const auto input : compiled.inputs) {
				const auto& source = streams.at(input);
				points.insert(points.end(), source.begin(), source.end());
			}
			return points;
		}
		const auto& source = streams.at(compiled.inputs.front());
		SURFACE::PlacementRules rules;
		if (node.kind == NodeKind::SurfaceFilter) {
			rules = bindRules(node, surface->settings);
		}
		for (auto candidate : source) {
			checkCancellation(cancellation);
			auto& point = candidate.point;
			switch (node.kind) {
			case NodeKind::NoiseFilter:
				if (std::abs(double(point.x) * node.frequency) >= 0x1p63 || std::abs(double(point.z) * node.frequency) >= 0x1p63) {
					throw std::runtime_error("Point is outside the supported noise coordinate range.");
				}
				if (noise2D(point, node.frequency, stream) < node.threshold) {
					continue;
				}
				break;
			case NodeKind::DensityFilter:
				if (uniform01(stream, point.key) >= node.density) {
					continue;
				}
				break;
			case NodeKind::RandomTransform:
				if (node.jitter > 0.f) {
					candidate.sample = nullptr;
					point.worldNormal = { 0, 1, 0 };
				}
				point.x += std::lerp(-node.jitter, node.jitter, uniform01(stream, point.key, 0));
				point.z += std::lerp(-node.jitter, node.jitter, uniform01(stream, point.key, 1));
				point.yawDegrees = std::remainder(point.yawDegrees + std::lerp(-node.yaw, node.yaw, uniform01(stream, point.key, 2)), 360.f);
				point.scale *= std::lerp(node.minScale, node.maxScale, uniform01(stream, point.key, 3));
				if (!std::isfinite(point.scale) || point.scale < 0.001f || point.scale > 10'000.f) {
					throw std::runtime_error("Combined point scale is outside the supported range (0.001 to 10000).");
				}
				break;
			case NodeKind::ProjectToSurface:
				if (!surface->project(candidate)) {
					continue;
				}
				break;
			case NodeKind::SurfaceFilter: {
				const auto weight = SURFACE::evaluatePlacement(surface->settings, *candidate.sample, rules);
				if (!weight.Allowed || uniform01(stream, point.key) >= weight.Weight) {
					continue;
				}
				break;
			}
			default:
				break;
			}
			if (points.size() == remainingPoints) {
				throw std::runtime_error("Point budget exceeded. Reduce the grid dimensions or split the graph into smaller graphs.");
			}
			points.push_back(candidate);
		}
		return points;
	}
}

std::string_view name(NodeKind kind) {
	switch (kind) {
	case NodeKind::Grid:
		return "Grid";
	case NodeKind::NoiseFilter:
		return "Noise Filter";
	case NodeKind::DensityFilter:
		return "Density Filter";
	case NodeKind::RandomTransform:
		return "Random Transform";
	case NodeKind::Merge:
		return "Merge";
	case NodeKind::Output:
		return "Output";
	case NodeKind::ProjectToSurface:
		return "Project to Surface";
	case NodeKind::SurfaceFilter:
		return "Surface Filter";
	}
	return "Unknown";
}

bool hasInput(NodeKind kind) {
	return kind != NodeKind::Grid;
}

bool hasOutput(NodeKind kind) {
	return kind != NodeKind::Output;
}

bool Evaluation::succeeded() const {
	return diagnostics.empty();
}

bool requiresSurface(const Graph& graph) {
	return std::ranges::any_of(graph.nodes, isSurfaceNode);
}

Graph readGraph(const nlohmann::json& json) {
	for (const auto& [field, limit] : { std::pair { "Nodes", maxNodes }, std::pair { "Links", maxLinks } }) {
		const auto items = json.find(field);
		if (items == json.end() || !items->is_array() || items->size() > limit) {
			throw std::invalid_argument(std::string(field) + " must be an array with at most " + std::to_string(limit) + " entries.");
		}
	}
	for (const auto& node : json.at("Nodes")) {
		if (node.contains("LayerIds") && (!node.at("LayerIds").is_array() || node.at("LayerIds").size() > 32)) {
			throw std::invalid_argument("LayerIds must be an array with at most 32 entries.");
		}
	}
	auto graph = DATA::readDescriptor<Graph>(json);
	if (!supportedVersion(graph.version)) {
		throw std::invalid_argument("Unsupported PCG graph version: " + std::to_string(graph.version));
	}
	std::set<uint32_t> ids;
	for (const auto& node : graph.nodes) {
		if (node.id == 0 || !ids.insert(node.id).second) {
			throw std::invalid_argument("Node IDs must be unique and nonzero. Invalid ID: " + std::to_string(node.id));
		}
		if (!hasValidCanvasPosition(node)) {
			throw std::invalid_argument("Canvas position must be finite and between -100000 and 100000. Node ID: " + std::to_string(node.id));
		}
		if (isSurfaceNode(node) && graph.version != surfaceVersion) {
			throw std::invalid_argument("Surface nodes require PCG graph version 2.");
		}
		if (node.kind == NodeKind::SurfaceFilter) {
			if (const auto error = validateNode(node); !error.empty()) {
				throw std::invalid_argument(error + " Node ID: " + std::to_string(node.id));
			}
		}
	}
	return graph;
}

nlohmann::json writeGraph(const Graph& graph) {
	if (!supportedVersion(graph.version)) {
		throw std::invalid_argument("Unsupported PCG graph version: " + std::to_string(graph.version));
	}
	auto json = serde::serialize<nlohmann::json>(graph);
	json["Version"] = requiresSurface(graph) ? surfaceVersion : 1u;
	for (auto& node : json["Nodes"]) {
		if (node.contains("LayerIds") && node["LayerIds"].is_null()) {
			node["LayerIds"] = nlohmann::json::array();
		}
	}
	if (graph.nodes.empty()) {
		json["Nodes"] = nlohmann::json::array();
	}
	if (graph.links.empty()) {
		json["Links"] = nlohmann::json::array();
	}
	return json;
}

Graph makeExampleGraph() {
	Graph graph;
	graph.nodes = { Node { 1, NodeKind::Grid, 16.f, 104.f }, Node { 2, NodeKind::NoiseFilter, 240.f, 104.f },
		Node { 3, NodeKind::DensityFilter, 464.f, 104.f }, Node { 4, NodeKind::RandomTransform, 688.f, 104.f },
		Node { 5, NodeKind::Output, 912.f, 104.f } };
	graph.nodes[3].minScale = 0.25f;
	graph.nodes[3].maxScale = 0.55f;
	graph.nodes.back().modelPath = "/models/render-smoke/cube.obj";
	graph.links = { { 1, 2 }, { 2, 3 }, { 3, 4 }, { 4, 5 } };
	return graph;
}

uint32_t nextNodeId(const Graph& graph) {
	// Find a fresh ID even when a hand-authored document already uses UINT32_MAX.
	const auto largest = std::ranges::max_element(graph.nodes, {}, &Node::id);
	if (largest == graph.nodes.end()) {
		return 1;
	}
	if (largest->id < std::numeric_limits<uint32_t>::max()) {
		return largest->id + 1;
	}
	uint32_t id = 1;
	while (std::ranges::find(graph.nodes, id, &Node::id) != graph.nodes.end()) {
		++id;
	}
	return id;
}

bool canConnect(const Graph& graph, const Link& link, std::string& reason) {
	auto draft = graph;
	draft.links.push_back(link);
	const auto plan = compile(draft, false);
	reason = plan.diagnostics.empty() ? std::string {} : plan.diagnostics.front().message;
	return reason.empty();
}

std::vector<Diagnostic> validateGraph(const Graph& graph) {
	return compile(graph, true).diagnostics;
}

Evaluation evaluate(const Graph& graph, uint32_t previewNode, const SurfaceSnapshot* surface, const std::atomic_bool* cancellation) {
	auto plan = compile(graph, true);
	Evaluation result;
	result.diagnostics = std::move(plan.diagnostics);
	if (!result.succeeded()) {
		return result;
	}
	PointStreams streams;
	std::optional<SurfaceBinding> binding;
	size_t remainingPoints = maxEvaluationPoints;
	for (const auto id : plan.order) {
		const auto& node = plan.nodes.at(id);
		try {
			checkCancellation(cancellation);
			if (isSurfaceNode(*node.descriptor) && !binding) {
				if (!surface) {
					throw std::invalid_argument("Select a Surface before generating.");
				}
				binding.emplace(*surface);
				result.usesSurface = true;
			}
			NodePreview preview { id };
			if (node.descriptor->kind == NodeKind::Output) {
				const auto& source = streams.at(node.inputs.front());
				if (source.size() > remainingPoints) {
					throw std::runtime_error("Point budget exceeded. Reduce the grid dimensions or split the graph into smaller graphs.");
				}
				preview.pointCount = source.size();
				result.outputs.push_back({ id, node.descriptor->prefabPath, node.descriptor->modelPath, publicPoints(source) });
				if (previewNode == id) {
					preview.points = result.outputs.back().points;
				}
			}
			else {
				auto points = executeNode(node, graph.seed, streams, remainingPoints, binding ? &*binding : nullptr, cancellation);
				preview.pointCount = points.size();
				if (previewNode == id) {
					preview.points = publicPoints(points);
				}
				if (node.remainingUsers) {
					streams.emplace(id, std::move(points));
				}
			}
			remainingPoints -= preview.pointCount;
			result.previews.push_back(std::move(preview));
			for (const auto input : node.inputs) {
				if (--plan.nodes.at(input).remainingUsers == 0) {
					streams.erase(input);
				}
			}
		} catch (const std::exception& error) {
			return { { Diagnostic { id, error.what() } }, {}, {} };
		}
	}
	return result;
}
}
#endif
