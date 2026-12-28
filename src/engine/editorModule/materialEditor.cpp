#include "materialEditor.h"

#ifdef USE_EDITOR
#include "imgui.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"
#include "pbrMaterialEditor.h"
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/backends/interface/materialInterface.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/jsonLoader.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/serviceManager.h"
#if USE_JSON_VIEWS && !defined(OCULUS)
#include "imguiViewsModule/viewHost.h"
#endif
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	using Material = RENDER::MaterialResource;
	using Json = nlohmann::json;
	using Files = RESOURCES::FileSystem;
	constexpr auto viewPath = "/ui/windows/material-editor.json";
	constexpr auto windowTitle = "Material Editor###json-view/material_editor";

	Material parseMaterial(const std::string& path, const std::string& bytes) {
		auto loaded = UTILS::FromJsonStr<Material>(bytes, path);
		if (loaded.isErr()) {
			throw std::runtime_error(path + " " + loaded.unwrapErr().text);
		}
		auto result = loaded.unwrap();
		result.path = path;
		return result;
	}
	Material readParent(const Material& draft) {
		if (draft.parentPath.empty()) {
			return {};
		}
		return parseMaterial(draft.parentPath, ResourceDocument::read(draft.parentPath));
	}
	auto cachedMaterial(const std::string& path) -> std::shared_ptr<RENDER::MaterialInterface> {
		if (!path.empty() && RESOURCES::ServiceManager::Check<RESOURCES::MaterialLoader>()) {
			auto cache = RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().getResources();
			if (auto item = cache.find(path); item != cache.end()) {
				return item->second.lock();
			}
		}
		return {};
	}
	auto prepare(const Material& material) -> std::shared_ptr<RENDER::MaterialInterface> {
		auto* driver = RENDER::DriverInterface::Get();
		if (!driver) {
			return {};
		}
		auto result = driver->createMaterial(material);
		if (!result || !result->hasShader()) {
			throw std::runtime_error("Cannot prepare the material with this shader");
		}
		return result;
	}
}

const RENDER::MaterialResource& MaterialEditor::draft() const {
	return mDraft;
}

std::string MaterialEditor::title() const {
	if (mDocument.empty()) {
		return "Open a .mat or create a material";
	}
	return (mDocument.path().empty() ? std::string("Untitled material") : mDocument.path()) + (mDocument.dirty() ? " *" : "");
}
bool MaterialEditor::focused() const {
	return resourceWindowFocused(windowTitle);
}
void MaterialEditor::show() {
	if (mVisible) {
		return;
	}
	mVisible = true;
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (mHost) {
		mHost->open(viewPath);
	}
#endif
}
void MaterialEditor::open(std::string path, std::shared_ptr<RENDER::MaterialInterface> material) {
	show();
	if (!mDocument.empty() && ((!path.empty() && path == mDocument.path()) || (material && mLive == material))) {
		if (material) {
			mLive = std::move(material);
		}
		return;
	}
	requestReplace([this, path = std::move(path), material = std::move(material)] { load(path, material); });
}
void MaterialEditor::load(const std::string& path, std::shared_ptr<RENDER::MaterialInterface> material) {
	std::optional<std::string> source;
	Material next;
	const auto normalized = path.empty() ? std::string() : Files::normalizePath(path);
	if (!normalized.empty() && normalized.ends_with(".mat") && (!material || RESOURCES::ServiceManager::Get<Files>().isFileExist(normalized))) {
		source = ResourceDocument::read(normalized);
		next = parseMaterial(normalized, *source);
		if (!material) {
			material = cachedMaterial(normalized);
		}
	}
	else if (material) {
		next = material->getDescriptor();
		next.path.clear();
	}
	else {
		throw std::runtime_error("Expected a .mat path");
	}
	auto parent = readParent(next);
	mDocument.reset(next.path, serde::serialize<Json>(next), std::move(source));
	mLive = std::move(material);
	mDraft = std::move(next);
	mParent = std::move(parent);
	mInput = mDraft.path;
	mCheckedShader.clear();
	checkShader();
	mStatus = "Changes stay in the draft until Apply or Save.";
}
void MaterialEditor::newMaterial() {
	show();
	requestReplace([this] {
		Material next;
		next.ShaderPath = "/shaders/render/portable/gbufferLayered.shader";
		next.NeedFileWatch = true;
		next.Uniforms["data_UBOu_Albedo"] = MATH::Vector4f { .75f, .75f, .75f, 1.f };
		next.Uniforms["data_UBOu_Metallic"] = 0.f;
		next.Uniforms["data_UBOu_Roughness"] = .5f;
		next.Uniforms["data_UBOu_TextureTiling"] = MATH::Vector2f { 1, 1 };
		next.Uniforms["data_UBOu_TextureOffset"] = MATH::Vector2f {};
		mDocument.reset({}, serde::serialize<Json>(next), std::nullopt);
		mDraft = std::move(next);
		mLive.reset();
		mParent = {};
		mInput.clear();
		mStatus = "New PBR material. Save to a new .mat path.";
		checkShader();
	});
}
void MaterialEditor::close() {
	requestReplace([this] {
		mVisible = false;
		mPreviewRequested = false;
#if USE_JSON_VIEWS && !defined(OCULUS)
		if (mHost) {
			auto it = mHost->store.windows.find(viewPath);
			if (it != mHost->store.windows.end() && it->second.instance) {
				it->second.instance->open = false;
			}
		}
#endif
		mDocument = {};
		mDraft = {};
		mParent = {};
		mLive.reset();
		mInput.clear();
		mStatus.clear();
	});
}
void MaterialEditor::reload() {
	if (mDocument.path().empty()) {
		mStatus = "Save the material before reloading.";
		return;
	}
	requestReplace([this] {
		load(mDocument.path(), mLive);
		if (mLive) {
			publish(prepare(mDraft));
		}
		mStatus = "Reloaded from disk";
	});
}
void MaterialEditor::restored() {
	auto data = mDocument.current();
	mDraft = serde::deserialize<Material>(data);
	mDraft.path = mDocument.path();
	checkShader();
	mStatus = "Draft restored. Apply to update shared instances.";
}
void MaterialEditor::checkShader() {
	mCheckedShader = mDraft.ShaderPath;
	mLayers = false;
	mShaderError.clear();
	try {
		if (!mCheckedShader.ends_with(".shader")) {
			throw std::runtime_error("Select a .shader file");
		}
		auto shader = UTILS::FromJson<RENDER::ShaderResource>(mCheckedShader);
		if (shader.isErr()) {
			throw std::runtime_error(shader.unwrapErr().text);
		}
		const auto& descriptor = shader.unwrap();
		mLayers = descriptor.supportsPbrLayers;
		bool vertex = descriptor.paths.contains("VERTEX");
		bool fragment = descriptor.paths.contains("FRAGMENT");
		for (const auto& stage : descriptor.Shaders) {
			vertex |= stage.Stage == RENDER::ShaderType::VERTEX;
			fragment |= stage.Stage == RENDER::ShaderType::FRAGMENT;
		}
		if (!vertex || !fragment) {
			throw std::runtime_error("A mesh material needs a vertex and a fragment shader.");
		}
	} catch (const std::exception& error) {
		mShaderError = error.what();
	}
}
void MaterialEditor::checkParent() const {
	if (!mShaderError.empty()) {
		throw std::runtime_error(mShaderError);
	}
	if (!mLayers && mDraft.PbrLayers.requiresLayeredShader()) {
		throw std::runtime_error("Choose a shader that supports PBR layers");
	}
	if (!mDraft.parentPath.empty() && serde::serialize<Json>(readParent(mDraft)) != serde::serialize<Json>(mParent)) {
		throw std::runtime_error("Parent changed. Reload before editing this instance.");
	}
}
void MaterialEditor::publish(const std::shared_ptr<RENDER::MaterialInterface>& replacement) {
	if (!mLive) {
		mLive = cachedMaterial(mDraft.path);
	}
	if (mLive && (!replacement || !mLive->adoptReloadedMaterial(*replacement))) {
		throw std::runtime_error("Cannot update the live material");
	}
}
void MaterialEditor::apply() {
	if (busy() || mDocument.empty()) {
		return;
	}
	run([this] {
		checkShader();
		checkParent();
		(void)RESOURCES::MaterialLoader::Serialize(mDraft);
		publish(prepare(mDraft));
		mStatus = mLive ? "Applied to all users. File unchanged." : "No live users. Save and assign the material to a model.";
	});
}
std::string MaterialEditor::suggestedPath() const {
	auto path = mDocument.path();
	return path.empty() ? "/materials/new.mat" : path.substr(0, path.size() - 4) + "-copy.mat";
}
void MaterialEditor::saveChild() {
	if (busy() || mDocument.empty()) {
		return;
	}
	if (mDocument.path().empty()) {
		mStatus = "Save a base material first.";
		return;
	}
	saveAs(SaveMode::Child, suggestedPath());
}
void MaterialEditor::save(const std::string& path, SaveMode mode) {
	const auto target = Files::normalizePath(path);
	if (!target.ends_with(".mat") || target.ends_with("/.mat")) {
		throw std::runtime_error("Enter a .mat filename");
	}
	if (mode != SaveMode::Save && target == mDocument.path()) {
		throw std::runtime_error("Choose a new material path");
	}
	checkShader();
	checkParent();
	auto candidate = mDraft;
	candidate.path = target;
	if (mode == SaveMode::Child) {
		mDocument.verifySource();
		candidate.parentPath = mDocument.path();
	}
	auto bytes = RESOURCES::MaterialLoader::Serialize(candidate).dump(2);
	auto replacement = prepare(candidate);
	mDocument.write(target, std::move(bytes), serde::serialize<Json>(candidate));
	mReplacement = std::move(replacement);
	mStatus = "Saving " + target;
}
void MaterialEditor::saved() {
	auto replacement = std::exchange(mReplacement, {});
	if (mDraft.path != mDocument.path()) {
		mLive.reset();
		restored();
		mParent = readParent(mDraft);
		mInput = mDocument.path();
	}
	else {
		publish(replacement);
	}
	mStatus = "Saved " + mDocument.path();
}

void MaterialEditor::drawProperties() {
	if (mDocument.empty()) {
		ImGui::TextWrapped("Double-click a material in Asset Browser, or use New to start with a PBR material.");
		return;
	}
	ImGui::BeginDisabled(busy());
	ImGui::PushID("material_fields");
	ImGui::BeginDisabled(!mDraft.parentPath.empty());
	ImGui::SetNextItemWidth(-65);
	ImGui::InputText("Shader", &mDraft.ShaderPath);
	if (mDraft.parentPath.empty() && ImGui::BeginDragDropTarget()) {
		if (const auto* payload = ImGui::AcceptDragDropPayload("DND_SHADER_PATH"); payload && payload->DataSize > 1) {
			mDraft.ShaderPath.assign(static_cast<const char*>(payload->Data), payload->DataSize - 1);
		}
		ImGui::EndDragDropTarget();
	}
	const bool editingPath = ImGui::IsItemActive();
	ImGui::EndDisabled();
	if (!editingPath && mCheckedShader != mDraft.ShaderPath) {
		checkShader();
	}
	if (!mShaderError.empty()) {
		ImGui::TextWrapped("%s", mShaderError.c_str());
	}
	ImGui::BeginDisabled(!openShader || !mDraft.ShaderPath.ends_with(".shader"));
	if (ImGui::SmallButton("Edit GLSL")) {
		openShader(mDraft.ShaderPath);
	}
	ImGui::EndDisabled();
	if (mDraft.parentPath.empty()) {
		ImGui::SameLine();
	}
	if (mDraft.parentPath.empty() && ImGui::SmallButton("PBR shader")) {
		mDraft.ShaderPath = "/shaders/render/portable/gbufferLayered.shader";
		checkShader();
	}
	if (mDraft.parentPath.empty()) {
		ImGui::TextDisabled("Drop a .shader on the field above");
	}
	run([this] { DrawMaterialFields(mDraft, mParent, mLayers); });
	const unsigned active = ImGui::GetActiveID();
	if (!active) {
		mDocument.endGesture();
	}
	run([&] { mDocument.record(serde::serialize<Json>(mDraft), active); });
	ImGui::PopID();
	ImGui::EndDisabled();
}

void MaterialEditor::registerView([[maybe_unused]] UI::ViewHost& host) {
#if USE_JSON_VIEWS && !defined(OCULUS)
	mHost = &host;
	host.manageWindow(viewPath);
	auto controller = std::make_shared<UI::Controller>();
	host.store.factories["material_editor"] = [controller] { return controller; };
	controller->properties["material.path"]
		= { UI::ValueType::String, [this] { return mInput; }, [this](const Json& value) { mInput = value.get<std::string>(); }, {} };
	controller->properties["material.title"] = { UI::ValueType::String, [this] { return title(); }, {}, {} };
	controller->properties["material.status"] = { UI::ValueType::String, [this] { return mStatus; }, {}, {} };
	controller->commands["material.new"] = { {}, [this](const Json&) { newMaterial(); } };
	controller->commands["material.open"] = { {}, [this](const Json&) { open(mInput); } };
	controller->commands["material.reload"] = { {}, [this](const Json&) { reload(); } };
	controller->commands["material.save"] = { {}, [this](const Json&) { dispatch(ResourceAction::Save); } };
	controller->commands["material.saveAs"] = { {}, [this](const Json&) { dispatch(ResourceAction::SaveAs); } };
	controller->commands["material.child"] = { {}, [this](const Json&) { saveChild(); } };
	controller->commands["material.apply"] = { {}, [this](const Json&) { apply(); } };
	controller->commands["material.undo"] = { {}, [this](const Json&) { dispatch(ResourceAction::Undo); } };
	controller->commands["material.redo"] = { {}, [this](const Json&) { dispatch(ResourceAction::Redo); } };
	host.registerWidget("material.properties", [this](const UI::Node&, UI::Controller&) { drawProperties(); });
	host.registerWidget("material.preview", [this](const UI::Node&, UI::Controller&) { drawPreview(); });
#endif
}
void MaterialEditor::drawToolbar() {
	ImGui::TextUnformatted(title().c_str());
	ImGui::InputText("Asset", &mInput);
	if (ImGui::Button("Open")) {
		open(mInput);
	}
	ImGui::SameLine();
	if (ImGui::Button("New")) {
		newMaterial();
	}
	ImGui::SameLine();
	if (ImGui::Button("Reload")) {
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
	ImGui::SameLine();
	if (ImGui::Button("Child")) {
		saveChild();
	}
	ImGui::SameLine();
	if (ImGui::Button("Apply")) {
		apply();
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
void MaterialEditor::draw() {
	bool handled = false;
#if USE_JSON_VIEWS && !defined(OCULUS)
	if (mHost) {
		const auto found = mHost->store.windows.find(viewPath);
		if (found != mHost->store.windows.end() && found->second.instance) {
			auto& visible = found->second.instance->open;
			if (!mVisible && visible) {
				mVisible = true;
			}
			if (mVisible && visible) {
				mHost->drawWindow(viewPath);
			}
			if (mVisible && !visible) {
				close();
			}
			visible = mVisible;
			handled = true;
		}
	}
#endif
	if (!handled && mVisible) {
		bool visible = true;
		ImGui::SetNextWindowSize({ 730, 680 }, ImGuiCond_FirstUseEver);
		if (ImGui::Begin(windowTitle, &visible)) {
			drawToolbar();
			drawPreview();
			drawProperties();
		}
		ImGui::End();
		if (!visible) {
			close();
		}
	}
	drawDialogs();
}
}
#endif
