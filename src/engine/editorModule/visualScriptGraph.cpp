#include "visualScriptGraph.h"

#if defined(USE_EDITOR) && USE_IKIGAI_SCRIPT && USE_JSON_VIEWS && !defined(OCULUS)
#include "coreModule/scripting/scriptApiRegistry.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include <Library/ikigaiScript.h>
#include <VisualEditor/Core/GraphContext.hpp>
#include <VisualEditor/Visitors/CodeGenerator.hpp>
#include <VisualEditor/Visitors/GraphValidator.hpp>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>

namespace IKIGAI::EDITOR::VISUAL_SCRIPT {
namespace {
	using SCRIPTING::ScriptApiType;
	constexpr std::size_t MaxNodes = 256;
	constexpr std::size_t MaxLinks = 1024;
	constexpr std::size_t MaxLiteralLength = 4096;
	constexpr std::size_t MaxGeneratedSize = 512 * 1024;
	constexpr float MaxCanvasCoordinate = 1000000.f;

	PortType portType(ScriptApiType type) {
		switch (type) {
		case ScriptApiType::Boolean:
			return PortType::Boolean;
		case ScriptApiType::Integer:
			return PortType::Integer;
		case ScriptApiType::Number:
			return PortType::Number;
		case ScriptApiType::String:
			return PortType::String;
		case ScriptApiType::Object:
			return PortType::Object;
		case ScriptApiType::Void:
			break;
		}
		throw std::logic_error("Void cannot be used as a data port");
	}

	bool identifier(std::string_view name) {
		const auto first
			= [](char character) { return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || character == '_'; };
		return !name.empty() && first(name.front()) && std::ranges::all_of(name, [first](char c) { return first(c) || (c >= '0' && c <= '9'); });
	}

	NodeDescription callDescription(std::string name, std::vector<SCRIPTING::ScriptApiParameter> arguments, ScriptApiType result, bool pure) {
		NodeDescription description { NodeKind::Call, name, name, {} };
		if (!pure) {
			description.ports.push_back({ "in", "In", PortType::Flow, true });
			description.ports.push_back({ "out", "Next", PortType::Flow });
		}
		for (const auto& argument : arguments) {
			description.ports.push_back({ "arg:" + argument.name, argument.name, portType(argument.type), true });
		}
		if (result != ScriptApiType::Void) {
			description.ports.push_back({ "result", "Result", portType(result) });
		}
		return description;
	}

	const NodeDescription* findDescription(const Node& node) {
		const auto& descriptions = palette();
		const auto found
			= std::ranges::find_if(descriptions, [&](const NodeDescription& value) { return value.kind == node.kind && value.name == node.name; });
		return found == descriptions.end() ? nullptr : &*found;
	}

	const Port* findPort(const Node& node, const std::string& id, bool input) {
		const auto& list = ports(node);
		const auto found = std::ranges::find_if(list, [&](const Port& port) { return port.id == id && port.input == input; });
		return found == list.end() ? nullptr : &*found;
	}

	Literal defaultValue(const Node& node, const std::string& port) {
		const auto found = node.defaults.find(port);
		return found == node.defaults.end() ? Literal {} : found->second;
	}

	std::optional<Parameter> namedParameter(const Node& node) {
		if (node.kind != NodeKind::Call || (node.name != "parameterBool" && node.name != "parameterNumber" && node.name != "parameterString")) {
			return {};
		}
		const auto name = defaultValue(node, "arg:name").text;
		const auto* fallback = findPort(node, "arg:fallback", true);
		if (name.empty() || !fallback) {
			return {};
		}
		return Parameter { name, fallback->type, defaultValue(node, "arg:fallback") };
	}

	using Endpoint = std::pair<int, std::string>;
	struct Wiring {
		std::map<int, const Node*> nodes {};
		std::map<Endpoint, const Link*> inputs {};
		std::map<Endpoint, const Link*> flowOutputs {};
		std::map<int, std::set<int>> outgoing {};
		std::vector<Diagnostic> diagnostics {};

		const Link* input(const Node& node, const std::string& port) const {
			const auto found = inputs.find({ node.id, port });
			return found == inputs.end() ? nullptr : found->second;
		}

		const Node* flowTarget(const Node& node, const std::string& port) const {
			const auto found = flowOutputs.find({ node.id, port });
			return found == flowOutputs.end() ? nullptr : nodes.at(found->second->toNode);
		}
	};

	bool validCoordinates(const Node& node) {
		return std::isfinite(node.x) && std::isfinite(node.y) && std::abs(node.x) <= MaxCanvasCoordinate && std::abs(node.y) <= MaxCanvasCoordinate;
	}

	Wiring wire(const Graph& graph) {
		Wiring result;
		if (graph.version != 1 || graph.nodes.size() > MaxNodes || graph.links.size() > MaxLinks) {
			result.diagnostics.push_back({ 0, "Unsupported visual script version or graph size" });
			return result;
		}
		std::set<std::string> events;
		for (const auto& node : graph.nodes) {
			if (node.id <= 0 || !result.nodes.emplace(node.id, &node).second) {
				result.diagnostics.push_back({ node.id, "Node IDs must be positive and unique" });
			}
			if (!findDescription(node)) {
				result.diagnostics.push_back({ node.id, "Unknown node: " + node.name });
			}
			if (!validCoordinates(node)) {
				result.diagnostics.push_back({ node.id, "Invalid node coordinates" });
			}
			if (node.kind == NodeKind::Event && !events.insert(node.name).second) {
				result.diagnostics.push_back({ node.id, "This event is already present: " + node.name });
			}
		}
		for (const auto& link : graph.links) {
			const auto from = result.nodes.find(link.fromNode);
			const auto to = result.nodes.find(link.toNode);
			const auto* source = from == result.nodes.end() ? nullptr : findPort(*from->second, link.fromPort, false);
			const auto* target = to == result.nodes.end() ? nullptr : findPort(*to->second, link.toPort, true);
			if (!source || !target) {
				result.diagnostics.push_back({ link.toNode, "Link references a missing or incorrectly directed port" });
				continue;
			}
			if (source->type != target->type) {
				result.diagnostics.push_back({ link.toNode, "Types do not match on " + target->label });
				continue;
			}
			if (!result.inputs.emplace(Endpoint { link.toNode, link.toPort }, &link).second) {
				result.diagnostics.push_back({ link.toNode, "Input already has a connection: " + target->label });
				continue;
			}
			if (source->type == PortType::Flow && !result.flowOutputs.emplace(Endpoint { link.fromNode, link.fromPort }, &link).second) {
				result.diagnostics.push_back({ link.fromNode, "Execution output already has a connection: " + source->label });
			}
			result.outgoing[link.fromNode].insert(link.toNode);
		}
		std::set<int> active;
		std::set<int> visited;
		const auto visit = [&](auto&& self, int node) -> void {
			if (active.contains(node)) {
				result.diagnostics.push_back({ node, "Visual script connections contain a cycle" });
				return;
			}
			if (!visited.insert(node).second) {
				return;
			}
			active.insert(node);
			for (const auto next : result.outgoing[node]) {
				self(self, next);
			}
			active.erase(node);
		};
		for (const auto& [id, node] : result.nodes) {
			visit(visit, id);
		}
		return result;
	}

	void checkDefaults(const Node& node, std::vector<Diagnostic>& diagnostics) {
		for (const auto& [name, value] : node.defaults) {
			const auto* port = findPort(node, name, true);
			if (!port || port->type == PortType::Flow || port->type == PortType::Object) {
				diagnostics.push_back({ node.id, "No editable default for input " + name });
			}
			if (!std::isfinite(value.number)) {
				diagnostics.push_back({ node.id, "Numeric default must be finite" });
			}
			if (value.text.size() > MaxLiteralLength) {
				diagnostics.push_back({ node.id, "String default exceeds 4096 bytes" });
			}
		}
	}

	void checkExecution(const Graph& graph, const Wiring& wiring, std::vector<Diagnostic>& diagnostics) {
		std::set<int> reached;
		const auto checkData = [&](auto&& self, const Node& node, int owner, const std::set<int>& available, std::set<int>& checked) -> void {
			if (!checked.insert(node.id).second) {
				return;
			}
			for (const auto& port : ports(node)) {
				if (!port.input || port.type == PortType::Flow) {
					continue;
				}
				if (const auto* link = wiring.input(node, port.id)) {
					const auto& producer = *wiring.nodes.at(link->fromNode);
					if (producer.kind == NodeKind::Event) {
						if (producer.id != owner) {
							diagnostics.push_back({ node.id, "Event parameter is unavailable in this handler: " + producer.name });
						}
					}
					else if (findPort(producer, "in", true)) {
						if (!available.contains(producer.id)) {
							diagnostics.push_back({ node.id, "Result must come from an earlier call in this event and scope: " + producer.name });
						}
					}
					else {
						self(self, producer, owner, available, checked);
					}
				}
			}
		};
		const auto checkFlow = [&](auto&& self, const Node* node, int owner, std::set<int> available) -> void {
			for (; node; node = wiring.flowTarget(*node, "out")) {
				reached.insert(node->id);
				// Pure expressions are re-evaluated at each use, in that use's scope.
				std::set<int> checked;
				checkData(checkData, *node, owner, available, checked);
				if (node->kind == NodeKind::If) {
					self(self, wiring.flowTarget(*node, "true"), owner, available);
					self(self, wiring.flowTarget(*node, "false"), owner, available);
				}
				else if (node->kind == NodeKind::Call) {
					available.insert(node->id);
				}
			}
		};
		for (const auto& node : graph.nodes) {
			if (node.kind == NodeKind::Event) {
				checkFlow(checkFlow, wiring.flowTarget(node, "out"), node.id, {});
			}
		}
		for (const auto& node : graph.nodes) {
			if (findPort(node, "in", true) && !reached.contains(node.id)) {
				diagnostics.push_back({ node.id, "Connect the execution input to an event" });
			}
		}
	}

	std::string quote(std::string_view value) {
		// IkigaiScript decodes Unicode escapes before parsing interpolation. A
		// literal '{' must be a separate char operand to stay outside that scan.
		std::string result = "(\"";
		constexpr std::string_view Hex = "0123456789abcdef";
		for (const auto character : value) {
			const auto byte = static_cast<unsigned char>(character);
			if (character == '{') {
				result += "\" + '{' + \"";
			}
			else if (character == '\\' || character == '"' || byte < 32 || byte == 127) {
				result += "\\u{";
				result += Hex[byte >> 4];
				result += Hex[byte & 15];
				result += '}';
			}
			else {
				result += character;
			}
		}
		result += "\")";
		return result;
	}

	std::string literalCode(const Literal& literal, PortType type) {
		switch (type) {
		case PortType::Boolean:
			return literal.boolean ? "true" : "false";
		case PortType::Integer:
			return std::to_string(literal.integer);
		case PortType::Number: {
			std::ostringstream stream;
			stream.imbue(std::locale::classic());
			stream << std::setprecision(std::numeric_limits<float>::max_digits10) << literal.number;
			auto value = stream.str();
			if (value.find_first_of(".eE") == std::string::npos) {
				value += ".0";
			}
			return value;
		}
		case PortType::String:
			return quote(literal.text);
		case PortType::Object:
			return "owner";
		case PortType::Flow:
			break;
		}
		throw std::logic_error("Flow ports cannot have literals");
	}

	Visual::PinType pinType(PortType type) {
		switch (type) {
		case PortType::Boolean:
			return Visual::PinType::Bool;
		case PortType::Integer:
			return Visual::PinType::Int;
		case PortType::Number:
			return Visual::PinType::Float;
		case PortType::String:
			return Visual::PinType::String;
		case PortType::Object:
			return Visual::PinType::Object;
		case PortType::Flow:
			return Visual::PinType::Flow;
		}
		throw std::logic_error("Invalid port type");
	}

	void markExecution(Visual::CodeEmitter& emitter, int nodeId) {
		// This IkigaiScript parser attaches the source ID to variable
		// declarations but does not preserve it on a bare call statement.
		emitter.emitDecorator(nodeId);
		emitter.emitRaw("var __ikg_debug_" + std::to_string(nodeId) + " = 0;\n");
	}

	std::string callResultName(int nodeId) {
		return "__ikg_result_" + std::to_string(nodeId);
	}

	class EventBody final : public Visual::VariableNode {
	public:
		EventBody(Visual::Id internalId, int eventId, Visual::GraphContext& context)
			: Visual::VariableNode(internalId, "Event body", {})
			, mEventId(eventId)
			, mContext(context) { }

		void accept(Visual::Visitor& visitor) override {
			auto* generator = dynamic_cast<Visual::CodeGenerator*>(&visitor);
			if (!generator) {
				Visual::VariableNode::accept(visitor);
				return;
			}
			markExecution(generator->emitter, mEventId);
			if (const auto next = mContext.getNextNodeByPin(*outputs.front())) {
				next->accept(visitor);
			}
		}

	private:
		int mEventId = 0;
		Visual::GraphContext& mContext;
	};

	class CallNode final : public Visual::StdFunCall {
	public:
		CallNode(Visual::Id id, const std::string& name, Visual::GraphContext& context, bool pure, bool saveResult)
			: Visual::StdFunCall(id, name)
			, mContext(context)
			, mPure(pure)
			, mSaveResult(saveResult) { }

		void accept(Visual::Visitor& visitor) override {
			auto* generator = dynamic_cast<Visual::CodeGenerator*>(&visitor);
			if (!generator) {
				Visual::StdFunCall::accept(visitor);
				return;
			}
			auto& emitter = generator->emitter;
			if (emitter.code.size() > MaxGeneratedSize) {
				throw std::runtime_error("Generated script exceeds 512 KiB");
			}
			const auto line = emitter.currentLine;
			if (!mPure) {
				if (mSaveResult) {
					emitter.emitDecorator(id);
					emitter.emitRaw("var " + callResultName(id) + " = ");
				}
				else {
					markExecution(emitter, id);
				}
			}
			emitter.emitRaw(funName);
			emitter.emitRaw("(");
			for (std::size_t index = mPure ? 0 : 1; index < inputs.size(); ++index) {
				if (index > (mPure ? 0U : 1U)) {
					emitter.emitRaw(", ");
				}
				if (const auto argument = mContext.getNextNodeByPin(*inputs[index])) {
					argument->accept(visitor);
				}
			}
			emitter.emitRaw(")");
			if (mPure) {
				emitter.map.add(id, line, emitter.currentLine, type);
				return;
			}
			emitter.endToken();
			emitter.endNode(id, type, line);
			if (const auto next = mContext.getNextNodeByPin(*outputs.front())) {
				next->accept(visitor);
			}
		}

	private:
		Visual::GraphContext& mContext;
		bool mPure = false;
		bool mSaveResult = false;
	};

	class VisualModel {
	public:
		VisualModel(const Graph& graph, const Wiring& wiring) {
			context.startNode = context.createNode<Visual::StartNode>(nextId());
			addPin(*context.startNode, { "out", "Start", PortType::Flow });
			std::set<int> usedResults;
			for (const auto& link : graph.links) {
				if (link.fromPort == "result") {
					usedResults.insert(link.fromNode);
				}
			}
			for (const auto& node : graph.nodes) {
				createNode(node, usedResults.contains(node.id));
			}
			for (const auto& link : graph.links) {
				connect(mPorts.at({ link.fromNode, link.fromPort }), mPorts.at({ link.toNode, link.toPort }));
			}
			for (const auto& node : graph.nodes) {
				for (const auto& port : ports(node)) {
					if (port.input && port.type != PortType::Flow && !wiring.input(node, port.id)) {
						const auto id = nextId();
						auto literal = context.createNode<Visual::VariableNode>(id, "Default", literalCode(defaultValue(node, port.id), port.type));
						const auto result = addPin(*literal, { "result", "Result", port.type });
						connect(result, mPorts.at({ node.id, port.id }));
					}
				}
			}
		}

		Visual::GraphContext context {};

	private:
		int mInternalId = 0;
		int mNextPinId = 0;
		std::map<Endpoint, Visual::PinPtr> mPorts {};

		int nextId() {
			return --mInternalId;
		}

		Visual::PinPtr addPin(Visual::Node& node, const Port& port) {
			// FunNode emits its arguments in the order of their pin IDs.
			return context.createPin(
				++mNextPinId, port.label, { pinType(port.type) }, &node, port.input ? Visual::PinKind::Input : Visual::PinKind::Output);
		}

		void connect(const Visual::PinPtr& from, const Visual::PinPtr& to) {
			context.createLink(nextId(), from->id, to->id);
		}

		void createNode(const Node& node, bool usedResult) {
			Visual::NodePtr visual;
			const bool flowCall = node.kind == NodeKind::Call && findPort(node, "in", true);
			if (node.kind == NodeKind::Event) {
				auto event = context.createNode<Visual::FunNode>(node.id, node.name);
				event->funName = node.name;
				context.registerFunctionCall(event);
				visual = event;
			}
			else if (node.kind == NodeKind::If) {
				visual = context.createNode<Visual::Node>(node.id, node.name, Visual::NodeType::If);
			}
			else {
				visual = context.createNode<CallNode>(node.id, node.name, context, !flowCall, usedResult);
			}
			visual->layoutPosition = { node.x, node.y };
			for (const auto& port : ports(node)) {
				if (node.kind == NodeKind::Event && port.type != PortType::Flow) {
					auto event = std::static_pointer_cast<Visual::FunNode>(visual);
					const auto parameter = addPin(*event, port);
					event->inputVars[parameter->id] = { port.id, { pinType(port.type) } };
					auto expression = context.createNode<Visual::VariableNode>(nextId(), "Event parameter", port.id);
					mPorts.emplace(Endpoint { node.id, port.id }, addPin(*expression, port));
				}
				else if (node.kind == NodeKind::Event) {
					auto body = context.createNode<EventBody>(nextId(), node.id, context);
					connect(addPin(*visual, port), addPin(*body, { "in", "Event", PortType::Flow, true }));
					mPorts.emplace(Endpoint { node.id, port.id }, addPin(*body, port));
				}
				else if (flowCall && port.id == "result") {
					auto expression = context.createNode<Visual::VariableNode>(nextId(), "Call result", callResultName(node.id));
					mPorts.emplace(Endpoint { node.id, port.id }, addPin(*expression, port));
				}
				else {
					mPorts.emplace(Endpoint { node.id, port.id }, addPin(*visual, port));
				}
			}
		}
	};
}

std::string_view portTypeName(PortType type) {
	switch (type) {
	case PortType::Flow:
		return "Flow";
	case PortType::Boolean:
		return "Boolean";
	case PortType::Integer:
		return "Integer";
	case PortType::Number:
		return "Number";
	case PortType::String:
		return "String";
	case PortType::Object:
		return "Object";
	}
	return "Unknown";
}

const std::vector<NodeDescription>& palette() {
	static const auto descriptions = [] {
		std::vector<NodeDescription> result;
		for (const auto* name :
			{ "OnInitialize", "OnAwake", "OnStart", "OnEnable", "OnDisable", "OnDestroy", "OnUpdate", "OnFixedUpdate", "OnTriggerEnter",
			"OnTriggerStay", "OnTriggerExit", "OnAnimationEvent", "OnTimelineEvent", "OnUIEvent", "OnLateUpdate", "OnReload", "OnPrefabSpawned" }) {
			auto& event = result.emplace_back(NodeDescription { NodeKind::Event, name, name, { { "out", "Then", PortType::Flow } } });
			if (event.name == "OnUpdate" || event.name == "OnFixedUpdate" || event.name == "OnLateUpdate") {
				event.ports.push_back({ "dt", "Delta time", PortType::Number });
			}
			else if (event.name == "OnTimelineEvent" || event.name == "OnUIEvent") {
				event.ports.push_back({ "name", "Name", PortType::String });
			}
			else if (event.name.starts_with("OnTrigger")) {
				event.ports.push_back({ "other", "Other object ID", PortType::Integer });
			}
			else if (event.name == "OnPrefabSpawned") {
				event.ports.push_back({ "id", "Spawned object ID", PortType::Integer });
			}
			else if (event.name == "OnAnimationEvent") {
				event.ports.insert(event.ports.end(),
					{ { "name", "Name", PortType::String }, { "clip", "Clip", PortType::String }, { "timeSeconds", "Time", PortType::Number },
					{ "phase", "Phase", PortType::Integer }, { "value", "Value", PortType::Number }, { "text", "Text", PortType::String } });
			}
		}
		result.push_back({ NodeKind::If, "If", "If",
			{ { "in", "In", PortType::Flow, true }, { "condition", "Condition", PortType::Boolean, true }, { "true", "True", PortType::Flow },
			{ "false", "False", PortType::Flow }, { "out", "Then", PortType::Flow } } });
		for (const auto& [name, type] : { std::pair { "parameterNumber", ScriptApiType::Number },
			 std::pair { "parameterString", ScriptApiType::String }, std::pair { "parameterBool", ScriptApiType::Boolean } }) {
			result.push_back(callDescription(name, { { "name", ScriptApiType::String }, { "fallback", type } }, type, true));
		}
		for (const auto& entry : SCRIPTING::GetScriptApiEntries()) {
			if (identifier(entry.name) && (!entry.pure || entry.result != ScriptApiType::Void)) {
				result.push_back(callDescription(entry.name, entry.parameters, entry.result, entry.pure));
			}
		}
		return result;
	}();
	return descriptions;
}

const std::vector<Port>& ports(const Node& node) {
	static const std::vector<Port> empty;
	const auto* description = findDescription(node);
	return description ? description->ports : empty;
}

std::vector<Parameter> parameters(const Graph& graph) {
	std::map<std::string, Parameter> unique;
	for (const auto& node : graph.nodes) {
		auto parameter = namedParameter(node);
		if (!parameter) {
			continue;
		}
		const auto hasLink = [&](const Link& link) { return link.toNode == node.id && (link.toPort == "arg:name" || link.toPort == "arg:fallback"); };
		if (std::ranges::any_of(graph.links, hasLink)) {
			continue;
		}
		auto name = parameter->name;
		unique.try_emplace(std::move(name), std::move(*parameter));
	}
	std::vector<Parameter> result;
	for (auto& [name, parameter] : unique) {
		result.push_back(std::move(parameter));
	}
	return result;
}

Graph readGraph(const nlohmann::json& json) {
	for (const auto& [name, limit] : { std::pair { "Nodes", MaxNodes }, std::pair { "Links", MaxLinks } }) {
		const auto items = json.find(name);
		if (items == json.end() || !items->is_array() || items->size() > limit) {
			throw std::invalid_argument(std::string(name) + " must be an array of no more than " + std::to_string(limit) + " entries");
		}
	}
	auto graph = DATA::readDescriptor<Graph>(json);
	if (graph.version != 1) {
		throw std::invalid_argument("Unsupported visual script version");
	}
	std::set<int> ids;
	for (const auto& node : graph.nodes) {
		if (node.id <= 0 || !ids.insert(node.id).second || !validCoordinates(node)) {
			throw std::invalid_argument("Visual script contains invalid node IDs or positions");
		}
	}
	return graph;
}

nlohmann::json writeGraph(const Graph& graph) {
	auto json = serde::serialize<nlohmann::json>(graph);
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
	graph.nodes = {
		{ 1, NodeKind::Event, "OnInitialize", 25.f, 35.f },
		{ 2, NodeKind::Call, "ObjectSetName", 560.f, 35.f },
		{ 3, NodeKind::Call, "parameterString", 300.f, 200.f,
		{ { "arg:name", { .text = "Name" } }, { "arg:fallback", { .text = "Scripted object" } } } },
	};
	graph.links = {
		{ 1, "out", 2, "in" },
		{ 3, "result", 2, "arg:name" },
	};
	return graph;
}

int nextNodeId(const Graph& graph) {
	int largest = 0;
	for (const auto& node : graph.nodes) {
		largest = std::max(largest, node.id);
	}
	if (largest < std::numeric_limits<int>::max()) {
		return largest + 1;
	}
	int id = 1;
	while (std::ranges::find(graph.nodes, id, &Node::id) != graph.nodes.end()) {
		++id;
	}
	return id;
}

bool canConnect(const Graph& graph, const Link& link, std::string& reason) {
	auto draft = graph;
	draft.links.push_back(link);
	const auto wiring = wire(draft);
	reason = wiring.diagnostics.empty() ? std::string {} : wiring.diagnostics.back().message;
	return reason.empty();
}

Evaluation evaluate(const Graph& graph, std::string_view graphName) {
	Evaluation result;
	auto wiring = wire(graph);
	result.diagnostics = std::move(wiring.diagnostics);
	if (!result.succeeded()) {
		return result;
	}
	std::map<std::string, PortType> parameterTypes;
	for (const auto& node : graph.nodes) {
		checkDefaults(node, result.diagnostics);
		if (auto parameter = namedParameter(node); parameter && !wiring.input(node, "arg:name")) {
			const auto [found, inserted] = parameterTypes.try_emplace(parameter->name, parameter->type);
			if (!inserted && found->second != parameter->type) {
				result.diagnostics.push_back({ node.id, "Parameter has more than one type: " + parameter->name });
			}
		}
	}
	checkExecution(graph, wiring, result.diagnostics);
	if (!result.succeeded()) {
		return result;
	}
	try {
		VisualModel model(graph, wiring);
		for (const auto& error : Visual::GraphValidator(model.context).validate()) {
			result.diagnostics.push_back({ error.nodeId > 0 ? error.nodeId : 0, error.message });
		}
		if (!result.succeeded()) {
			return result;
		}
		// Upstream's minimal source-map serializer does not escape graphName.
		auto compiled = Visual::compileGraph(model.context);
		if (compiled.script.size() > MaxGeneratedSize) {
			throw std::runtime_error("Generated script exceeds 512 KiB");
		}
		auto header = nlohmann::ordered_json::parse(compiled.script.substr(11, compiled.script.find('\n') - 11));
		header["graph"] = graphName;
		result.code = "// @bp-map " + header.dump() + compiled.script.substr(compiled.script.find('\n'));
		for (const auto& entry : compiled.sourceMap.entries) {
			if (entry.nodeId > 0 && entry.endLine >= entry.startLine) {
				result.sourceRanges.push_back({ entry.nodeId, entry.startLine, entry.endLine });
			}
		}
		IkigaiScript::IkigaiScriptInterpreter compiler;
		if (!compiler.compileScript(result.code) || compiler.__EXEPTION__ != IkigaiScript::ExceptionType::None) {
			result.diagnostics.push_back(
				{ 0, compiler.__DEBUG_OUT__.empty() ? "IkigaiScript could not compile the generated source" : compiler.__DEBUG_OUT__ });
		}
	} catch (const std::exception& error) {
		result.diagnostics.push_back({ 0, error.what() });
	}
	return result;
}
}
#endif
