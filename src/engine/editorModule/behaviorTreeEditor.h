#pragma once
#if defined(USE_EDITOR) && USE_AI
#include "nodeGraphEditor.h"
#include "resourceDocument.h"
#include <memory>
#include <unordered_map>

namespace IKIGAI::ECS {
class Object;
}
namespace IKIGAI::UI {
class ViewHost;
}
namespace IKIGAI::EDITOR {
class BehaviorTreeEditor final : public ResourceEditor {
public:
	void registerView(UI::ViewHost& host);
	void open(std::string path);
	void draw();
	bool visible() const;
	void setVisible(bool value);
	bool focused() const;
	void dispatch(ResourceAction action);
	bool editDocument(ResourceDocument::Json next);
	const std::string& validationError() const;

private:
	using Json = ResourceDocument::Json;
	bool editable() const;
	std::string title() const;
	void load(const std::string& path);
	void reload();
	void validate();
	void record(Json next);
	void appendChild(size_t parent, const std::string& child);
	void deleteNode(size_t index);
	void drawToolbar();
	void drawCanvas();
	void drawInspector();
	void drawDiagnostics();
	void refreshLive();
	void drawLive();
	void drawJsonDialog();
	void editJson(std::optional<size_t> node);
	void save(const std::string& path, SaveMode mode) override;
	void restored() override;
	void saved() override;
	std::string suggestedPath() const override;

	std::string mPath = "/ai/patrol.btree";
	std::string mError {};
	std::optional<size_t> mSelected {};
	std::optional<size_t> mLinkParent {};
	NodeGraphEditor mGraph {};
	std::unordered_map<std::string, ImVec2> mGraphPositions {};
	std::weak_ptr<ECS::Object> mLiveActor {};
	Json mSnapshot {};
	std::string mJsonText {};
	std::string mJsonError {};
	std::optional<size_t> mJsonNode {};
	bool mJsonOpen = false;
	bool mJsonRequested = false;
	bool mVisible = false;
#if USE_JSON_VIEWS && !defined(OCULUS)
	UI::ViewHost* mHost = nullptr;
#endif
};
}
#endif
