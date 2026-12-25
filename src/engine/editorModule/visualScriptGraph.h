#pragma once

#if defined(USE_EDITOR) && USE_IKIGAI_SCRIPT && USE_JSON_VIEWS && !defined(OCULUS)
#include <map>
#include <nlohmann/json.hpp>
#include <serdepp/attribute/default.hpp>
#include <serdepp/serde.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace IKIGAI::EDITOR::VISUAL_SCRIPT {
enum class NodeKind { Event, Call, If };
enum class PortType { Flow, Boolean, Integer, Number, String, Object };

struct Literal {
	bool boolean = false;
	int integer = 0;
	float number = 0.0f;
	std::string text {};

	template <class Context> static constexpr auto serde(Context& context, Literal& value) {
		return serde::serde_struct(context, value)
			.field(&Literal::boolean, "Boolean", serde::attribute::default_ { false })
			.field(&Literal::integer, "Integer", serde::attribute::default_ { 0 })
			.field(&Literal::number, "Number", serde::attribute::default_ { 0.f })
			.field(&Literal::text, "Text", serde::attribute::default_ { std::string {} });
	}
};

struct Node {
	int id = 0;
	NodeKind kind = NodeKind::Event;
	std::string name {};
	float x = 0.0f;
	float y = 0.0f;
	std::map<std::string, Literal> defaults {};

	template <class Context> static constexpr auto serde(Context& context, Node& value) {
		return serde::serde_struct(context, value)
			.field(&Node::id, "Id")
			.field(&Node::kind, "Kind")
			.field(&Node::name, "Name")
			.field(&Node::x, "X")
			.field(&Node::y, "Y")
			.field(&Node::defaults, "Defaults", serde::attribute::default_ { std::map<std::string, Literal> {} });
	}
};

struct Link {
	int fromNode = 0;
	std::string fromPort {};
	int toNode = 0;
	std::string toPort {};

	bool operator==(const Link&) const = default;

	template <class Context> static constexpr auto serde(Context& context, Link& value) {
		return serde::serde_struct(context, value)
			.field(&Link::fromNode, "FromNode")
			.field(&Link::fromPort, "FromPort")
			.field(&Link::toNode, "ToNode")
			.field(&Link::toPort, "ToPort");
	}
};

struct Graph {
	int version = 1;
	std::vector<Node> nodes {};
	std::vector<Link> links {};

	template <class Context> static constexpr auto serde(Context& context, Graph& value) {
		return serde::serde_struct(context, value).field(&Graph::version, "Version").field(&Graph::nodes, "Nodes").field(&Graph::links, "Links");
	}
};

struct Port {
	std::string id {};
	std::string label {};
	PortType type = PortType::Flow;
	bool input = false;
};

struct NodeDescription {
	NodeKind kind = NodeKind::Event;
	std::string name {};
	std::string label {};
	std::vector<Port> ports {};
};

struct Diagnostic {
	int nodeId = 0;
	std::string message {};
};

struct Parameter {
	std::string name {};
	PortType type = PortType::Boolean;
	Literal fallback {};
};

struct SourceRange {
	int nodeId = 0;
	int startLine = 0;
	int endLine = 0;
};

struct Evaluation {
	std::string code {};
	std::vector<Diagnostic> diagnostics {};
	std::vector<SourceRange> sourceRanges {};

	bool succeeded() const {
		return diagnostics.empty();
	}
};

std::string_view portTypeName(PortType type);
const std::vector<NodeDescription>& palette();
const std::vector<Port>& ports(const Node& node);
std::vector<Parameter> parameters(const Graph& graph);
Graph readGraph(const nlohmann::json& json);
nlohmann::json writeGraph(const Graph& graph);
Graph makeExampleGraph();
int nextNodeId(const Graph& graph);
bool canConnect(const Graph& graph, const Link& link, std::string& reason);
Evaluation evaluate(const Graph& graph, std::string_view graphName = {});
}
#endif
