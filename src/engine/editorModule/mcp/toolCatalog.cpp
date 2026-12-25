#include "toolCatalog.h"
#include <limits>
namespace IKIGAI::EDITOR::MCP {
namespace {
	using Json = nlohmann::json;
	Json text(std::size_t max = 128, int min = 1) {
		return { { "type", "string" }, { "minLength", min }, { "maxLength", max } };
	}
	Json nullable(Json type) {
		return { { "anyOf", Json::array({ std::move(type), Json { { "type", "null" } } }) } };
	}
	Json array(Json type, int maximum = 100) {
		return { { "type", "array" }, { "items", std::move(type) }, { "maxItems", maximum } };
	}
	Json object(Json fields, std::initializer_list<std::string_view> optional = {}) {
		Json required = Json::array();
		for (const auto& [key, value] : fields.items()) {
			if (std::find(optional.begin(), optional.end(), key) == optional.end()) {
				required.push_back(key);
			}
		}
		return { { "type", "object" }, { "properties", std::move(fields) }, { "additionalProperties", false }, { "required", std::move(required) } };
	}
	Json output(Json fields, bool status = false) {
		fields["sceneRef"] = status ? nullable(text()) : text();
		fields["historyRevision"] = text(20);
		fields["transient"] = { { "type", "boolean" } };
		const auto error
			= object({ { "error", object({ { "code", text() }, { "message", text(256) }, { "recovery", text() }, { "field", text(128, 0) } }) } });
		return { { "type", "object" }, { "oneOf", Json::array({ object(std::move(fields)), error }) } };
	}
	std::array<ToolSpec, 6> makeCatalog() {
		const Json flag = { { "type", "boolean" } };
		const Json integer = { { "type", "integer" }, { "minimum", -1 }, { "maximum", std::numeric_limits<int>::max() } };
		const Json scene = object({ { "sceneRef", text() } });
		const Json row = { { "objectRef", text() }, { "objectId", integer }, { "parentId", integer }, { "name", text(256, 0) },
			{ "activeSelf", flag }, { "visibleSelf", flag }, { "truncated", flag } };
		auto detail = row;
		detail.update({ { "active", flag }, { "visible", flag }, { "prefabMember", flag }, { "prefabRoot", flag }, { "streamed", flag },
			{ "components", array(text(), 1024) } });
		const auto field = object({ { "name", text() }, { "type", { { "enum", { "float", "vec3" } } } }, { "units", text() },
			{ "writable", { { "const", false } } }, { "reason", text() } });
		const Json number = { { "type", "number" } };
		auto vector = array(number, 3);
		vector["minItems"] = 3;
		const auto spec = [](const char* name, const char* description, Json input, Json result, EditorQuery (*decode)(const Json&)) {
			return ToolSpec { Json { { "name", name }, { "description", description }, { "inputSchema", std::move(input) },
							  { "outputSchema", std::move(result) },
							  { "annotations",
							  { { "readOnlyHint", true }, { "destructiveHint", false }, { "openWorldHint", false }, { "idempotentHint", true } } } },
				decode };
		};
		return { spec("editor_get_status", "Read the current editor mode, document and revision. Start here to get sceneRef.", object(Json::object()),
					 output(
						 { { "instanceId", text() }, { "apiVersion", { { "const", 1 } } }, { "mode", text() }, { "scenePath", nullable(text(512)) },
						 { "dirty", flag }, { "blockedReason", nullable(text()) }, { "capabilities", array(text()) } },
						 true),
					 [](const Json&) -> EditorQuery { return GetStatus {}; }),
			spec("editor_get_selection", "Read selection in UI order. The last object is primary. A large selection returns its last 100 entries.",
				scene, output({ { "objects", array(text()) }, { "primary", nullable(text()) }, { "truncated", flag } }),
				[](const Json& args) -> EditorQuery { return GetSelection { args.at("sceneRef").get<std::string>() }; }),
			spec("scene_list_objects",
				"List scene objects in hierarchy order. Use parentId -1 for roots. Repeat filters with nextCursor, even after an empty page.",
				object({ { "sceneRef", text() }, { "cursor", text() }, { "parentId", integer }, { "nameContains", text(256, 0) },
					   { "limit", { { "type", "integer" }, { "minimum", 1 }, { "maximum", 100 }, { "default", 50 } } } },
					{ "cursor", "parentId", "nameContains", "limit" }),
				output({ { "objects", array(object(row)) }, { "nextCursor", nullable(text()) } }),
				[](const Json& args) -> EditorQuery {
					ListObjects list;
					list.sceneRef = args.at("sceneRef").get<std::string>();
					if (args.contains("parentId")) {
						list.parentId = args.at("parentId").get<int>();
					}
					list.nameContains = args.value("nameContains", std::string {});
					list.cursor = args.value("cursor", std::string {});
					list.limit = args.value("limit", 50u);
					return list;
				}),
			spec("scene_get_object",
				"Inspect one object by objectRef. Returns effective flags, prefab and streaming membership and canonical components.",
				object({ { "sceneRef", text() }, { "objectRef", text() } }), output(detail),
				[](const Json& args) -> EditorQuery { return GetSceneObject { args.at("sceneRef"), args.at("objectRef") }; }),
			spec("component_describe", "List exposed properties of a canonical component, including types, units and access.",
				object({ { "sceneRef", text() }, { "component", text() } }), output({ { "component", text() }, { "properties", array(field) } }),
				[](const Json& args) -> EditorQuery { return DescribeComponent { args.at("sceneRef"), args.at("component") }; }),
			spec("component_get_property",
				"Read a live component value, for example PointLight.Intensity. Use canonical names from component_describe.",
				object({ { "sceneRef", text() }, { "objectRef", text() }, { "component", text() }, { "property", text() } }),
				output({ { "propertyRef", text() }, { "value", { { "oneOf", Json::array({ number, vector }) } } },
				{ "writable", { { "const", false } } }, { "reason", text() } }),
				[](const Json& args) -> EditorQuery {
					return GetProperty { args.at("sceneRef"), args.at("objectRef"), args.at("component"), args.at("property") };
				}) };
	}
	Json asJson(const ObjectRow& row) {
		return { { "objectRef", row.objectRef }, { "objectId", row.objectId }, { "parentId", row.parentId }, { "name", row.name },
			{ "activeSelf", row.activeSelf }, { "visibleSelf", row.visibleSelf }, { "truncated", row.truncated } };
	}
	Json asJson(const EditorStatus& status) {
		const char* mode = "no_scene";
		switch (status.mode) {
		case EditorMode::NoScene:
			break;
		case EditorMode::Loading:
			mode = "loading";
			break;
		case EditorMode::Failed:
			mode = "failed";
			break;
		case EditorMode::Editing:
			mode = "editing";
			break;
		case EditorMode::Playing:
			mode = "playing";
			break;
		case EditorMode::Paused:
			mode = "paused";
			break;
		}
		return { { "apiVersion", 1 }, { "instanceId", status.instanceId }, { "mode", mode },
			{ "scenePath", status.scenePath.empty() ? Json(nullptr) : Json(status.scenePath) }, { "dirty", status.dirty },
			{ "blockedReason", status.mode == EditorMode::Editing ? Json(nullptr) : Json(mode) }, { "capabilities", { "readOnly" } } };
	}
	Json asJson(const SelectionSnapshot& selection) {
		return { { "objects", selection.objects }, { "primary", selection.objects.empty() ? Json(nullptr) : Json(selection.objects.back()) },
			{ "truncated", selection.truncated } };
	}
	Json asJson(const ObjectPage& page) {
		Json rows = Json::array();
		for (const auto& row : page.objects) {
			rows.push_back(asJson(row));
		}
		return { { "objects", std::move(rows) }, { "nextCursor", page.nextCursor.empty() ? Json(nullptr) : Json(page.nextCursor) } };
	}
	Json asJson(const ObjectSnapshot& detail) {
		auto data = asJson(detail.object);
		data.update({ { "active", detail.active }, { "visible", detail.visible }, { "prefabMember", detail.prefabMember },
			{ "prefabRoot", detail.prefabRoot }, { "streamed", detail.streamed }, { "components", detail.components } });
		return data;
	}
	Json asJson(const ComponentSchema& schema) {
		Json fields = Json::array();
		for (const auto& field : schema.properties) {
			fields.push_back({ { "name", field.name }, { "type", field.type == FieldType::Float ? "float" : "vec3" }, { "units", field.units },
				{ "writable", false }, { "reason", "read_only" } });
		}
		return { { "component", schema.component }, { "properties", std::move(fields) } };
	}
	Json asJson(const PropertySnapshot& property) {
		return { { "propertyRef", property.propertyRef }, { "value", std::visit([](const auto& value) { return Json(value); }, property.value) },
			{ "writable", false }, { "reason", "read_only" } };
	}
}
std::span<const ToolSpec> tools() {
	static const auto catalog = makeCatalog();
	return catalog;
}
// Inputs are flat and restricted to bounded integers and strings. Check before any numeric narrowing.
std::string invalidArgument(const ToolSpec& spec, const Json& args) {
	const auto& schema = spec.definition.at("inputSchema");
	const auto& fields = schema.at("properties");
	if (!args.is_object()) {
		return "arguments";
	}
	for (const auto& key : schema.at("required")) {
		if (!args.contains(key.get<std::string>())) {
			return key.get<std::string>();
		}
	}
	for (const auto& [key, value] : args.items()) {
		if (!fields.contains(key)) {
			return "arguments";
		}
		const auto& type = fields.at(key);
		if (type.at("type") == "string") {
			if (!value.is_string()) {
				return key;
			}
			const auto& str = value.get_ref<const std::string&>();
			if (str.size() < type.at("minLength").get<std::size_t>() || str.size() > type.at("maxLength").get<std::size_t>()
				|| str.find('\0') != std::string::npos) {
				return key;
			}
		}
		else {
			if (!value.is_number_integer()
				|| (value.is_number_unsigned() && value.get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<int>::max()))) {
				return key;
			}
			const auto n = value.get<std::int64_t>();
			if (n < type.at("minimum").get<int>() || n > type.at("maximum").get<int>()) {
				return key;
			}
		}
	}
	return {};
}
Json errorContent(EditorError error, std::string_view field) {
	const auto make = [field](const char* code, const char* message, const char* recovery) {
		return Json { { "error", { { "code", code }, { "message", message }, { "recovery", recovery }, { "field", field } } } };
	};
	switch (error) {
	case EditorError::NoScene:
		return make("no_scene", "No scene is open.", "get_status");
	case EditorError::SceneBusy:
		return make("scene_busy", "Scene inspection requires edit mode and a completed load.", "get_status");
	case EditorError::SceneChanged:
		return make("scene_changed", "This scene reference belongs to another editor or epoch.", "get_status");
	case EditorError::StaleRef:
		return make("stale_ref", "The object reference expired.", "list_objects");
	case EditorError::StaleCursor:
		return make("stale_cursor", "The hierarchy, filters or revision changed, or this cursor expired.", "restart_list");
	case EditorError::UnknownComponent:
		return make("unknown_component", "Use a canonical component name.", "get_object");
	case EditorError::UnknownProperty:
		return make("unknown_property", "This property is not exposed.", "describe_component");
	case EditorError::MissingComponent:
		return make("missing_component", "The component is absent from this object.", "get_object");
	case EditorError::InvalidArgument:
		return make("invalid_argument", "Check the field, type and allowed range.", "check_arguments");
	case EditorError::QueueFull:
		return make("queue_full", "The editor queue is full.", "retry_later");
	case EditorError::Timeout:
		return make("timeout", "No editor frame was available in time.", "retry_later");
	case EditorError::Cancelled:
		return make("cancelled", "The request was cancelled.", "do_not_retry");
	case EditorError::ShuttingDown:
		return make("shutting_down", "The editor is closing.", "reconnect");
	default:
		return make("internal_error", "Cannot inspect this target.", "get_status");
	}
}
Json encodeReply(const EditorResult& result) {
	if (result.isErr()) {
		return errorContent(result.unwrapErr());
	}
	const auto reply = result.unwrap();
	auto data = std::visit([](const auto& snapshot) { return asJson(snapshot); }, reply.snapshot);
	data["sceneRef"] = reply.sceneRef.empty() ? Json(nullptr) : Json(reply.sceneRef);
	data["historyRevision"] = std::to_string(reply.historyRevision);
	data["transient"] = reply.transient;
	return data;
}
}
