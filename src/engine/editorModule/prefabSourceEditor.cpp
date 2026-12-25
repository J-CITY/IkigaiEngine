#include "prefabSourceEditor.h"

#ifdef USE_EDITOR
#include "imgui.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"
#include "prefabOverrides.h"
#include "resourceModule/jsonInheritance.h"
#include "resourceModule/jsonLoader.h"
#include "sceneModule/sceneObjectDescriptor.h"
#if USE_JSON_VIEWS && !defined(OCULUS)
#include "imguiViewsModule/viewHost.h"
#endif
#include <cmath>
#include <map>
#include <set>

namespace IKIGAI::EDITOR {
namespace {
	using namespace SCENE_SYSTEM;
	using DOCUMENT::Json;
	constexpr auto ViewPath = "/ui/windows/prefab-source-editor.json";
	constexpr auto WindowTitle = "Prefab Editor###json-view/prefab_source_editor";

	// Resolve inheritance using the same patch implementation as the JSON loader, but
	// also allow one source to be a draft that has not been written to the VFS yet.
	class Assets {
	public:
		Assets(std::string path, Json draft)
			: mPath(std::move(path))
			, mDraft(std::move(draft)) { }

		Json read(const std::string& path) {
			const auto normalized = DOCUMENT::Path(path);
			if (const auto cached = mResolved.find(normalized); cached != mResolved.end()) {
				return cached->second;
			}
			if (mActive.size() >= 64 || !mActive.insert(normalized).second) {
				throw std::runtime_error("Cycle or depth limit in prefab inheritance: " + normalized);
			}
			auto data = normalized == mPath ? mDraft : Json::parse(ResourceDocument::read(normalized), nullptr, true, true);
			if (data.contains(UTILS::PARENT_KEY)) {
				const auto parent = data.at(UTILS::PARENT_KEY).get<std::string>();
				if (!parent.empty()) {
					const auto target = DOCUMENT::Path(parent);
					data = UTILS::JsonDetail::ApplyInheritedJson(read(target), data.at(UTILS::PATCH_KEY), target);
				}
				else {
					if (data.contains(UTILS::PATCH_KEY)) {
						throw std::runtime_error("A prefab patch requires a parent");
					}
					data.erase(UTILS::PARENT_KEY);
				}
			}
			DOCUMENT::ValidatePrefab(data);
			mActive.erase(normalized);
			mResolved.emplace(normalized, data);
			return data;
		}

	private:
		std::string mPath;
		Json mDraft;
		std::map<std::string, Json> mResolved;
		std::set<std::string> mActive;
	};

	void ValidateSource(const std::string& path, Assets& assets) {
		Json reference { { "Id", 1 }, { "Prefab", path }, { "ParentId", -1 } };
		DOCUMENT::Resolver resolver(Json::array({ reference }));
		auto expanded = resolver.Expand(reference, [&](const std::string& source) { return assets.read(source); });
		DOCUMENT::Validate(expanded.objects, 1);
		(void)ReadSceneObjectDescriptors(expanded.objects);
	}

	bool EditString(Json& object, const char* field, const char* label) {
		auto value = object.value(field, std::string {});
		if (ImGui::InputText(label, &value)) {
			object[field] = std::move(value);
			return true;
		}
		return false;
	}
	bool EditFlag(Json& object, const char* field, const char* label) {
		bool value = object.value(field, true);
		if (ImGui::Checkbox(label, &value)) {
			object[field] = value;
			return true;
		}
		return false;
	}
	bool EditVector(Json& transform, const char* field, const char* label, float defaultValue) {
		const auto value = transform.value(field, Json::object());
		float vector[3] { value.value("X", defaultValue), value.value("Y", defaultValue), value.value("Z", defaultValue) };
		if (ImGui::InputFloat3(label, vector) && std::isfinite(vector[0]) && std::isfinite(vector[1]) && std::isfinite(vector[2])) {
			transform[field] = { { "X", vector[0] }, { "Y", vector[1] }, { "Z", vector[2] } };
			return true;
		}
		return false;
	}
}

bool PrefabSourceEditor::visible() const {
	return mVisible;
}
bool PrefabSourceEditor::focused() const {
	return resourceWindowFocused(WindowTitle);
}
void PrefabSourceEditor::setVisible(bool visible) {
	if (visible) {
		mVisible = true;
#if USE_JSON_VIEWS && !defined(OCULUS)
		if (mHost) {
			mHost->open(ViewPath);
		}
#endif
		return;
	}
	requestReplace([this] {
		mVisible = false;
		mDocument = {};
		mDraft.clear();
		mInput.clear();
		mSelected = 0;
		mStatus.clear();
#if USE_JSON_VIEWS && !defined(OCULUS)
		if (mHost) {
			const auto found = mHost->store.windows.find(ViewPath);
			if (found != mHost->store.windows.end() && found->second.instance) {
				found->second.instance->open = false;
			}
		}
#endif
	});
}
std::string PrefabSourceEditor::title() const {
	return mDocument.empty() ? "Open a prefab asset" : mDocument.path() + (mDocument.dirty() ? " *" : "");
}
void PrefabSourceEditor::open(std::string path) {
	setVisible(true);
	openDocument(std::move(path));
}
void PrefabSourceEditor::openDocument(std::string path) {
	if (!mDocument.empty() && path == mDocument.path()) {
		return;
	}
	requestReplace([this, path = std::move(path)] { load(path); });
}
void PrefabSourceEditor::load(const std::string& path) {
	const auto normalized = DOCUMENT::Path(path);
	auto bytes = ResourceDocument::read(normalized);
	// Open invalid files too so the Source tab can repair them.
	mDocument.reset(normalized, Json(bytes), bytes);
	mInput = normalized;
	mDraft = std::move(bytes);
	mSelected = 0;
	mStatus = "Source editing is isolated. Save and reload instances when ready.";
	validate();
}
void PrefabSourceEditor::reload() {
	if (!mDocument.empty()) {
		requestReplace([this] { load(mDocument.path()); });
	}
}
void PrefabSourceEditor::validate() {
	if (mDocument.empty() || busy()) {
		return;
	}
	run([this] {
		Assets assets(mDocument.path(), Json::parse(mDraft, nullptr, true, true));
		ValidateSource(mDocument.path(), assets);
		mStatus = "Prefab source is valid.";
	});
}
void PrefabSourceEditor::reloadInstances() {
	if (mDocument.empty() || busy()) {
		return;
	}
	run([this] {
		if (mDocument.dirty()) {
			throw std::runtime_error("Save or discard the source draft before reloading instances.");
		}
		mDocument.verifySource();
		const auto path = mDocument.path();
		Assets assets(path, Json::parse(ResourceDocument::read(path), nullptr, true, true));
		ValidateSource(path, assets);
		const auto count = PREFABS::ReloadInstances(path, [&](const std::string& source) { return assets.read(source); });
		mStatus = std::to_string(count)
			+ " prefab instance(s) updated in the scene. Scene Undo restores the previous instance values. "
			  "The saved prefab asset remains current and will be used when the scene is reopened.";
	});
}
void PrefabSourceEditor::save(const std::string& path, SaveMode mode) {
	const auto target = DOCUMENT::Path(path);
	if (mode != SaveMode::Save && target == mDocument.path()) {
		throw std::runtime_error("Choose a new prefab path.");
	}
	Assets assets(target, Json::parse(mDraft, nullptr, true, true));
	ValidateSource(target, assets);
	auto bytes = mDraft;
	while (!bytes.empty() && (bytes.back() == '\n' || bytes.back() == '\r')) {
		bytes.pop_back();
	}
	mDocument.write(target, std::move(bytes), Json(mDraft));
	mStatus = "Saving " + target;
}
std::string PrefabSourceEditor::suggestedPath() const {
	return mDocument.path().empty() ? "/prefabs/new.prefab.json" : mDocument.path();
}
void PrefabSourceEditor::restored() {
	mDraft = mDocument.current().get<std::string>();
	mStatus = "Source draft restored.";
}
void PrefabSourceEditor::saved() {
	mInput = mDocument.path();
	mStatus = "Saved " + mInput + ". Reload Instances to update the scene.";
}

void PrefabSourceEditor::drawHierarchy() {
	if (mDocument.empty()) {
		ImGui::TextWrapped("Open a .prefab.json asset.");
		return;
	}
	try {
		Assets assets(mDocument.path(), Json::parse(mDraft, nullptr, true, true));
		const auto data = assets.read(mDocument.path());
		const auto& objects = data.at("Objects");
		if (mSelected == 0) {
			mSelected = DOCUMENT::Id(data.at("RootId"));
		}
		std::map<int, int> parents;
		for (const auto& object : objects) {
			parents.emplace(DOCUMENT::Id(object.at("Id")), object.value("ParentId", -1));
		}
		for (const auto& object : objects) {
			const int id = DOCUMENT::Id(object.at("Id"));
			int depth = 0;
			for (int parent = parents.at(id); parent > 0 && parents.contains(parent); parent = parents.at(parent)) {
				++depth;
			}
			const auto nested = DOCUMENT::IsPrefabRef(object);
			const auto label = (nested ? "[Prefab] " + object.at("Prefab").get<std::string>() : object.value("Name", std::string("Object"))) + " ("
				+ std::to_string(id) + ")";
			ImGui::PushID(id);
			const float indent = depth * ImGui::GetStyle().IndentSpacing;
			if (depth) {
				ImGui::Indent(indent);
			}
			if (ImGui::Selectable(label.c_str(), mSelected == id)) {
				mSelected = id;
			}
			if (depth) {
				ImGui::Unindent(indent);
			}
			ImGui::PopID();
		}
	} catch (const std::exception& error) {
		ImGui::TextWrapped("%s", error.what());
	}
}

void PrefabSourceEditor::drawFields() {
	if (mDocument.empty()) {
		return;
	}
	ImGui::BeginDisabled(busy());
	ImGui::Checkbox("Edit source JSON", &mShowSource);
	if (mShowSource) {
		drawSource();
		ImGui::EndDisabled();
		return;
	}
	try {
		auto data = Json::parse(mDraft, nullptr, true, true);
		if (data.contains(UTILS::PARENT_KEY) && !data.at(UTILS::PARENT_KEY).get<std::string>().empty()) {
			ImGui::TextWrapped("This prefab is a variant. Edit its inheritance patch in source JSON.");
		}
		else {
			DOCUMENT::ValidatePrefab(data);
			auto& objects = data.at("Objects");
			auto object = std::ranges::find_if(objects, [&](const auto& value) { return value.at("Id") == mSelected; });
			if (object == objects.end()) {
				ImGui::TextUnformatted("Select an object in the prefab hierarchy.");
			}
			else if (DOCUMENT::IsPrefabRef(*object)) {
				ImGui::TextWrapped(
					"Nested prefab: %s. Open the nested asset to edit its source.", object->at("Prefab").get_ref<const std::string&>().c_str());
			}
			else {
				bool changed = EditString(*object, "Name", "Name");
				changed |= EditString(*object, "Tag", "Tag");
				changed |= EditFlag(*object, "IsActive", "Active");
				ImGui::SameLine();
				changed |= EditFlag(*object, "IsVisible", "Visible");
				if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
					auto& transform = DOCUMENT::Transform(*object);
					changed |= EditVector(transform, "LocalPosition", "Position", 0.f);
					changed |= EditVector(transform, "LocalRotation", "Rotation", 0.f);
					changed |= EditVector(transform, "LocalScale", "Scale", 1.f);
				}
				for (const auto& component : object->at("Components")) {
					const auto type = DOCUMENT::ComponentTypeKey(component);
#if USE_LUA || USE_IKIGAI_SCRIPT
					if (IsScriptComponentKey(type)) {
						continue;
					}
#endif
					if (type != "TransformComponentType") {
						ImGui::BulletText("%s", component.at(type).get_ref<const std::string&>().c_str());
					}
				}
#if USE_LUA || USE_IKIGAI_SCRIPT
				changed |= DrawPrefabScripts(object->at("Components"), mScriptInspector);
#endif
				if (changed) {
					mDraft = data.dump(2);
					mDocument.record(Json(mDraft), ImGui::GetActiveID());
				}
			}
		}
	} catch (const std::exception& error) {
		ImGui::TextWrapped("%s", error.what());
		ImGui::TextUnformatted("Use Edit source JSON to repair this draft.");
	}
	if (!ImGui::GetActiveID()) {
		mDocument.endGesture();
	}
	ImGui::EndDisabled();
}
void PrefabSourceEditor::drawSource() {
	if (ImGui::InputTextMultiline("##prefab_json", &mDraft, ImVec2(-1, std::max(140.f, ImGui::GetContentRegionAvail().y)))) {
		mDocument.record(Json(mDraft), ImGui::GetActiveID());
	}
	if (!ImGui::GetActiveID()) {
		mDocument.endGesture();
	}
}

void PrefabSourceEditor::registerView([[maybe_unused]] UI::ViewHost& host) {
#if USE_JSON_VIEWS && !defined(OCULUS)
	mHost = &host;
	host.manageWindow(ViewPath);
	auto controller = std::make_shared<UI::Controller>();
	host.store.factories["prefab_source_editor"] = [controller] { return controller; };
	controller->properties["prefab.path"]
		= { UI::ValueType::String, [this] { return mInput; }, [this](const Json& value) { mInput = value.get<std::string>(); }, {} };
	controller->properties["prefab.title"] = { UI::ValueType::String, [this] { return title(); }, {}, {} };
	controller->properties["prefab.status"] = { UI::ValueType::String, [this] { return mStatus; }, {}, {} };
	// The view is already drawing. Opening the asset must not reload the active ViewInstance.
	controller->commands["prefab.open"] = { {}, [this](const Json&) { openDocument(mInput); } };
	controller->commands["prefab.reload"] = { {}, [this](const Json&) { reload(); } };
	controller->commands["prefab.save"] = { {}, [this](const Json&) { dispatch(ResourceAction::Save); } };
	controller->commands["prefab.saveAs"] = { {}, [this](const Json&) { dispatch(ResourceAction::SaveAs); } };
	controller->commands["prefab.validate"] = { {}, [this](const Json&) { validate(); } };
	controller->commands["prefab.reloadInstances"] = { {}, [this](const Json&) { reloadInstances(); } };
	controller->commands["prefab.undo"] = { {}, [this](const Json&) { dispatch(ResourceAction::Undo); } };
	controller->commands["prefab.redo"] = { {}, [this](const Json&) { dispatch(ResourceAction::Redo); } };
	host.registerWidget("prefab.hierarchy", [this](const UI::Node&, UI::Controller&) { drawHierarchy(); });
	host.registerWidget("prefab.fields", [this](const UI::Node&, UI::Controller&) { drawFields(); });
#endif
}
void PrefabSourceEditor::drawToolbar() {
	ImGui::TextUnformatted(title().c_str());
	ImGui::InputText("Asset", &mInput);
	if (ImGui::Button("Open")) {
		openDocument(mInput);
	}
	ImGui::SameLine();
	if (ImGui::Button("Reload source")) {
		reload();
	}
	ImGui::SameLine();
	if (ImGui::Button("Save")) {
		dispatch(ResourceAction::Save);
	}
	ImGui::SameLine();
	if (ImGui::Button("Save As")) {
		dispatch(ResourceAction::SaveAs);
	}
	if (ImGui::Button("Validate")) {
		validate();
	}
	ImGui::SameLine();
	if (ImGui::Button("Reload Instances")) {
		reloadInstances();
	}
	ImGui::SameLine();
	if (ImGui::Button("Undo")) {
		dispatch(ResourceAction::Undo);
	}
	ImGui::SameLine();
	if (ImGui::Button("Redo")) {
		dispatch(ResourceAction::Redo);
	}
	ImGui::TextWrapped("%s", mStatus.c_str());
}
void PrefabSourceEditor::draw() {
	bool handled = false;
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (mHost) {
		const auto found = mHost->store.windows.find(ViewPath);
		if (found != mHost->store.windows.end() && found->second.instance) {
			if (found->second.instance->open) {
				mVisible = true;
				mHost->drawWindow(ViewPath);
			}
			if (mVisible && !found->second.instance->open) {
				setVisible(false);
			}
			found->second.instance->open = mVisible;
			handled = true;
		}
	}
#endif
	if (!handled && mVisible) {
		bool visible = true;
		ImGui::SetNextWindowSize({ 900, 650 }, ImGuiCond_FirstUseEver);
		if (ImGui::Begin(WindowTitle, &visible)) {
			drawToolbar();
			if (ImGui::BeginChild("prefab_hierarchy", ImVec2(250.f, 0.f), true)) {
				drawHierarchy();
			}
			ImGui::EndChild();
			ImGui::SameLine();
			if (ImGui::BeginChild("prefab_fields")) {
				drawFields();
			}
			ImGui::EndChild();
		}
		ImGui::End();
		if (!visible) {
			setVisible(false);
		}
	}
	drawDialogs();
}
}
#endif
