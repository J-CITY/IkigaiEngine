#include "nodeGraphEditor.h"
#ifdef USE_EDITOR
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	using Port = NodeGraphEditor::Port;
	using Direction = NodeGraphEditor::Direction;
	using Node = NodeGraphEditor::Node;
	using Endpoint = NodeGraphEditor::Endpoint;

	constexpr float nodeWidth = 190.f;
	constexpr float headerHeight = 44.f;
	constexpr float portSpacing = 18.f;
	constexpr float padding = 8.f;
	constexpr float minZoom = .35f;
	constexpr float maxZoom = 2.f;

	ImVec2 add(ImVec2 a, ImVec2 b) {
		return { a.x + b.x, a.y + b.y };
	}
	ImVec2 subtract(ImVec2 a, ImVec2 b) {
		return { a.x - b.x, a.y - b.y };
	}
	ImVec2 scaled(ImVec2 value, float amount) {
		return { value.x * amount, value.y * amount };
	}
	float distanceSquared(ImVec2 a, ImVec2 b) {
		const auto delta = subtract(a, b);
		return delta.x * delta.x + delta.y * delta.y;
	}
	bool contains(ImVec2 point, ImVec2 lo, ImVec2 hi) {
		return point.x >= lo.x && point.y >= lo.y && point.x <= hi.x && point.y <= hi.y;
	}
	size_t rowCount(const Node& node) {
		const auto inputs = std::ranges::count(node.ports, Direction::Input, &Port::direction);
		return std::max(size_t(inputs), node.ports.size() - inputs);
	}
	float height(const Node& node) {
		return headerHeight + portSpacing * rowCount(node) + padding;
	}
	bool compatible(const Port& a, const Port& b) {
		return a.connectable && b.connectable && a.direction != b.direction && (a.type.empty() || b.type.empty() || a.type == b.type);
	}
	struct PortGeometry {
		const Port* port = nullptr;
		ImVec2 position {};
	};
	struct NodeGeometry {
		const Node* node = nullptr;
		ImVec2 min {};
		ImVec2 max {};
		std::vector<PortGeometry> ports {};
	};
	struct Curve {
		ImVec2 start {};
		ImVec2 controlA {};
		ImVec2 controlB {};
		ImVec2 end {};
	};
	Curve makeCurve(ImVec2 start, ImVec2 end, float zoom, float offset = 0.f) {
		const auto extent = std::clamp(std::abs(end.x - start.x) * .45f, 24.f * zoom, 160.f * zoom);
		const auto lift = end.x <= start.x ? -108.f * zoom - std::abs(offset) : offset;
		return { start, { start.x + extent, start.y + lift }, { end.x - extent, end.y + lift }, end };
	}
	float distanceToSegment(ImVec2 point, ImVec2 start, ImVec2 end) {
		const auto line = subtract(end, start);
		const auto offset = subtract(point, start);
		const float lengthSquared = distanceSquared(end, start);
		const float fraction = lengthSquared > 0.f ? std::clamp((line.x * offset.x + line.y * offset.y) / lengthSquared, 0.f, 1.f) : 0.f;
		return distanceSquared(point, add(start, scaled(line, fraction)));
	}
	float distanceToCurve(ImVec2 point, const Curve& curve) {
		constexpr int segments = 16;
		auto previous = curve.start;
		auto closest = std::numeric_limits<float>::infinity();
		for (int i = 1; i <= segments; ++i) {
			const float t = static_cast<float>(i) / segments;
			const float s = 1.f - t;
			const auto position = add(add(scaled(curve.start, s * s * s), scaled(curve.controlA, 3.f * s * s * t)),
				add(scaled(curve.controlB, 3.f * s * t * t), scaled(curve.end, t * t * t)));
			closest = std::min(closest, distanceToSegment(point, previous, position));
			previous = position;
		}
		return closest;
	}
	void drawCurve(ImDrawList& draw, const Curve& curve, ImGuiCol color, float thickness) {
		draw.AddBezierCubic(curve.start, curve.controlA, curve.controlB, curve.end, ImGui::GetColorU32(color), thickness);
	}
	void drawArrow(ImDrawList& draw, const Curve& curve, ImGuiCol color, float radius, float zoom) {
		const auto tangent = subtract(curve.end, curve.controlB);
		const auto length = std::hypot(tangent.x, tangent.y);
		if (length < 1.f) {
			return;
		}
		const auto unit = scaled(tangent, 1.f / length);
		const auto tip = subtract(curve.end, scaled(unit, radius));
		const auto tail = subtract(tip, scaled(unit, 10.f * zoom));
		const auto width = scaled({ -unit.y, unit.x }, 4.5f * zoom);
		draw.AddTriangleFilled(tip, add(tail, width), subtract(tail, width), ImGui::GetColorU32(color));
	}
	void drawGrid(ImDrawList& draw, ImVec2 start, ImVec2 end, ImVec2 pan, float zoom) {
		const auto spacing = 64.f * zoom;
		const auto grid = ImGui::GetColorU32(ImGuiCol_Border, .45f);
		auto offset = [spacing](float value) { return std::fmod(std::fmod(value, spacing) + spacing, spacing); };
		for (float x = start.x + offset(pan.x); x < end.x; x += spacing) {
			draw.AddLine({ x, start.y }, { x, end.y }, grid);
		}
		for (float y = start.y + offset(pan.y); y < end.y; y += spacing) {
			draw.AddLine({ start.x, y }, { end.x, y }, grid);
		}
	}
}

NodeGraphEditor::Result NodeGraphEditor::draw(
	const char* id, std::span<const Node> nodes, std::span<const Link> links, const Options& options, ImVec2 size) {
	Result result {};
	mOpenedContext.reset();
	ImGui::PushID(id);
	const auto flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
	if (!ImGui::BeginChild("canvas", size, false, flags)) {
		ImGui::EndChild();
		ImGui::PopID();
		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
			mDrag.reset();
			mPendingPort.reset();
		}
		return result;
	}
	const auto origin = ImGui::GetCursorScreenPos();
	auto viewport = ImGui::GetContentRegionAvail();
	viewport.x = std::max(1.f, viewport.x);
	viewport.y = std::max(1.f, viewport.y);
	const auto end = add(origin, viewport);
	ImGui::InvisibleButton("surface", viewport);
	const bool hovered = ImGui::IsItemHovered();
	const auto mouse = ImGui::GetIO().MousePos;
	const auto mouseLocal = subtract(mouse, origin);
	const bool overCanvas = contains(mouse, origin, end) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
	const bool altPan = ImGui::GetIO().KeyAlt && ImGui::IsMouseDown(ImGuiMouseButton_Left);
	if (!options.editable || !ImGui::IsWindowFocused() || ImGui::IsKeyPressed(ImGuiKey_Escape, false)
		|| (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseReleased(ImGuiMouseButton_Left))) {
		mDrag.reset();
		mPendingPort.reset();
	}
	if (mFitRequested) {
		mFitRequested = false;
		if (nodes.empty()) {
			resetCamera();
		}
		else {
			auto min = nodes.front().position;
			auto max = min;
			for (const auto& node : nodes) {
				min.x = std::min(min.x, node.position.x);
				min.y = std::min(min.y, node.position.y);
				max.x = std::max(max.x, node.position.x + nodeWidth);
				max.y = std::max(max.y, node.position.y + height(node));
			}
			const auto bounds = subtract(max, min);
			mZoom = std::clamp(std::min((viewport.x - 48.f) / bounds.x, (viewport.y - 48.f) / bounds.y), minZoom, 1.f);
			mPan = subtract(scaled(viewport, .5f), scaled(add(min, max), mZoom * .5f));
		}
	}
	if (!mDrag && !mPendingPort && hovered) {
		if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || (altPan && ImGui::IsMouseDragging(ImGuiMouseButton_Left))) {
			mPan = add(mPan, ImGui::GetIO().MouseDelta);
		}
		if (auto wheel = ImGui::GetIO().MouseWheel; wheel != 0.f) {
			const auto zoom = std::clamp(mZoom * std::pow(1.16f, wheel), minZoom, maxZoom);
			mPan = subtract(mouseLocal, scaled(subtract(mouseLocal, mPan), zoom / mZoom));
			mZoom = zoom;
		}
	}

	std::vector<NodeGeometry> geometry;
	geometry.reserve(nodes.size());
	std::unordered_map<std::string_view, size_t> lookup;
	lookup.reserve(nodes.size());
	if (mDrag) {
		mDrag->position = add(mDrag->start, scaled(subtract(mouse, mDrag->mouse), 1.f / mZoom));
	}
	const auto canvasOrigin = add(origin, mPan);
	for (const auto& node : nodes) {
		const auto position = mDrag && mDrag->node == node.id ? mDrag->position : node.position;
		const auto min = add(canvasOrigin, scaled(position, mZoom));
		const auto max = add(min, scaled({ nodeWidth, height(node) }, mZoom));
		NodeGeometry item { &node, min, max, {} };
		item.ports.reserve(node.ports.size());
		size_t inputRow = 0;
		size_t outputRow = 0;
		for (const auto& port : node.ports) {
			const bool input = port.direction == Direction::Input;
			const float row = static_cast<float>(input ? inputRow++ : outputRow++) + .5f;
			item.ports.push_back({ &port, { input ? min.x : max.x, min.y + (headerHeight + portSpacing * row) * mZoom } });
		}
		lookup.try_emplace(node.id, geometry.size());
		geometry.push_back(std::move(item));
	}
	const auto findPort = [&](const Endpoint& endpoint) -> const PortGeometry* {
		auto node = lookup.find(endpoint.node);
		if (node == lookup.end()) {
			return nullptr;
		}
		for (const auto& port : geometry[node->second].ports) {
			if (port.port->id == endpoint.port) {
				return &port;
			}
		}
		return nullptr;
	};
	if (!lookup.contains(mSelectedNode)) {
		mSelectedNode.clear();
	}
	if (!mSelectedLink.empty() && std::ranges::find(links, mSelectedLink, &Link::id) == links.end()) {
		mSelectedLink.clear();
	}
	if (mDrag && !lookup.contains(mDrag->node)) {
		mDrag.reset();
	}
	const PortGeometry* sourcePort = mPendingPort ? findPort(*mPendingPort) : nullptr;
	if (!sourcePort) {
		mPendingPort.reset();
	}
	const NodeGeometry* hoveredNode = nullptr;
	const PortGeometry* hoveredPort = nullptr;
	const float radius = std::max(4.f, 5.f * mZoom);
	const float portHitRadius = std::max(8.f, radius + 3.f);
	if (hovered || (overCanvas && (mDrag || mPendingPort))) {
		for (auto it = geometry.rbegin(); it != geometry.rend(); ++it) {
			for (const auto& port : it->ports) {
				if (distanceSquared(mouse, port.position) <= portHitRadius * portHitRadius) {
					hoveredPort = &port;
					break;
				}
			}
			if (hoveredPort || contains(mouse, it->min, it->max)) {
				hoveredNode = &*it;
				break;
			}
		}
	}
	if (!hoveredPort && hoveredNode && sourcePort && options.connectToNodeBody) {
		for (const auto& port : hoveredNode->ports) {
			if (compatible(*sourcePort->port, *port.port)) {
				if (hoveredPort) {
					hoveredPort = nullptr;
					break;
				}
				hoveredPort = &port;
			}
		}
	}
	struct LinkGeometry {
		const Link* link = nullptr;
		Curve curve {};
	};
	std::vector<LinkGeometry> curves;
	curves.reserve(links.size());
	using NodePair = std::pair<std::string_view, std::string_view>;
	struct ParallelLinks {
		size_t count = 0;
		size_t ordinal = 0;
	};
	std::map<NodePair, ParallelLinks> parallel;
	for (const auto& link : links) {
		++parallel[{ link.source.node, link.target.node }].count;
	}
	const Link* hoveredLink = nullptr;
	float closest = 49.f;
	for (const auto& link : links) {
		const auto* output = findPort(link.source);
		const auto* input = findPort(link.target);
		if (!output || !input) {
			continue;
		}
		auto& siblings = parallel.at({ link.source.node, link.target.node });
		const float ordinal = static_cast<float>(siblings.ordinal++);
		const float lane = input->position.x <= output->position.x ? ordinal : ordinal - static_cast<float>(siblings.count - 1) * .5f;
		const auto curve = makeCurve(output->position, input->position, mZoom, 30.f * mZoom * lane);
		curves.push_back({ &link, curve });
		if (hovered && !hoveredNode && !mPendingPort && !mDrag) {
			const auto lo = ImVec2 { std::min({ curve.start.x, curve.controlA.x, curve.controlB.x, curve.end.x }) - 7.f,
				std::min({ curve.start.y, curve.controlA.y, curve.controlB.y, curve.end.y }) - 7.f };
			const auto hi = ImVec2 { std::max({ curve.start.x, curve.controlA.x, curve.controlB.x, curve.end.x }) + 7.f,
				std::max({ curve.start.y, curve.controlA.y, curve.controlB.y, curve.end.y }) + 7.f };
			if (contains(mouse, lo, hi)) {
				const auto distance = distanceToCurve(mouse, curve);
				if (distance < closest) {
					closest = distance;
					hoveredLink = &link;
				}
			}
		}
	}

	const auto updateSelection = [&] {
		mSelectedNode = hoveredNode ? hoveredNode->node->id : std::string {};
		mSelectedLink = hoveredLink ? hoveredLink->id : std::string {};
	};
	if (hovered && !altPan && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
		updateSelection();
		if (hoveredNode) {
			result.clickedNode = hoveredNode->node->id;
		}
		if (options.editable && hoveredNode) {
			if (hoveredPort && hoveredPort->port->connectable) {
				mPendingPort = Endpoint { hoveredNode->node->id, hoveredPort->port->id };
				sourcePort = hoveredPort;
			}
			else {
				const auto position = hoveredNode->node->position;
				mDrag = Drag { hoveredNode->node->id, position, mouse, position };
			}
		}
	}
	if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
		if (mDrag && overCanvas && distanceSquared(mouse, mDrag->mouse) >= 9.f) {
			result.moved = Movement { mDrag->node, mDrag->position };
		}
		if (mPendingPort && sourcePort && hoveredPort && (options.allowSelfLinks || mPendingPort->node != hoveredNode->node->id)
			&& compatible(*sourcePort->port, *hoveredPort->port)) {
			Endpoint target { hoveredNode->node->id, hoveredPort->port->id };
			result.connected = sourcePort->port->direction == Direction::Output ? Connection { *mPendingPort, std::move(target) }
																				: Connection { std::move(target), *mPendingPort };
		}
		mDrag.reset();
		mPendingPort.reset();
	}
	const auto commandPosition = scaled(subtract(overCanvas ? mouseLocal : scaled(viewport, .5f), mPan), 1.f / mZoom);
	const auto canRemove = [&](const std::string& node, const std::string& link) {
		return options.editable && options.remove && (!link.empty() || (options.removeNodes && !node.empty()));
	};
	if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !mDrag && !mPendingPort) {
		ImGui::SetWindowFocus();
		updateSelection();
		mOpenedContext = Context { mSelectedNode, mSelectedLink, commandPosition };
		mContext = mOpenedContext;
		const bool canPaste = options.editable && options.paste && (options.backgroundContext || hoveredNode || hoveredLink);
		if (canPaste || (!mSelectedNode.empty() && (options.copy || (options.editable && options.duplicate)))
			|| canRemove(mSelectedNode, mSelectedLink)) {
			ImGui::OpenPopup("graph-context");
		}
	}
	if (ImGui::BeginPopup("graph-context")) {
		if (mContext) {
			const auto perform = [&](Action action) { result.command = Command { action, mContext->node, mContext->link, mContext->position }; };
			if (options.copy && !mContext->node.empty() && ImGui::MenuItem("Copy", "Ctrl+C")) {
				perform(Action::Copy);
			}
			if (options.editable && options.paste && ImGui::MenuItem("Paste", "Ctrl+V")) {
				perform(Action::Paste);
			}
			if (options.editable && options.duplicate && !mContext->node.empty() && ImGui::MenuItem("Duplicate", "Ctrl+D")) {
				perform(Action::Duplicate);
			}
			if (canRemove(mContext->node, mContext->link) && ImGui::MenuItem("Delete", "Del")) {
				perform(Action::Delete);
			}
		}
		ImGui::EndPopup();
	}
	else if (ImGui::IsWindowFocused() && !ImGui::GetIO().WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
		const auto perform = [&](Action action) { result.command = Command { action, mSelectedNode, mSelectedLink, commandPosition }; };
		if (canRemove(mSelectedNode, mSelectedLink) && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
			perform(Action::Delete);
		}
		if (ImGui::GetIO().KeyCtrl) {
			if (options.copy && !mSelectedNode.empty() && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
				perform(Action::Copy);
			}
			if (options.editable && options.paste && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
				perform(Action::Paste);
			}
			if (options.editable && options.duplicate && !mSelectedNode.empty() && ImGui::IsKeyPressed(ImGuiKey_D, false)) {
				perform(Action::Duplicate);
			}
		}
	}

	auto& draw = *ImGui::GetWindowDrawList();
	draw.PushClipRect(origin, end, true);
	draw.AddRectFilled(origin, end, ImGui::GetColorU32(ImGuiCol_FrameBg, .32f));
	drawGrid(draw, origin, end, mPan, mZoom);
	auto* font = ImGui::GetFont();
	const auto fontSize = ImGui::GetFontSize() * mZoom;
	const auto text = [&](ImVec2 position, ImGuiCol color, const std::string& label) {
		draw.AddText(font, fontSize, position, ImGui::GetColorU32(color), label.c_str());
	};
	for (const auto& link : curves) {
		const bool selected = link.link->id == mSelectedLink || link.link == hoveredLink;
		const auto color = selected ? ImGuiCol_CheckMark : (link.link->highlighted ? ImGuiCol_PlotHistogram : ImGuiCol_TextDisabled);
		drawCurve(draw, link.curve, color, selected ? 3.f : 1.7f);
		if (options.drawArrows) {
			drawArrow(draw, link.curve, color, radius, mZoom);
		}
		if (options.drawLinkLabels && !link.link->label.empty()) {
			text(add(link.curve.start, { 6.f * mZoom, -fontSize }), ImGuiCol_Text, link.link->label);
		}
	}
	for (const auto& link : links) {
		const auto* output = findPort(link.source);
		const auto* input = findPort(link.target);
		if (output && !input) {
			const auto wireEnd = add(output->position, { 14.f * mZoom, 0.f });
			draw.AddLine(output->position, wireEnd, ImGui::GetColorU32(ImGuiCol_TextDisabled), 1.5f);
			text(add(wireEnd, { 3.f * mZoom, -fontSize * .5f }), ImGuiCol_TextDisabled, link.label.empty() ? "?" : link.label + " ?");
		}
		else if (input && !output) {
			const auto wireStart = add(input->position, { -14.f * mZoom, 0.f });
			draw.AddLine(wireStart, input->position, ImGui::GetColorU32(ImGuiCol_TextDisabled), 1.5f);
		}
	}
	for (const auto& item : geometry) {
		const bool selected = item.node->id == mSelectedNode;
		const auto rounding = ImGui::GetStyle().FrameRounding * mZoom;
		const auto fill = &item == hoveredNode ? ImGuiCol_HeaderHovered : ImGuiCol_FrameBg;
		const auto border = selected ? ImGuiCol_CheckMark : (item.node->highlighted ? ImGuiCol_PlotHistogram : ImGuiCol_Border);
		draw.AddRectFilled(item.min, item.max, ImGui::GetColorU32(fill), rounding);
		draw.AddRect(item.min, item.max, ImGui::GetColorU32(border), rounding, 0, selected || item.node->highlighted ? 2.5f : 1.f);
		draw.PushClipRect(add(item.min, { 4.f * mZoom, 0.f }), add(item.max, { -4.f * mZoom, 0.f }), true);
		text(add(item.min, scaled({ padding, padding }, mZoom)), ImGuiCol_Text, item.node->title);
		text(add(item.min, { padding * mZoom, padding * mZoom + fontSize + 2.f * mZoom }), ImGuiCol_TextDisabled, item.node->subtitle);
		for (const auto& port : item.ports) {
			if (port.port->label.empty()) {
				continue;
			}
			const bool input = port.port->direction == Direction::Input;
			const auto width = font->CalcTextSizeA(fontSize, nodeWidth * mZoom, 0.f, port.port->label.c_str()).x;
			const auto inset = 12.f * mZoom;
			const float x = input ? item.min.x + inset : item.max.x - inset - width;
			const float middle = (item.min.x + item.max.x) * .5f;
			draw.PushClipRect({ input ? item.min.x : middle, item.min.y }, { input ? middle : item.max.x, item.max.y }, true);
			text({ x, port.position.y - fontSize * .5f }, ImGuiCol_Text, port.port->label);
			draw.PopClipRect();
		}
		draw.PopClipRect();
		for (const auto& port : item.ports) {
			const auto color = &port == hoveredPort ? ImGuiCol_CheckMark : (port.port->connectable ? ImGuiCol_SliderGrab : ImGuiCol_TextDisabled);
			draw.AddCircleFilled(port.position, radius, ImGui::GetColorU32(color));
		}
	}
	if (mPendingPort && sourcePort) {
		const bool accepts = hoveredPort && (options.allowSelfLinks || hoveredNode->node->id != mPendingPort->node)
			&& compatible(*sourcePort->port, *hoveredPort->port);
		const auto target = accepts ? hoveredPort->position : mouse;
		const auto curve = sourcePort->port->direction == Direction::Output ? makeCurve(sourcePort->position, target, mZoom)
																			: makeCurve(target, sourcePort->position, mZoom);
		drawCurve(draw, curve, accepts ? ImGuiCol_CheckMark : ImGuiCol_TextDisabled, 2.5f);
	}
	draw.PopClipRect();
	if (hovered && !mDrag && !mPendingPort && hoveredPort) {
		const auto& port = *hoveredPort->port;
		const auto& caption = port.label.empty() ? port.id : port.label;
		ImGui::SetTooltip("%s%s%s", caption.c_str(), port.type.empty() ? "" : "\n", port.type.c_str());
	}
	else if (hovered && !mDrag && !mPendingPort && hoveredNode) {
		ImGui::SetTooltip("%s\n%s", hoveredNode->node->title.c_str(), hoveredNode->node->subtitle.c_str());
	}
	else if (hoveredLink && !hoveredLink->label.empty()) {
		ImGui::SetTooltip("%s", hoveredLink->label.c_str());
	}
	ImGui::EndChild();
	ImGui::PopID();
	return result;
}

const std::string& NodeGraphEditor::selectedNode() const {
	return mSelectedNode;
}
const std::string& NodeGraphEditor::selectedLink() const {
	return mSelectedLink;
}
const std::optional<NodeGraphEditor::Context>& NodeGraphEditor::openedContext() const {
	return mOpenedContext;
}
void NodeGraphEditor::selectNode(std::string id) {
	mSelectedNode = std::move(id);
	mSelectedLink.clear();
}
void NodeGraphEditor::selectLink(std::string id) {
	mSelectedLink = std::move(id);
	mSelectedNode.clear();
}
void NodeGraphEditor::reset() {
	*this = {};
}
void NodeGraphEditor::resetCamera() {
	mPan = {};
	mZoom = 1.f;
	mFitRequested = false;
}
void NodeGraphEditor::fitContent() {
	mFitRequested = true;
}
ImVec2 NodeGraphEditor::nodeSize(const Node& node) {
	return { nodeWidth, height(node) };
}
}
#endif
