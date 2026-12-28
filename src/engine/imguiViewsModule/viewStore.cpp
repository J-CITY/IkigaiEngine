#include "viewStore.h"
#include "scriptModule/scriptVfsPath.h"
#include <stdexcept>

namespace IKIGAI::UI {
void ViewInstance::finishEdit(const Node& node) {
	auto it = edits.find(node.id);
	if (it == edits.end() || !it->second.editing)
		return;
	auto& edit = it->second;
	edit.editing = false;
	const auto after = controller->get(node.value.binding);
	if (edit.before != after) {
		const auto& property = controller->properties.at(node.value.binding);
		if (property.commit)
			property.commit(edit.before, after);
		node.onCommit.invoke(*controller);
	}
}
void ViewInstance::finishEdits(const std::vector<Node>& nodes) {
	for (const auto& node : nodes) {
		finishEdit(node);
		finishEdits(node.children);
	}
}
namespace {
	bool canAccess(ViewScope view, ViewScope target) {
		return target == ViewScope::Shared || target == view;
	}
	void resolveWidgets(std::vector<Node>& nodes, const ViewInstance& view, const ViewStore& store) {
		for (auto& node : nodes) {
			if (node.type == "custom") {
				// Native callbacks may downcast their controller. A script can only draw its own exports.
				if (view.scripted && view.controller->widgets.contains(node.widget)) {
					node.drawScript = view.controller->widgets.at(node.widget);
				}
				else if (view.scripted) {
					throw std::runtime_error("Missing script widget '" + node.widget + "' in '" + node.id + "'");
				}
				else {
					const auto it = store.customWidgets.find(node.widget);
					if (it == store.customWidgets.end() || !canAccess(view.definition.scope, it->second.scope)) {
						throw std::runtime_error("Unavailable native widget '" + node.widget + "' in '" + node.id + "'");
					}
					if (!it->second.controller.empty() && view.definition.controller.at("name") != it->second.controller) {
						throw std::runtime_error("Widget '" + node.widget + "' requires controller '" + it->second.controller + "'");
					}
				}
			}
			resolveWidgets(node.children, view, store);
		}
	}

	ViewScope directScope(std::string_view path) {
		if (!path.starts_with(SCRIPTING::WindowScriptRoot)) {
			throw std::runtime_error("Window script must be under " + std::string(SCRIPTING::WindowScriptRoot));
		}
		path.remove_prefix(SCRIPTING::WindowScriptRoot.size());
		const auto slash = path.find('/');
		if (slash == path.npos || path.find('/', slash + 1) != path.npos) {
			throw std::runtime_error("Expected one scope directory and a window script");
		}
		return ParseViewScope(std::string(path.substr(0, slash)));
	}

	bool backendEnabled(std::string_view name) {
		if (name == "lua") {
			return USE_LUA != 0;
		}
		if (name == "ikigai") {
			return USE_IKIGAI_SCRIPT != 0;
		}
		return name == "native";
	}
}

bool ViewStore::isWindowScript(const std::string& path) {
	return (backendEnabled("lua") && path.ends_with(".lua")) || (backendEnabled("ikigai") && (path.ends_with(".ik") || path.ends_with(".ikbc")));
}

bool ViewStore::supports(ViewScope scope) const {
	return (editorAvailable && scope != ViewScope::Cheats) || (USE_CHEATS && scope != ViewScope::Editor);
}

std::shared_ptr<Controller> ViewStore::createHost(const std::string& name, ViewScope scope) const {
	const auto it = scriptHosts.find(name);
	if (it == scriptHosts.end() || !canAccess(scope, it->second) || !factories.contains(name)) {
		throw std::runtime_error("Host '" + name + "' is unavailable to this window");
	}
	auto host = factories.at(name)();
	if (!host) {
		throw std::runtime_error("No controller for host '" + name + "'");
	}
	return host;
}

bool ViewStore::reload(const std::string& path, const Reader& read, bool force) {
	auto& entry = windows[path];
	std::string source;
	std::string script;
	std::string dependency;
	bool reading = false;
	auto load = [&](const std::string& resource) {
		reading = true;
		auto result = read(resource);
		reading = false;
		return result;
	};
	auto hide = [&] {
		entry = {};
		entry.unavailable = true;
		entry.attempted = true;
		entry.attemptedSource = std::move(source);
		return false;
	};
	try {
		const bool direct = path.ends_with(".lua") || path.ends_with(".ik") || path.ends_with(".ikbc");
		const auto scope = direct ? directScope(path) : ViewScope::Shared;
		if (direct && (!supports(scope) || !isWindowScript(path))) {
			return hide();
		}
		source = load(path);
		const bool unchanged = !force && entry.attempted && source == entry.attemptedSource;
		if (unchanged) {
			dependency = entry.attemptedScriptPath;
			if (!dependency.empty()) {
				script = load(dependency);
			}
			if (script == entry.attemptedScript) {
				if (entry.readFailed) {
					entry.readFailed = false;
					entry.error.clear();
				}
				return false;
			}
		}
		ViewDefinition definition;
		if (direct) {
			definition.scope = scope;
			definition.controller = { { "path", path }, { "backend", path.ends_with(".lua") ? "lua" : "ikigai" }, { "direct", true } };
		}
		else {
			definition = ViewDefinition::parse(source);
		}
		const auto backend = definition.controller.at("backend").get<std::string>();
		if (!supports(definition.scope) || !backendEnabled(backend)) {
			return hide();
		}
		auto candidate = std::make_unique<ViewInstance>();
		candidate->scripted = backend != "native";
		if (!candidate->scripted) {
			const auto name = definition.controller.at("name").get<std::string>();
			if (!factories.contains(name)) {
				throw std::runtime_error("Unregistered native controller '" + name + "'");
			}
			if (const auto it = nativeScopes.find(name); it != nativeScopes.end() && !canAccess(definition.scope, it->second)) {
				throw std::runtime_error("Native controller '" + name + "' is unavailable to this window");
			}
			candidate->controller = factories.at(name)();
		}
		else {
			std::shared_ptr<Controller> host;
			if (definition.controller.contains("host")) {
				host = createHost(definition.controller.at("host").get<std::string>(), definition.scope);
			}
			if (!direct && !unchanged) {
				dependency = definition.controller.at("path").get<std::string>();
				script = load(dependency);
			}
			candidate->controller = CreateScriptController(definition.controller, direct ? source : script, std::move(host));
			if (direct) {
				const auto& registration = candidate->controller->window.value();
				if (registration.cheatPanel && scope != ViewScope::Cheats) {
					throw std::runtime_error("UI.RegisterCheat requires a script in " + std::string(SCRIPTING::WindowScriptRoot) + "cheats/");
				}
				definition.cheatPanel = registration.cheatPanel;
				if (!registration.host.empty()) {
					candidate->controller->bindHost(createHost(registration.host, scope));
				}
				definition.id = registration.id;
				definition.title = registration.title;
				definition.initialSize = { 360.f, 156.f };
				Node node;
				node.type = "custom";
				node.id = registration.id;
				node.widget = registration.draw;
				definition.children.push_back(std::move(node));
			}
		}
		if (!candidate->controller) {
			throw std::runtime_error("Controller factory returned null");
		}
		for (const auto& [otherPath, other] : windows) {
			if (otherPath != path && other.instance && other.instance->definition.id == definition.id) {
				throw std::runtime_error("Duplicate window id '" + definition.id + "' in " + otherPath);
			}
		}
		candidate->definition = std::move(definition);
		resolveWidgets(candidate->definition.children, *candidate, *this);
		candidate->definition.validate(*candidate->controller);
		candidate->open = entry.instance ? entry.instance->open : candidate->definition.initiallyOpen;
		if (entry.instance && !entry.instance->faulted) {
			entry.instance->finishEdits(entry.instance->definition.children);
		}
		candidate->controller->activate();
		if (!candidate->scripted || !candidate->open || !entry.instance || entry.instance->definition.id != candidate->definition.id
			|| entry.instance->definition.scope != candidate->definition.scope
			|| entry.instance->definition.cheatPanel != candidate->definition.cheatPanel) {
			entry.previous.reset();
		}
		else if (entry.instance->rendered && !entry.instance->faulted) {
			entry.previous = std::move(entry.instance);
		}
		entry.instance = std::move(candidate);
		entry.unavailable = false;
		entry.error.clear();
	} catch (const std::exception& e) {
		entry.unavailable = false;
		if (reading && !entry.readFailed && !entry.error.empty()) {
			entry.attempted = false;
		}
		entry.error = path + (dependency.empty() ? "" : " (" + dependency + ")") + ": " + e.what();
		// A file briefly missing during an atomic save is not a new script revision.
		if (reading) {
			entry.readFailed = true;
			return false;
		}
	}
	entry.readFailed = false;
	entry.attempted = true;
	entry.attemptedSource = std::move(source);
	entry.attemptedScript = std::move(script);
	entry.attemptedScriptPath = std::move(dependency);
	return entry.error.empty();
}
}
