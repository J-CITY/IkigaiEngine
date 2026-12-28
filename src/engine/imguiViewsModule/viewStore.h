#pragma once
#include "view.h"

namespace IKIGAI::UI {
struct ViewInstance {
	ViewDefinition definition;
	std::shared_ptr<Controller> controller;
	bool open = true;
	bool faulted = false;
	bool rendered = false;
	bool scripted = false;
	struct Edit {
		Json before;
		bool editing = false;
		std::string text;
	};
	std::map<std::string, Edit> edits;
	void finishEdit(const Node& node);
	void finishEdits(const std::vector<Node>& nodes);
};
// IO is supplied by the host; the exact reload transaction is also testable
// without a scene, graphics device, or native filesystem.
class ViewStore {
public:
	using Reader = std::function<std::string(const std::string&)>;
	using Factory = std::function<std::shared_ptr<Controller>()>;
	struct Entry {
		std::unique_ptr<ViewInstance> instance;
		// A hot reload is provisional until the replacement has drawn successfully.
		std::unique_ptr<ViewInstance> previous;
		std::string attemptedSource, attemptedScript, attemptedScriptPath, error;
		bool unavailable = false;
		bool attempted = false;
		bool readFailed = false;
	};
	struct NativeWidget {
		ViewScope scope = ViewScope::Shared;
		std::string controller;
	};
	std::map<std::string, Entry> windows;
	std::map<std::string, Factory> factories;
	std::map<std::string, NativeWidget> customWidgets;
	std::map<std::string, ViewScope> nativeScopes;
	// A native window factory is not automatically a scripting API.
	std::map<std::string, ViewScope> scriptHosts;
#ifdef USE_EDITOR
	bool editorAvailable = true;
#else
	bool editorAvailable = false;
#endif
	[[nodiscard]] bool supports(ViewScope scope) const;
	[[nodiscard]] static bool isWindowScript(const std::string& path);
	// False means failed or unchanged. Last good instance survives a failure.
	bool reload(const std::string& path, const Reader& read, bool force = false);

private:
	std::shared_ptr<Controller> createHost(const std::string& name, ViewScope scope) const;
};
}
