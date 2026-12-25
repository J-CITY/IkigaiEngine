#pragma once
#ifdef USE_EDITOR
#include "surfaceModule/surfaceSettings.h"
#include <atomic>
#include <cstdint>
#include <limits>
#include <nlohmann/json.hpp>
#include <serdepp/attribute/default.hpp>
#include <serdepp/serde.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace IKIGAI::EDITOR::PCG {
enum class NodeKind { Grid, NoiseFilter, DensityFilter, RandomTransform, Merge, Output, ProjectToSurface, SurfaceFilter };
std::string_view name(NodeKind kind);
bool hasInput(NodeKind kind);
bool hasOutput(NodeKind kind);

struct Node {
	uint32_t id = 0;
	NodeKind kind = NodeKind::Grid;
	float x = 0.f;
	float y = 0.f;
	uint32_t columns = 8;
	uint32_t rows = 8;
	float spacing = 2.f;
	float frequency = 0.22f;
	float threshold = 0.42f;
	float density = 0.85f;
	float jitter = 0.5f;
	float yaw = 180.f;
	float minScale = 0.8f;
	float maxScale = 1.2f;
	std::string prefabPath {};
	std::string modelPath {};
	float originX = 0.f;
	float originY = 0.f;
	float originZ = 0.f;
	float minHeight = std::numeric_limits<float>::lowest();
	float maxHeight = std::numeric_limits<float>::max();
	float maxSlope = 90.f;
	bool allowUnderwater = true;
	bool useFoliageDensity = false;
	std::vector<unsigned> layerIds {};

	template <class Context> static constexpr auto serde(Context& context, Node& value) {
		using Self = Node;
		auto descriptor = serde::serde_struct(context, value);
		descriptor.field(&Self::id, "Id")
			.field(&Self::kind, "Kind")
			.field(&Self::x, "X")
			.field(&Self::y, "Y")
			.field(&Self::columns, "Columns")
			.field(&Self::rows, "Rows")
			.field(&Self::spacing, "Spacing")
			.field(&Self::frequency, "Frequency")
			.field(&Self::threshold, "Threshold")
			.field(&Self::density, "Density")
			.field(&Self::jitter, "Jitter")
			.field(&Self::yaw, "Yaw")
			.field(&Self::minScale, "MinScale")
			.field(&Self::maxScale, "MaxScale")
			.field(&Self::prefabPath, "PrefabPath")
			.field(&Self::modelPath, "ModelPath")
			.field(&Self::originX, "OriginX", serde::attribute::default_ { 0.f })
			.field(&Self::originY, "OriginY", serde::attribute::default_ { 0.f })
			.field(&Self::originZ, "OriginZ", serde::attribute::default_ { 0.f });
		if (value.kind == NodeKind::SurfaceFilter) {
			descriptor.field(&Self::minHeight, "MinHeight")
				.field(&Self::maxHeight, "MaxHeight")
				.field(&Self::maxSlope, "MaxSlope")
				.field(&Self::allowUnderwater, "AllowUnderwater")
				.field(&Self::useFoliageDensity, "UseFoliageDensity")
				.field(&Self::layerIds, "LayerIds");
		}
	}
};

struct Link {
	uint32_t fromNode = 0;
	uint32_t toNode = 0;

	bool operator==(const Link&) const = default;

	template <class Context> static constexpr auto serde(Context& context, Link& value) {
		serde::serde_struct(context, value).field(&Link::fromNode, "FromNode").field(&Link::toNode, "ToNode");
	}
};

struct Graph {
	uint32_t version = 1;
	uint32_t seed = 1;
	std::vector<Node> nodes {};
	std::vector<Link> links {};

	template <class Context> static constexpr auto serde(Context& context, Graph& value) {
		serde::serde_struct(context, value)
			.field(&Graph::version, "Version")
			.field(&Graph::seed, "Seed")
			.field(&Graph::nodes, "Nodes")
			.field(&Graph::links, "Links");
	}
};

struct SurfaceSnapshot {
	SURFACE::Settings settings {};
	uint64_t revision = 0;
	MATH::Matrix4f world = MATH::Matrix4f::Identity;
};

struct Point {
	float x = 0.f;
	float y = 0.f;
	float z = 0.f;
	float yawDegrees = 0.f;
	float scale = 1.f;
	uint64_t key = 0;
	MATH::Vector3f worldNormal = { 0, 1, 0 };

	bool operator==(const Point&) const = default;
};

struct Output {
	uint32_t nodeId = 0;
	std::string prefabPath {};
	std::string modelPath {};
	std::vector<Point> points {};
};

struct Diagnostic {
	uint32_t nodeId = 0;
	std::string message {};
};

struct NodePreview {
	uint32_t nodeId = 0;
	size_t pointCount = 0;
	std::vector<Point> points {};
};

struct Evaluation {
	std::vector<Diagnostic> diagnostics {};
	std::vector<NodePreview> previews {};
	std::vector<Output> outputs {};
	bool usesSurface = false;
	bool succeeded() const;
};

// A draft can contain disconnected nodes. Evaluation reports missing inputs and outputs.
Graph readGraph(const nlohmann::json& json);
nlohmann::json writeGraph(const Graph& graph);
Graph makeExampleGraph();
uint32_t nextNodeId(const Graph& graph);
bool canConnect(const Graph& graph, const Link& link, std::string& reason);
bool requiresSurface(const Graph& graph);
// Validate a portable graph without binding a scene or sampling terrain.
std::vector<Diagnostic> validateGraph(const Graph& graph);
// Retains counts for all nodes and sample points for previewNode. Full output is always retained.
Evaluation evaluate(
	const Graph& graph, uint32_t previewNode = 0, const SurfaceSnapshot* surface = nullptr, const std::atomic_bool* cancellation = nullptr);
}
#endif
