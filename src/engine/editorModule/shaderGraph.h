#pragma once
#ifdef USE_EDITOR
#include "renderModule/backends/interface/resourceStruct.h"
#include <cstdint>
#include <string_view>

namespace IKIGAI::EDITOR::SHADER_GRAPH {
enum class ValueType { Float, Vec2, Vec3, Vec4, Texture2D };
enum class NodeKind {
	Constant,
	Parameter,
	UV,
	SampleTexture,
	Add,
	Multiply,
	UnlitOutput,
	PbrOutput,
	ExtractR,
	ExtractG,
	ExtractB,
	ExtractA,
	UnpackNormal
};
std::string_view name(ValueType type);
std::string_view name(NodeKind kind);
void to_json(nlohmann::json& json, const ValueType& value);
void from_json(const nlohmann::json& json, ValueType& value);
void to_json(nlohmann::json& json, const NodeKind& value);
void from_json(const nlohmann::json& json, NodeKind& value);

struct Node {
	uint32_t id = 0;
	NodeKind kind = NodeKind::Constant;
	ValueType type = ValueType::Vec4;
	std::string name;
	MATH::Vector4f value { 1, 1, 1, 1 };
	std::string texture;
	float x = 0;
	float y = 0;

	template <class Context> static constexpr auto serde(Context& context, Node& value) {
		using Self = Node;
		serde::serde_struct(context, value)
			.field(&Self::id, "Id")
			.field(&Self::kind, "Kind")
			.field(&Self::type, "Type")
			.field(&Self::name, "Name")
			.field(&Self::value, "Value")
			.field(&Self::texture, "Texture")
			.field(&Self::x, "X")
			.field(&Self::y, "Y");
	}
};

struct Link {
	uint32_t fromNode = 0;
	uint32_t fromPort = 0;
	uint32_t toNode = 0;
	uint32_t toPort = 0;

	template <class Context> static constexpr auto serde(Context& context, Link& value) {
		using Self = Link;
		serde::serde_struct(context, value)
			.field(&Self::fromNode, "FromNode")
			.field(&Self::fromPort, "FromPort")
			.field(&Self::toNode, "ToNode")
			.field(&Self::toPort, "ToPort");
	}
};

struct Graph {
	uint32_t version = 1;
	std::vector<Node> nodes;
	std::vector<Link> links;

	template <class Context> static constexpr auto serde(Context& context, Graph& value) {
		using Self = Graph;
		serde::serde_struct(context, value).field(&Self::version, "Version").field(&Self::nodes, "Nodes").field(&Self::links, "Links");
	}
};

struct Port {
	uint32_t id = 0;
	std::string name;
	ValueType type = ValueType::Float;
};

struct Diagnostic {
	uint32_t nodeId = 0;
	std::string message;
};

struct CompileResult {
	std::vector<Diagnostic> diagnostics;
	std::string vertexSource;
	std::string fragmentSource;
	std::map<uint32_t, uint32_t> fragmentNodeLines;
	RENDER::MaterialResource material;
	bool succeeded() const;
};

std::vector<Port> inputs(const Node& node);
std::vector<Port> outputs(const Node& node);
bool compatible(ValueType source, ValueType destination);
bool canConnect(const Graph& graph, const Link& link, std::string& error);
Node makeNode(NodeKind kind, uint32_t id);
Graph makeExampleGraph();
uint32_t nextNodeId(const Graph& graph);
std::string serialize(const Graph& graph);
Graph deserialize(std::string_view json);
CompileResult compile(const Graph& graph);
}
#endif
