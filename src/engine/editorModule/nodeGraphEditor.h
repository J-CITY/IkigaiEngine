#pragma once
#ifdef USE_EDITOR
#include "imgui.h"
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace IKIGAI::EDITOR {
class NodeGraphEditor {
public:
	enum class Direction { Input, Output };
	struct Port {
		std::string id {};
		std::string label {};
		std::string type {};
		Direction direction = Direction::Input;
		bool connectable = true;
	};
	struct Endpoint {
		std::string node {};
		std::string port {};
		bool operator==(const Endpoint&) const = default;
	};
	struct Node {
		std::string id {};
		std::string title {};
		std::string subtitle {};
		ImVec2 position {};
		std::vector<Port> ports {};
		bool highlighted = false;
	};
	struct Link {
		std::string id {};
		Endpoint source {};
		Endpoint target {};
		std::string label {};
		bool highlighted = false;
	};
	struct Connection {
		Endpoint source {};
		Endpoint target {};
	};
	struct Movement {
		std::string node {};
		ImVec2 position {};
	};
	enum class Action { Delete, Copy, Paste, Duplicate };
	struct Command {
		Action action = Action::Delete;
		std::string node {};
		std::string link {};
		ImVec2 position {};
	};
	struct Context {
		std::string node {};
		std::string link {};
		ImVec2 position {};
	};
	struct Options {
		bool editable = true;
		bool copy = false;
		bool paste = false;
		bool duplicate = false;
		bool remove = true;
		bool connectToNodeBody = false;
		bool allowSelfLinks = false;
		bool removeNodes = true;
		bool drawArrows = false;
		bool backgroundContext = true;
		bool drawLinkLabels = true;
	};
	struct Result {
		std::optional<Movement> moved {};
		std::optional<Connection> connected {};
		std::optional<Command> command {};
		std::optional<std::string> clickedNode {};
	};

	// Input spans are borrowed only for this draw. IDs must be unique and stable within a document.
	// Missing link endpoints are rendered as dangling links at the available endpoint.
	Result draw(const char* id, std::span<const Node> nodes, std::span<const Link> links, const Options& options, ImVec2 size = {});
	const std::string& selectedNode() const;
	const std::string& selectedLink() const;
	const std::optional<Context>& openedContext() const;
	void selectNode(std::string id);
	void selectLink(std::string id);
	void reset();
	void resetCamera();
	void fitContent();
	static ImVec2 nodeSize(const Node& node);

private:
	struct Drag {
		std::string node {};
		ImVec2 start {};
		ImVec2 mouse {};
		ImVec2 position {};
	};
	ImVec2 mPan {};
	float mZoom = 1.f;
	std::string mSelectedNode {};
	std::string mSelectedLink {};
	std::optional<Drag> mDrag {};
	std::optional<Endpoint> mPendingPort {};
	std::optional<Context> mContext {};
	std::optional<Context> mOpenedContext {};
	bool mFitRequested = false;
};
}
#endif
