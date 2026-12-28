#pragma once

#include "view.h"
#include <span>
#include <string_view>
#include <unordered_set>

struct ImDrawList;

namespace IKIGAI::UI {
// One instance per draw callback. The owning controller exposes it only while drawing.
class ScriptUi final {
public:
	explicit ScriptUi(const std::string& nodeId);
	~ScriptUi() noexcept;
	ScriptUi(const ScriptUi&) = delete;
	ScriptUi& operator=(const ScriptUi&) = delete;

	static std::span<const std::string_view> functions();
	Json invoke(std::string_view name, const std::vector<Json>& args);
	void finish();

private:
	enum class Scope { Group, Row, Canvas };
	struct Layout {
		Scope scope = Scope::Group;
		bool hasItem = false;
	};
	struct Canvas {
		ImDrawList* drawList = nullptr;
		float originX = 0;
		float originY = 0;
		bool hovered = false;
		bool clicked = false;
		bool active = false;
	};

	void nextItem();
	void nextControl(const std::string& label);
	void begin(Scope scope);
	void end(Scope scope);
	void unwind() noexcept;
	Json drawCanvas(std::string_view name, const std::vector<Json>& args);

	std::string mNodeId;
	std::vector<Layout> mLayout;
	std::unordered_set<unsigned int> mControlIds;
	Canvas mCanvas;
	bool mSameLine = false;
	bool mDrawing = false;
};
}
