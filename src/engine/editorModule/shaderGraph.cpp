#include "shaderGraph.h"
#ifdef USE_EDITOR
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_set>

namespace IKIGAI::EDITOR::SHADER_GRAPH {
namespace {
	constexpr ValueType valueTypes[] = { ValueType::Float, ValueType::Vec2, ValueType::Vec3, ValueType::Vec4, ValueType::Texture2D };
	constexpr NodeKind nodeKinds[]
		= { NodeKind::Constant, NodeKind::Parameter, NodeKind::UV, NodeKind::SampleTexture, NodeKind::Add, NodeKind::Multiply, NodeKind::UnlitOutput,
			  NodeKind::PbrOutput, NodeKind::ExtractR, NodeKind::ExtractG, NodeKind::ExtractB, NodeKind::ExtractA, NodeKind::UnpackNormal };

	const Node* findNode(const Graph& graph, uint32_t id) {
		const auto found = std::ranges::find(graph.nodes, id, &Node::id);
		return found == graph.nodes.end() ? nullptr : &*found;
	}
}

std::string_view name(ValueType type) {
	switch (type) {
	case ValueType::Float:
		return "Float";
	case ValueType::Vec2:
		return "Vec2";
	case ValueType::Vec3:
		return "Vec3";
	case ValueType::Vec4:
		return "Vec4";
	case ValueType::Texture2D:
		return "Texture2D";
	}
	return "Unknown";
}

std::string_view name(NodeKind kind) {
	switch (kind) {
	case NodeKind::Constant:
		return "Constant";
	case NodeKind::Parameter:
		return "Parameter";
	case NodeKind::UV:
		return "UV";
	case NodeKind::SampleTexture:
		return "SampleTexture";
	case NodeKind::Add:
		return "Add";
	case NodeKind::Multiply:
		return "Multiply";
	case NodeKind::UnlitOutput:
		return "UnlitOutput";
	case NodeKind::PbrOutput:
		return "PbrOutput";
	case NodeKind::ExtractR:
		return "ExtractR";
	case NodeKind::ExtractG:
		return "ExtractG";
	case NodeKind::ExtractB:
		return "ExtractB";
	case NodeKind::ExtractA:
		return "ExtractA";
	case NodeKind::UnpackNormal:
		return "UnpackNormal";
	}
	return "Unknown";
}

void to_json(nlohmann::json& json, const ValueType& value) {
	json = name(value);
}
void to_json(nlohmann::json& json, const NodeKind& value) {
	json = name(value);
}
void from_json(const nlohmann::json& json, ValueType& value) {
	const auto identifier = json.get<std::string>();
	const auto found = std::ranges::find_if(valueTypes, [&](auto candidate) { return name(candidate) == identifier; });
	if (found == std::end(valueTypes)) {
		throw std::invalid_argument("Unknown shader graph value type: " + identifier);
	}
	value = *found;
}
void from_json(const nlohmann::json& json, NodeKind& value) {
	const auto identifier = json.get<std::string>();
	const auto found = std::ranges::find_if(nodeKinds, [&](auto candidate) { return name(candidate) == identifier; });
	if (found == std::end(nodeKinds)) {
		throw std::invalid_argument("Unknown shader graph node kind: " + identifier);
	}
	value = *found;
}

std::vector<Port> inputs(const Node& node) {
	switch (node.kind) {
	case NodeKind::SampleTexture:
		return { { 1, "Texture", ValueType::Texture2D }, { 2, "UV", ValueType::Vec2 } };
	case NodeKind::ExtractR:
	case NodeKind::ExtractG:
	case NodeKind::ExtractB:
	case NodeKind::ExtractA:
		return { { 1, "RGBA", ValueType::Vec4 } };
	case NodeKind::UnpackNormal:
		return { { 1, "Encoded Normal", ValueType::Vec3 } };
	case NodeKind::Add:
	case NodeKind::Multiply:
		return { { 1, "A", node.type }, { 2, "B", node.type } };
	case NodeKind::UnlitOutput:
		return { { 1, "Color", ValueType::Vec4 } };
	case NodeKind::PbrOutput:
		return { { 1, "Base Color", ValueType::Vec4 }, { 2, "Metallic", ValueType::Float }, { 3, "Roughness", ValueType::Float },
			{ 4, "Normal (tangent)", ValueType::Vec3 } };
	default:
		return {};
	}
}

std::vector<Port> outputs(const Node& node) {
	switch (node.kind) {
	case NodeKind::Constant:
	case NodeKind::Parameter:
	case NodeKind::Add:
	case NodeKind::Multiply:
		return { { 1, "Value", node.type } };
	case NodeKind::UV:
		return { { 1, "UV", ValueType::Vec2 } };
	case NodeKind::SampleTexture:
		return { { 1, "RGBA", ValueType::Vec4 } };
	case NodeKind::ExtractR:
	case NodeKind::ExtractG:
	case NodeKind::ExtractB:
	case NodeKind::ExtractA:
		return { { 1, "Channel", ValueType::Float } };
	case NodeKind::UnpackNormal:
		return { { 1, "Normal (tangent)", ValueType::Vec3 } };
	default:
		return {};
	}
}

bool compatible(ValueType source, ValueType destination) {
	if (source == destination) {
		return true;
	}
	if (source == ValueType::Texture2D || destination == ValueType::Texture2D) {
		return false;
	}
	return source == ValueType::Float || (source == ValueType::Vec3 && destination == ValueType::Vec4)
		|| (source == ValueType::Vec4 && destination == ValueType::Vec3);
}

bool canConnect(const Graph& graph, const Link& link, std::string& error) {
	error.clear();
	const auto* source = findNode(graph, link.fromNode);
	const auto* target = findNode(graph, link.toNode);
	if (!source || !target) {
		error = "Connection refers to a missing node";
		return false;
	}
	const auto sourcePorts = outputs(*source);
	const auto targetPorts = inputs(*target);
	const auto from = std::ranges::find(sourcePorts, link.fromPort, &Port::id);
	const auto to = std::ranges::find(targetPorts, link.toPort, &Port::id);
	if (from == sourcePorts.end() || to == targetPorts.end()) {
		error = "Connection refers to a missing port";
		return false;
	}
	if (!compatible(from->type, to->type)) {
		error = "Cannot connect " + std::string(name(from->type)) + " to " + std::string(name(to->type));
		return false;
	}
	for (const auto& existing : graph.links) {
		if (existing.toNode == link.toNode && existing.toPort == link.toPort) {
			error = "Input already has a connection";
			return false;
		}
	}
	// If the source is reachable downstream of the target, the new edge closes a cycle.
	std::vector<uint32_t> pending { link.toNode };
	std::unordered_set<uint32_t> seen;
	while (!pending.empty()) {
		const auto current = pending.back();
		pending.pop_back();
		if (current == link.fromNode) {
			error = "Connection would create a cycle";
			return false;
		}
		if (!seen.insert(current).second) {
			continue;
		}
		for (const auto& existing : graph.links) {
			if (existing.fromNode == current) {
				pending.push_back(existing.toNode);
			}
		}
	}
	return true;
}

Node makeNode(NodeKind kind, uint32_t id) {
	Node node {};
	node.id = id;
	node.kind = kind;
	if (kind == NodeKind::UV) {
		node.type = ValueType::Vec2;
	}
	if (kind == NodeKind::ExtractR || kind == NodeKind::ExtractG || kind == NodeKind::ExtractB || kind == NodeKind::ExtractA) {
		node.type = ValueType::Float;
	}
	if (kind == NodeKind::UnpackNormal) {
		node.type = ValueType::Vec3;
	}
	if (kind == NodeKind::Parameter) {
		node.name = "Parameter" + std::to_string(id);
	}
	return node;
}

Graph makeExampleGraph() {
	Graph graph {};
	auto texture = makeNode(NodeKind::Parameter, 1);
	texture.type = ValueType::Texture2D;
	texture.name = "Albedo";
	texture.texture = "/textures/render-smoke/white.texture";
	auto uv = makeNode(NodeKind::UV, 2);
	uv.y = 180;
	auto sampler = makeNode(NodeKind::SampleTexture, 3);
	sampler.x = 260;
	auto tint = makeNode(NodeKind::Parameter, 4);
	tint.name = "Tint";
	tint.value = { 0.24f, 0.65f, 0.9f, 1.f };
	tint.x = 260;
	tint.y = 200;
	auto multiply = makeNode(NodeKind::Multiply, 5);
	multiply.x = 520;
	multiply.y = 100;
	auto output = makeNode(NodeKind::UnlitOutput, 6);
	output.x = 780;
	output.y = 100;
	graph.nodes = { texture, uv, sampler, tint, multiply, output };
	graph.links = { { 1, 1, 3, 1 }, { 2, 1, 3, 2 }, { 3, 1, 5, 1 }, { 4, 1, 5, 2 }, { 5, 1, 6, 1 } };
	return graph;
}

uint32_t nextNodeId(const Graph& graph) {
	uint32_t latest = 0;
	for (const auto& node : graph.nodes) {
		latest = std::max(latest, node.id);
	}
	if (latest == std::numeric_limits<uint32_t>::max()) {
		throw std::overflow_error("Shader graph node IDs exhausted");
	}
	return latest + 1;
}

std::string serialize(const Graph& graph) {
	return serde::serialize<nlohmann::json>(graph).dump(2);
}
Graph deserialize(std::string_view json) {
	const auto document = nlohmann::json::parse(json);
	const auto checkId = [](const nlohmann::json& object, const char* field) {
		const auto& value = object.at(field);
		if (!value.is_number_integer() || (!value.is_number_unsigned() && value.get<int64_t>() < 0)
			|| value.get<uint64_t>() > std::numeric_limits<uint32_t>::max()) {
			throw std::invalid_argument(std::string(field) + " must be an unsigned 32-bit integer");
		}
	};
	const auto checkNumber = [](const nlohmann::json& object, const char* field) {
		const auto& value = object.at(field);
		if (!value.is_number() || !std::isfinite(value.get<float>())) {
			throw std::invalid_argument(std::string(field) + " must be a finite float");
		}
	};
	checkId(document, "Version");
	const auto& nodes = document.at("Nodes");
	const auto& links = document.at("Links");
	if (!nodes.is_array() || !links.is_array()) {
		throw std::invalid_argument("Shader graph Nodes and Links must be arrays");
	}
	for (const auto& node : nodes) {
		checkId(node, "Id");
		checkNumber(node, "X");
		checkNumber(node, "Y");
		for (const auto* component : { "X", "Y", "Z", "W" }) {
			checkNumber(node.at("Value"), component);
		}
	}
	for (const auto& link : links) {
		for (const auto* field : { "FromNode", "FromPort", "ToNode", "ToPort" }) {
			checkId(link, field);
		}
	}
	auto graph = serde::deserialize<Graph>(nlohmann::json(document));
	if (graph.version != 1) {
		throw std::invalid_argument("Unsupported shader graph version: " + std::to_string(graph.version));
	}
	std::unordered_set<uint32_t> ids;
	for (const auto& node : graph.nodes) {
		if (!node.id || !ids.insert(node.id).second) {
			throw std::invalid_argument("Invalid or duplicate shader graph node ID: " + std::to_string(node.id));
		}
	}
	return graph;
}

bool CompileResult::succeeded() const {
	return diagnostics.empty() && !vertexSource.empty() && !fragmentSource.empty();
}
}
#endif
