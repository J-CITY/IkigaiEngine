#include "scriptInspector.h"

#if defined(USE_EDITOR) && (USE_LUA || USE_IKIGAI_SCRIPT)
#include "coreModule/ecs/componentCatalog.h"
#include "coreModule/ecs/components/scriptParameters.h"
#if USE_LUA
#include "coreModule/ecs/components/scriptComponent.h"
#endif
#if USE_IKIGAI_SCRIPT
#include "coreModule/ecs/components/ikigaiScriptComponent.h"
#endif
#include "fileBrowser.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "prefabEditor.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "scriptModule/scriptVfsPath.h"
#if USE_IKIGAI_SCRIPT && USE_JSON_VIEWS && !defined(OCULUS)
#include "resourceDocument.h"
#include "visualScriptEditor.h"
#include "visualScriptGraph.h"
#endif

#include <algorithm>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	using ECS::ScriptParameters;
	using Json = nlohmann::json;

	enum class Language { Lua, IkigaiScript };

	constexpr auto ScriptsRoot = "/scripts";
	constexpr std::string_view GraphExtension = ".ikgraph";
#if USE_IKIGAI_SCRIPT && USE_JSON_VIEWS && !defined(OCULUS)
	constexpr std::string_view GeneratedExtension = ".generated.ik";
	constexpr bool SupportsVisualScripts = true;
#else
	constexpr bool SupportsVisualScripts = false;
#endif

	struct Settings {
		std::string path {};
		ScriptParameters parameters {};
	};

	struct ImGuiId {
		explicit ImGuiId(const char* id) {
			ImGui::PushID(id);
		}
		~ImGuiId() {
			ImGui::PopID();
		}
	};

	RESOURCES::FileSystem& Files() {
		return RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
	}

	bool Exists(const std::string& path) {
		if (Files().isFileExist(path)) {
			return true;
		}
		const auto file = Files().getLiveFile(path);
		return file && file->isValid();
	}

	std::optional<Language> LanguageForKey(const std::string& key) {
#if USE_LUA
		if (key == "ScriptComponentType") {
			return Language::Lua;
		}
#endif
#if USE_IKIGAI_SCRIPT
		if (key == "IkigaiScriptComponentType") {
			return Language::IkigaiScript;
		}
#endif
		return {};
	}

	const char* TypeKey(Language language) {
		return language == Language::Lua ? "ScriptComponentType" : "IkigaiScriptComponentType";
	}

	const char* TypeName(Language language) {
		return language == Language::Lua ? "ScriptComponent" : "IkigaiScriptComponent";
	}

	const char* Label(Language language) {
		return language == Language::Lua ? "Lua Script" : "IkigaiScript";
	}

	std::string ScriptVfsPath(Language language, const std::string& path) {
		if (path.empty()) {
			return {};
		}
		return RESOURCES::FileSystem::normalizePath(
			language == Language::Lua ? SCRIPTING::LuaScriptVfsPath(path) : SCRIPTING::IkigaiScriptVfsPath(path));
	}

	bool AcceptedFile(Language language, std::string_view path) {
		return language == Language::Lua
			? path.ends_with(".lua")
			: path.ends_with(".ik") || path.ends_with(".ikbc") || (SupportsVisualScripts && path.ends_with(GraphExtension));
	}

	std::string ResolveAssignment(Language language, std::string path) {
		if (path.empty()) {
			return {};
		}
		const bool relative = !path.starts_with('/') && !path.starts_with('\\');
		path = RESOURCES::FileSystem::normalizePath(std::move(path));
		if (relative) {
			if (!path.starts_with("/scripts/")) {
				path.insert(0, ScriptsRoot);
			}
			const auto name = std::string_view(path).substr(path.rfind('/') + 1);
			if (name.find('.') == std::string_view::npos) {
				path += language == Language::Lua ? ".lua" : ".ik";
			}
		}
		if (!path.starts_with("/scripts/") || !AcceptedFile(language, path)) {
			if (language == Language::Lua) {
				throw std::runtime_error("Choose a .lua file in /scripts.");
			}
			throw std::runtime_error(
				SupportsVisualScripts ? "Choose an .ik, .ikbc or .ikgraph file in /scripts." : "Choose an .ik or .ikbc file in /scripts.");
		}
#if USE_IKIGAI_SCRIPT && USE_JSON_VIEWS && !defined(OCULUS)
		if (path.ends_with(GraphExtension)) {
			return VisualScriptEditor::requireExportedScript(path);
		}
#endif
		if (!Exists(path)) {
			throw std::runtime_error("Script not found: " + path);
		}
		return path;
	}

	Settings ReadSettings(const Json& component) {
		Settings result;
		result.path = component.at("Path").get<std::string>();
		if (const auto parameters = component.find("Parameters"); parameters != component.end() && !parameters->is_null()) {
			result.parameters = serde::deserialize<ScriptParameters>(Json(*parameters));
			result.parameters.validate();
		}
		return result;
	}

	bool HasParameter(const ScriptParameters& parameters, const std::string& name) {
		return parameters.Numbers.contains(name) || parameters.Booleans.contains(name) || parameters.Strings.contains(name);
	}

	std::optional<std::string> PickScript(Language language, const std::string& path, ScriptInspectorState& state) {
		if (ImGui::Button("Browse")) {
			const auto separator = path.rfind('/');
			state.directory = separator != std::string::npos && path.starts_with("/scripts/") ? path.substr(0, separator) : ScriptsRoot;
			ImGui::OpenPopup("Select script");
		}
		std::optional<std::string> selected;
		if (ImGui::BeginPopup("Select script")) {
			ImGui::TextUnformatted(state.directory.c_str());
			if (state.directory != ScriptsRoot && ImGui::Selectable("../")) {
				state.directory = state.directory.substr(0, state.directory.rfind('/'));
			}
			try {
				const auto entries = Files().listLiveDirectory(state.directory);
				for (const auto& entry : entries) {
					if (!entry.isDirectory && !AcceptedFile(language, entry.path)) {
						continue;
					}
					ImGuiId id(entry.path.c_str());
					const auto label = entry.isDirectory ? entry.name + "/" : entry.name;
					if (ImGui::Selectable(label.c_str())) {
						if (entry.isDirectory) {
							state.directory = entry.path;
						}
						else {
							selected = entry.path;
							ImGui::CloseCurrentPopup();
						}
						break;
					}
				}
			} catch (const std::exception& error) {
				ImGui::TextWrapped("%s", error.what());
			}
			ImGui::EndPopup();
		}
		return selected;
	}

#if USE_IKIGAI_SCRIPT && USE_JSON_VIEWS && !defined(OCULUS)
	std::string GraphPath(const std::string& scriptPath) {
		if (scriptPath.ends_with(GraphExtension)) {
			return scriptPath;
		}
		if (!scriptPath.ends_with(GeneratedExtension)) {
			return {};
		}
		return scriptPath.substr(0, scriptPath.size() - GeneratedExtension.size()) + std::string(GraphExtension);
	}

	void OpenGraph(const std::string& path) {
		EditorRender::GlobalState.mResPath = path;
		EditorRender::GlobalState.mResType = File::FileType::VISUAL_SCRIPT;
	}

	bool ImportDefaults(const std::string& path, ScriptParameters& parameters) {
		const auto graph = VISUAL_SCRIPT::readGraph(Json::parse(ResourceDocument::read(path)));
		bool changed = false;
		for (const auto& parameter : VISUAL_SCRIPT::parameters(graph)) {
			if (HasParameter(parameters, parameter.name)) {
				continue;
			}
			switch (parameter.type) {
			case VISUAL_SCRIPT::PortType::Boolean:
				changed |= parameters.Booleans.emplace(parameter.name, parameter.fallback.boolean).second;
				break;
			case VISUAL_SCRIPT::PortType::Number:
				changed |= parameters.Numbers.emplace(parameter.name, parameter.fallback.number).second;
				break;
			case VISUAL_SCRIPT::PortType::String:
				changed |= parameters.Strings.emplace(parameter.name, parameter.fallback.text).second;
				break;
			default:
				break;
			}
		}
		return changed;
	}
#endif

	template <class Map> bool DrawParameterValues(Map& map) {
		using Value = typename Map::mapped_type;
		bool changed = false;
		for (auto entry = map.begin(); entry != map.end();) {
			auto& [name, value] = *entry;
			ImGuiId id(name.c_str());
			const bool remove = ImGui::SmallButton("Remove");
			ImGui::SameLine();
			ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.f);
			Value draft = value;
			bool edited;
			if constexpr (std::is_same_v<Value, bool>) {
				edited = ImGui::Checkbox("##value", &draft);
			}
			else if constexpr (std::is_same_v<Value, double>) {
				edited = ImGui::InputDouble("##value", &draft, 0, 0, "%.9g", ImGuiInputTextFlags_EnterReturnsTrue);
			}
			else {
				edited = ImGui::InputText("##value", &draft, ImGuiInputTextFlags_EnterReturnsTrue);
			}
			ImGui::SameLine();
			ImGui::TextUnformatted(name.c_str());
			if (remove) {
				entry = map.erase(entry);
				changed = true;
			}
			else {
				if (edited && draft != value) {
					value = std::move(draft);
					changed = true;
				}
				++entry;
			}
		}
		return changed;
	}

	bool DrawParameters(ScriptParameters& parameters, ScriptInspectorState& state) {
		bool changed = false;
		if (!ImGui::TreeNodeEx("Instance parameters", ImGuiTreeNodeFlags_DefaultOpen)) {
			return false;
		}
		if (!parameters.Numbers.empty()) {
			ImGui::TextDisabled("Numbers");
			changed |= DrawParameterValues(parameters.Numbers);
		}
		if (!parameters.Booleans.empty()) {
			ImGui::TextDisabled("Booleans");
			changed |= DrawParameterValues(parameters.Booleans);
		}
		if (!parameters.Strings.empty()) {
			ImGui::TextDisabled("Strings");
			changed |= DrawParameterValues(parameters.Strings);
		}
		if (ImGui::SmallButton("Add parameter")) {
			state.parameterName.clear();
			ImGui::OpenPopup("New parameter");
		}
		if (ImGui::BeginPopup("New parameter")) {
			ImGui::InputText("Name", &state.parameterName);
			constexpr const char* types[] { "Number", "Boolean", "String" };
			ImGui::Combo("Type", &state.parameterType, types, IM_ARRAYSIZE(types));
			const bool duplicate = HasParameter(parameters, state.parameterName);
			if (duplicate) {
				ImGui::TextDisabled("The name is already used.");
			}
			ImGui::BeginDisabled(state.parameterName.empty() || duplicate);
			if (ImGui::Button("Add")) {
				ImGui::CloseCurrentPopup();
				switch (state.parameterType) {
				case 0:
					parameters.Numbers.emplace(state.parameterName, 0.0);
					break;
				case 1:
					parameters.Booleans.emplace(state.parameterName, false);
					break;
				case 2:
					parameters.Strings.emplace(state.parameterName, "");
					break;
				}
				changed = true;
			}
			ImGui::EndDisabled();
			ImGui::EndPopup();
		}
		ImGui::TreePop();
		return changed;
	}

	bool DrawSettings(Language language, Settings& settings, ScriptInspectorState& state) {
		std::string path;
		try {
			path = ScriptVfsPath(language, settings.path);
		} catch (const std::exception& error) {
			ImGui::TextWrapped("%s", error.what());
		}
		std::string draft = path.empty() ? settings.path : path;
		std::optional<std::string> assignment;
		if (ImGui::InputTextWithHint("Script asset", "/scripts/name", &draft, ImGuiInputTextFlags_EnterReturnsTrue)) {
			assignment = std::move(draft);
		}
		ImGui::SetItemTooltip("Enter applies a path. You can also drop an asset from the Asset Browser.");
		if (ImGui::BeginDragDropTarget()) {
			if (const auto* payload = ImGui::AcceptDragDropPayload("DND_SCRIPT_PATH"); payload && payload->DataSize > 1) {
				const auto* data = static_cast<const char*>(payload->Data);
				if (data[payload->DataSize - 1] == '\0') {
					assignment = std::string(data, payload->DataSize - 1);
				}
			}
			ImGui::EndDragDropTarget();
		}
		if (auto selected = PickScript(language, path, state)) {
			assignment = std::move(selected);
		}
		if (!settings.path.empty()) {
			ImGui::SameLine();
			if (ImGui::Button("Clear script")) {
				assignment = "";
			}
			if (path.ends_with(".lua") || path.ends_with(".ik")) {
				ImGui::SameLine();
				if (ImGui::Button("Edit source")) {
					EditorRender::GlobalState.mResPath = path;
					EditorRender::GlobalState.mResType = File::FileType::SCRIPT;
				}
			}
			if (!path.empty() && !Files().isFileExist(path)) {
				ImGui::TextWrapped("Script not found: %s", path.c_str());
			}
		}
		bool changed = false;
		if (assignment) {
			auto resolved = ResolveAssignment(language, std::move(*assignment));
			if (resolved != settings.path) {
				settings.path = std::move(resolved);
				changed = true;
			}
		}
#if USE_IKIGAI_SCRIPT && USE_JSON_VIEWS && !defined(OCULUS)
		if (language == Language::IkigaiScript) {
			if (const auto graph = GraphPath(assignment ? settings.path : path); !graph.empty() && Exists(graph)) {
				if (ImGui::Button("Open Visual Script")) {
					OpenGraph(graph);
				}
				ImGui::SameLine();
				if (ImGui::Button("Add graph parameter defaults")) {
					changed |= ImportDefaults(graph, settings.parameters);
				}
				ImGui::SetItemTooltip("Copy missing parameter names and their default values without replacing existing values.");
			}
		}
#endif
		changed |= DrawParameters(settings.parameters, state);
		if (changed) {
			settings.parameters.validate();
		}
		return changed;
	}

	void WriteSettings(Json& component, const Settings& settings) {
		component["Path"] = settings.path;
		component["Parameters"] = serde::serialize<Json>(settings.parameters);
	}

	bool EqualParameters(const ScriptParameters& a, const ScriptParameters& b) {
		return a.Numbers == b.Numbers && a.Booleans == b.Booleans && a.Strings == b.Strings;
	}

	const ECS::ComponentCatalog::Record& ScriptRecord(Language language) {
		const auto* record = ECS::ComponentCatalog::instance().findByName(TypeName(language));
		if (!record) {
			throw std::runtime_error("The scripting component is not registered");
		}
		return *record;
	}

	void SetParameters(ECS::ComponentBase& component, const ScriptParameters& values) {
#if USE_LUA
		if (auto* script = dynamic_cast<ECS::ScriptComponent*>(&component)) {
			script->setParameters(values);
			return;
		}
#endif
#if USE_IKIGAI_SCRIPT
		if (auto* script = dynamic_cast<ECS::IkigaiScriptComponent*>(&component)) {
			script->setParameters(values);
			return;
		}
#endif
		throw std::runtime_error("The scripting component no longer exists");
	}

	void EditScript(ECS::Object& object, Language language, std::optional<Settings> before, const Settings& after) {
		auto& manager = PREFABS::Manager();
		if (manager.isPlaying() || manager.isEditingLocked() || PREFABS::Locked(object) || PREFABS::Streamed(object)) {
			throw std::runtime_error("Script settings can only be changed on an editable object.");
		}
		const auto& record = ScriptRecord(language);
		const auto id = object.getIDInt();
		const auto apply = [record = &record, id](std::optional<Settings> settings) {
			return [record, id, settings = std::move(settings)](SCENE_SYSTEM::Scene& scene) {
				auto edited = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(id)));
				if (!edited || !edited->isAlive()) {
					throw std::runtime_error("The script owner no longer exists");
				}
				if (!settings) {
					record->remove(*edited);
					return;
				}
				auto script = record->resolve(*edited);
				if (!script) {
					Json data { { record->typeKey, record->typeName } };
					WriteSettings(data, *settings);
					record->apply(*edited, *record->read(data));
					return;
				}
				const auto current = ReadSettings(record->write(*script));
				const UTILS::FieldInfo* path = nullptr;
				if (current.path != settings->path) {
					const auto* type = UTILS::ReflectionManager::Instance().getType(script->getTypeidName());
					if (!type || !type->mFields.contains("Path") || !type->mFields.at("Path").setter) {
						throw std::runtime_error("Script Path is not writable");
					}
					path = &type->mFields.at("Path");
				}
				const bool parametersChanged = !EqualParameters(current.parameters, settings->parameters);
				if (parametersChanged) {
					SetParameters(*script, settings->parameters);
				}
				if (path) {
					try {
						path->set<std::string>(script.get(), settings->path);
					} catch (...) {
						if (parametersChanged) {
							SetParameters(*script, current.parameters);
						}
						throw;
					}
				}
			};
		};
		const auto name = before ? "Edit script settings" : "Assign script";
		EditorRender::GlobalState.mCommandHistory.addCommand(std::make_unique<PREFABS::Command>(name, apply(after), apply(std::move(before))));
	}

	std::optional<Settings> PrefabSettings(const ECS::Object& object, Language language) {
		const auto id = object.getIDInt();
		const auto* instance = PREFABS::Manager().getCurrentScene().prefabFor(id);
		if (!instance) {
			return {};
		}
		for (const auto& base : instance->baseline) {
			if (base.at("Id") != id) {
				continue;
			}
			for (const auto& component : base.at("Components")) {
				if (component.contains(TypeKey(language))) {
					return ReadSettings(component);
				}
			}
		}
		return {};
	}
}

bool IsScriptComponentKey(const std::string& type) {
	return LanguageForKey(type).has_value();
}

bool DrawSceneScript(ECS::Object& object, ECS::ComponentBase& component, ScriptInspectorState& state) {
	const auto* record = ECS::ComponentCatalog::instance().findByType(typeid(component));
	if (!record) {
		return false;
	}
	const auto language = LanguageForKey(record->typeKey);
	if (!language) {
		return false;
	}
	const auto before = ReadSettings(record->write(component));
	auto after = before;
	bool changed = DrawSettings(*language, after, state);
	if (const auto base = PrefabSettings(object, *language)) {
		if ((after.path != base->path || !EqualParameters(after.parameters, base->parameters)) && ImGui::Button("Revert script overrides")) {
			after = *base;
			changed = true;
		}
	}
	if (changed) {
		EditScript(object, *language, before, after);
	}
	return true;
}

bool DrawPrefabScripts(Json& components, ScriptInspectorState& state) {
	constexpr Language supported[] {
#if USE_LUA
		Language::Lua,
#endif
#if USE_IKIGAI_SCRIPT
		Language::IkigaiScript,
#endif
	};
	bool changed = false;
	for (const auto language : supported) {
		const auto key = TypeKey(language);
		ImGuiId id(key);
		auto component = std::ranges::find_if(components, [key](const auto& item) { return item.contains(key); });
		if (component == components.end()) {
			const auto label = std::string("Add ") + Label(language);
			if (ImGui::SmallButton(label.c_str())) {
				components.push_back({ { key, TypeName(language) }, { "Path", "" }, { "Parameters", Json::object() } });
				changed = true;
			}
			continue;
		}
		if (ImGui::CollapsingHeader(Label(language), ImGuiTreeNodeFlags_DefaultOpen)) {
			auto settings = ReadSettings(*component);
			if (DrawSettings(language, settings, state)) {
				WriteSettings(*component, settings);
				changed = true;
			}
			if (ImGui::SmallButton("Remove script component")) {
				components.erase(component);
				changed = true;
			}
		}
	}
	return changed;
}

#if USE_IKIGAI_SCRIPT
void AssignIkigaiScript(ECS::Object& object, std::string path) {
	constexpr auto language = Language::IkigaiScript;
	const auto& record = ScriptRecord(language);
	std::optional<Settings> before;
	if (auto component = record.resolve(object)) {
		before = ReadSettings(record.write(*component));
	}
	else if (PREFABS::Member(object)) {
		throw std::runtime_error("Add the IkigaiScript component to the prefab source first.");
	}
	auto after = before.value_or(Settings {});
	after.path = ResolveAssignment(language, std::move(path));
	if (!before || before->path != after.path) {
		EditScript(object, language, std::move(before), after);
	}
}
#endif

}
#endif
