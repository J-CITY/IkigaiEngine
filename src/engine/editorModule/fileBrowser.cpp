#include "fileBrowser.h"
#include "assetDependencyWindow.h"
#include "prefabEditor.h"

#include "editorRender.h"

#ifdef USE_EDITOR
#include <algorithm>
#include <filesystem>
#include <functional>

#include "IconsFontAwesome5.h"
#include "coreModule/config.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "resourceModule/contentPacks.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "shaderCompiler.h"
#include "utilsModule/stringUtils.h"

using namespace IKIGAI::EDITOR;

namespace {
// Converts a real path inside engine/user assets to a virtual FileSystem path ("/textures/...").
std::string ToVirtualPath(const std::string& realPath) {
	if (realPath.starts_with("/")) {
		return realPath;
	}
	auto normalize = [](const std::string& p) {
		auto s = std::filesystem::path(p).lexically_normal().string();
		std::replace(s.begin(), s.end(), '\\', '/');
		return s;
	};

	const auto path = normalize(realPath);
	std::vector<std::string> roots = {
		normalize(IKIGAI::Config::ROOT + IKIGAI::Config::USER_ASSETS_PATH),
		normalize(IKIGAI::Config::ROOT + IKIGAI::Config::ENGINE_ASSETS_PATH),
	};
	for (const auto& pack : IKIGAI::RESOURCES::ContentPackRoots(IKIGAI::Config::ROOT)) {
		roots.push_back(normalize(pack.generic_string()));
	}
	for (const auto& root : roots) {
		const auto prefix = root.back() == '/' ? root : root + "/";
		if (path.starts_with(prefix)) {
			return "/" + path.substr(prefix.length());
		}
	}
	return realPath;
}
void AssetActions(File::FileType extType, const std::string& assetPath, const std::string& fileName) {
	if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
		if (extType == File::FileType::SCENE || extType == File::FileType::MATERIAL || extType == File::FileType::TEXTURE_RES
			|| extType == File::FileType::SHADER_RES || extType == File::FileType::SHADER_SOURCE || extType == File::FileType::AUDIO_RES
			|| extType == File::FileType::MODEL_RES || extType == File::FileType::INPUT_RES || extType == File::FileType::TRACK_ANIM
			|| extType == File::FileType::STATE_GRAPH || extType == File::FileType::PARTICLE || extType == File::FileType::SPINE_GRAPH
			|| extType == File::FileType::RENDER_PIPELINE || extType == File::FileType::SHADER_GRAPH || extType == File::FileType::PREFAB
			|| (extType == File::FileType::SCRIPT && !assetPath.ends_with(".ikbc"))
#if USE_JSON_VIEWS && !defined(OCULUS)
			|| extType == File::FileType::PCG_GRAPH
#if USE_IKIGAI_SCRIPT
			|| extType == File::FileType::VISUAL_SCRIPT
#endif
#endif
#if USE_AI
			|| extType == File::FileType::BEHAVIOR_TREE
#endif
		) {
			EditorRender::GlobalState.mResPath = assetPath;
			EditorRender::GlobalState.mResType = extType;
		}
	}
	const char* payloadType = extType == File::FileType::SCRIPT || extType == File::FileType::VISUAL_SCRIPT ? "DND_SCRIPT_PATH"
		: extType == File::FileType::SHADER_RES																? "DND_SHADER_PATH"
		: extType == File::FileType::PREFAB																	? "DND_PREFAB_PATH"
		: extType == File::FileType::IMAGE || extType == File::FileType::TEXTURE_RES						? "DND_TEXTURE_PATH"
		: extType == File::FileType::MATERIAL																? "DND_MATERIAL_PATH"
		: extType == File::FileType::MODEL_RES || extType == File::FileType::MODEL							? "DND_MODEL_PATH"
																											: nullptr;
	if (payloadType && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoDisableHover)) {
		ImGui::SetDragDropPayload(payloadType, assetPath.c_str(), assetPath.size() + 1);
		ImGui::TextUnformatted(fileName.c_str());
		ImGui::EndDragDropSource();
	}
}
} // namespace

File::File(std::filesystem::path path, bool isDirectory)
	: path(path) {
	if (isDirectory) {
		type = FileType::DIR;
		ext = "dir";
	}
	else {
		type = File::GetFileType(path);
		ext = GetExtension(path);
	}
	file = path.filename();

	uid = static_cast<int>(ImHashStr(path.generic_string().c_str()));
}

File::FileType File::GetFileType(const std::filesystem::path& path) {
	auto ext = path.extension().string();
	ext = UTILS::ToLower(ext);
	if (ext == ".shadergraph") {
		return FileType::SHADER_GRAPH;
	}
	if (ext == ".ikgraph") {
		return FileType::VISUAL_SCRIPT;
	}
	if (ext == ".ik" || ext == ".ikbc" || ext == ".lua") {
		return FileType::SCRIPT;
	}
	if (ext == ".pcg") {
		return FileType::PCG_GRAPH;
	}
	if (ext == ".btree") {
		return FileType::BEHAVIOR_TREE;
	}
	if (ext == ".json") {
		if (UTILS::ToLower(path.filename().string()).ends_with(".prefab.json")) {
			return FileType::PREFAB;
		}
		if (path.filename() == "pipeline.json" || path.filename().string().ends_with(".pipeline.json")) {
			return FileType::RENDER_PIPELINE;
		}
		if (path.filename().string().ends_with(".particle.json")) {
			return FileType::PARTICLE;
		}
		for (auto parent = path.parent_path(); !parent.empty(); parent = parent.parent_path()) {
			if (parent.filename() == "scenes" && !path.string().ends_with(".prefab.json")) {
				return FileType::SCENE;
			}
			if (parent.filename() == "renderPipeline") {
				return FileType::RENDER_PIPELINE;
			}
			if (parent == parent.parent_path()) {
				break;
			}
		}
	}
	if (ext == "dir") {
		return FileType::DIR;
	}
	if (imageExt.contains(ext)) {
		return FileType::IMAGE;
	}
	if (objExt.contains(ext)) {
		return FileType::MODEL;
	}
	if (fontExt.contains(ext)) {
		return FileType::FONT;
	}
	if (materialExt.contains(ext)) {
		return FileType::MATERIAL;
	}
	if (textureResExt.contains(ext)) {
		return FileType::TEXTURE_RES;
	}
	if (shaderResExt.contains(ext)) {
		return FileType::SHADER_RES;
	}
	if (IsShaderSource(ext)) {
		return FileType::SHADER_SOURCE;
	}
	if (audioResExt.contains(ext)) {
		return FileType::AUDIO_RES;
	}
	if (modelResExt.contains(ext)) {
		return FileType::MODEL_RES;
	}
	if (inputResExt.contains(ext)) {
		return FileType::INPUT_RES;
	}
	if (trackAnimExt.contains(ext)) {
		return FileType::TRACK_ANIM;
	}
	if (stateGraphExt.contains(ext)) {
		return FileType::STATE_GRAPH;
	}
	if (spineGraphExt.contains(ext)) {
		return FileType::SPINE_GRAPH;
	}
	return FileType::TEXT;
}

std::string File::GetExtension(const std::filesystem::path& path) {
	auto ext = path.extension().string();
	ext = UTILS::ToLower(ext);
	return ext;
}

FileBrowserWindow::FileBrowserWindow(const std::string& path)
	: mPath(path)
	, mSelectedFolderPath(path)
	, mRoot(path, true) {
	if (auto* driver = RENDER::DriverInterface::Get()) {
		mTextureCache["__image__"] = driver->createTexture("/textures/Debug/Editor/image-white.png", true);
		mTextureCache["__dir__"] = driver->createTexture("/textures/Debug/Editor/folder-white.png", true);
		mTextureCache["__file__"] = driver->createTexture("/textures/Debug/Editor/file-white.png", true);
		mTextureCache["__font__"] = driver->createTexture("/textures/Debug/Editor/font-white.png", true);
		mTextureCache["__object__"] = driver->createTexture("/textures/Debug/Editor/cube-white.png", true);
	}
	refresh();
	mMountGeneration = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().generation();
}

void FileBrowserWindow::refresh() {
	initFileTree(mRoot);
	mSearchedFileTreeIds.clear();
	mFolderSnapshot.clear();
	mRefreshSearch = true;
}

void FileBrowserWindow::draw() {
	if (ImGui::Begin("Asset Browser###json-view/asset_browser", &mIsOpen)) {
		if (ImGui::Button("Refresh")) {
			refresh();
		}
		ImGui::SameLine();
		ImGui::InputText("Filter folder", &searchInFolder);
		drawContents();
	}
	ImGui::End();
}

void FileBrowserWindow::drawContents() {
	auto& fs = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
	if (fs.generation() != mMountGeneration) {
		mMountGeneration = fs.generation();
		refresh();
	}
	DrawAssetDependencies();
	ImGui::SameLine();
	ImGui::SetNextItemWidth(130);
	const char* types[] = { "All types", "Scenes", "Prefabs", "Models", "Materials", "Textures", "Audio", "Particles", "Shader Graphs",
		"Render Graphs", "Behavior Trees", "Timelines", "PCG Graphs", "Scripts", "Visual Scripts", "GLSL and Shaders" };
	ImGui::Combo("##type", &mTypeFilter, types, IM_ARRAYSIZE(types));
	if (createRenderGraph) {
		ImGui::SameLine();
		if (ImGui::SmallButton("New Render Graph")) {
			createRenderGraph((std::filesystem::path(mSelectedFolderPath) / "new.pipeline.json").generic_string());
		}
	}
	if (createShaderGraph) {
		ImGui::SameLine();
		if (ImGui::SmallButton("New Shader Graph")) {
			createShaderGraph((std::filesystem::path(mSelectedFolderPath) / "new.shadergraph").generic_string());
		}
		ImGui::SetItemTooltip("Create a shader graph with a save path in the selected folder.");
	}
	if (createPcgGraph) {
		ImGui::SameLine();
		if (ImGui::SmallButton("New PCG")) {
			createPcgGraph((std::filesystem::path(mSelectedFolderPath) / "new.pcg").generic_string());
		}
		ImGui::SetItemTooltip("Create a procedural content graph in the selected folder.");
	}
	if (createVisualScript) {
		if (ImGui::GetItemRectMax().x + ImGui::CalcTextSize("New Visual Script").x + ImGui::GetStyle().ItemSpacing.x
				+ ImGui::GetStyle().FramePadding.x * 2
			< ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x) {
			ImGui::SameLine();
		}
		if (ImGui::SmallButton("New Visual Script")) {
			const auto folder = mSelectedFolderPath == "/scripts" || mSelectedFolderPath.starts_with("/scripts/") ? mSelectedFolderPath : "/scripts";
			createVisualScript((std::filesystem::path(folder) / "initialize.ikgraph").generic_string());
		}
		ImGui::SetItemTooltip("Create an IkigaiScript graph under /scripts.");
	}
	if (!mSelectedPath.empty()) {
		ImGui::SameLine();
		if (ImGui::SmallButton("Copy VFS path")) {
			ImGui::SetClipboardText(mSelectedPath.c_str());
		}
		ImGui::SetItemTooltip("%s", mSelectedPath.c_str());
		if (inspectImport && UTILS::ToLower(mSelectedPath).ends_with(".png")) {
			if (ImGui::SmallButton("Import settings")) {
				inspectImport(ToVirtualPath(mSelectedPath));
			}
			ImGui::SetItemTooltip("Open PNG import, validation and cooking in Build Manager.");
		}
	}
	if (ImGui::BeginTable("File Browser Table", 2, ImGuiTableFlags_Reorderable | ImGuiTableFlags_Resizable)) {
		ImGui::TableNextRow();
		ImGui::TableNextColumn();

		ImGui::Text("Search: ");
		ImGui::SameLine();
		const bool changed = ImGui::InputText("##search_in_file_tree", &mTreeSearch);
		ImGui::BeginChild("##fileTree_child_win");
		if (changed || mRefreshSearch) {
			mRefreshSearch = false;
			mSearchedFileTreeIds.clear();
			if (!mTreeSearch.empty()) {
				std::function<void(File&)> closeAll;
				closeAll = [&closeAll, this](File& root) {
					for (auto& obj : root.files) {
						closeAll(obj);
						ImGui::TreeNodeSetOpen(obj.uid, false);
					}
					ImGui::TreeNodeSetOpen(root.uid, false);
				};
				closeAll(mRoot);

				const auto query = UTILS::ToLower(mTreeSearch);
				std::function<bool(File&)> expandAll;
				expandAll = [&expandAll, &query, this](File& root) -> bool {
					if (root.type == File::FileType::DIR && !root.listed) {
						initFileTree(root);
					}
					bool matched = false;
					for (auto& obj : root.files) {
						const auto foundInName = UTILS::ToLower(obj.file.string()).find(query) != std::string::npos;
						const auto res = expandAll(obj);
						if (foundInName) {
							ImGui::TreeNodeSetOpen(obj.uid, true);
							mSearchedFileTreeIds.insert(obj.uid);
							matched = true;
						}
						if (res) {
							ImGui::TreeNodeSetOpen(obj.uid, true);
							matched = true;
						}
					}
					return matched;
				};
				if (expandAll(mRoot)) {
					ImGui::TreeNodeSetOpen(mRoot.uid, true);
				}
			}
		}

		drawItem(mRoot);
		ImGui::EndChild();

		ImGui::TableNextColumn();
		drawFolder(mSelectedFolderPath);

		ImGui::EndTable();
	}
}

void FileBrowserWindow::initFileTree(File& fileTree) {
	fileTree.files.clear();
	fileTree.listed = true;
	auto& fs = IKIGAI::RESOURCES::ServiceManager::Get<IKIGAI::RESOURCES::FileSystem>();
	for (const auto& entry : fs.listDirectory(fileTree.path.generic_string())) {
		fileTree.files.emplace_back(entry.path, entry.isDirectory);
	}
}

void FileBrowserWindow::drawFolder(std::string_view path) {
	const int sliderSize = 200;

	std::optional<std::string> newPath;

	ImGui::BeginChild("##FolderBar", ImVec2(0, 30));
	ImGui::TextUnformatted(path.data(), path.data() + path.size());
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_ARROW_LEFT)) { // back
		if (!mHistory.empty()) {
			newPath = mHistory.top();
			mHistory.pop();
		}
	}
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_ARROW_UP)) { // level up
		std::filesystem::path p = mSelectedFolderPath;
		if (mSelectedFolderPath != mPath) {
			mHistory.push(mSelectedFolderPath);
			newPath = p.parent_path().generic_string();
		}
	}

	ImGui::SameLine(std::max(1.0f, ImGui::GetWindowWidth() - sliderSize));
	ImGui::PushItemWidth(sliderSize);
	ImGui::SliderInt("##FSize", &mElementSize, 20, 150);
	ImGui::PopItemWidth();
	ImGui::EndChild();

	ImGui::BeginChild("##FolderFiles", ImVec2(0, 0));
	const auto winSize = ImGui::GetWindowSize();
	// const float col0Size = ImGui::GetColumnWidth(0);
	// const float col1Size = winSize.x - col0Size;
	// ImGui::SetColumnWidth(1, col1Size);
	auto cols = static_cast<int>(winSize.x / (mElementSize + 15));
	if (cols <= 0) {
		cols = 1;
	}
	// ImGui::Columns(static_cast<int>(col1Size / elementSize));
	int i = 0;

	auto& fs = IKIGAI::RESOURCES::ServiceManager::Get<IKIGAI::RESOURCES::FileSystem>();
	const auto now = std::chrono::steady_clock::now();
	if (path != mFolderSnapshot || now >= mNextScan) {
		if (path != mFolderSnapshot) {
			std::erase_if(mTextureCache, [](const auto& entry) { return entry.first.starts_with("/"); });
		}
		mEntries.clear();
		for (const auto& entry : fs.listDirectory(std::string(path))) {
			mEntries.emplace_back(entry.path, entry.isDirectory);
		}
		mFolderSnapshot = path;
		mNextScan = now + std::chrono::seconds(1);
	}
	const auto query = UTILS::ToLower(searchInFolder);
	int previewsLeft = 2;
	for (const auto& item : mEntries) {
		const auto extType = item.type;
		const bool isDirectory = extType == File::FileType::DIR;
		const auto fileName = item.file.string();
		const auto assetPath = item.path.generic_string();
		if (!query.empty() && UTILS::ToLower(fileName).find(query) == std::string::npos) {
			continue;
		}
		const bool matches[] = { true, extType == File::FileType::SCENE, extType == File::FileType::PREFAB,
			extType == File::FileType::MODEL || extType == File::FileType::MODEL_RES, extType == File::FileType::MATERIAL,
			extType == File::FileType::IMAGE || extType == File::FileType::TEXTURE_RES, extType == File::FileType::AUDIO_RES,
			extType == File::FileType::PARTICLE, extType == File::FileType::SHADER_GRAPH, extType == File::FileType::RENDER_PIPELINE,
			extType == File::FileType::BEHAVIOR_TREE, extType == File::FileType::TRACK_ANIM, extType == File::FileType::PCG_GRAPH,
			extType == File::FileType::SCRIPT, extType == File::FileType::VISUAL_SCRIPT,
			extType == File::FileType::SHADER_RES || extType == File::FileType::SHADER_SOURCE };
		if (!isDirectory && !matches[mTypeFilter]) {
			continue;
		}
		ImGui::PushID(assetPath.c_str());
		ImGui::BeginGroup();
		std::string imPath;
		switch (extType) {
		case File::FileType::DIR:
			imPath = "__dir__";
			break;
		case File::FileType::IMAGE: {
			imPath = "__image__";
			if (mTextureCache.contains("__image__") && !mTextureCache.contains(assetPath) && previewsLeft > 0
				&& ImGui::IsRectVisible(ImVec2(mElementSize, mElementSize))) {
				--previewsLeft;
				try {
					mTextureCache[assetPath] = RENDER::DriverInterface::Get()->createTexture(assetPath, true);
				} catch (const std::exception&) {
					mTextureCache[assetPath] = nullptr;
				}
			}
			if (auto cached = mTextureCache.find(assetPath); cached != mTextureCache.end() && cached->second) {
				imPath = assetPath;
			}
			break;
		}
		case File::FileType::MODEL_RES:
		case File::FileType::MODEL:
			imPath = "__object__";
			break;
		case File::FileType::TEXT:
			imPath = "__file__";
			break;
		case File::FileType::FONT:
			imPath = "__font__";
			break;
		default:
			imPath = "__file__";
			break;
		}

		if (ImGui::Selectable("##asset", assetPath == mSelectedPath, 0, ImVec2(mElementSize, mElementSize))) {
			mSelectedPath = assetPath;
			if (!isDirectory) {
				SelectDependencyAsset(ToVirtualPath(assetPath));
			}
		}

		if (isDirectory) {
			if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
				mHistory.push(mSelectedFolderPath);
				newPath = assetPath;
			}
		}
		else {
			AssetActions(extType, assetPath, fileName);
			if (inspectImport && UTILS::ToLower(fileName).ends_with(".png") && ImGui::BeginPopupContextItem("PNG actions")) {
				if (ImGui::MenuItem("Import, validate or cook...")) {
					mSelectedPath = assetPath;
					inspectImport(ToVirtualPath(assetPath));
				}
				ImGui::EndPopup();
			}
		}
		auto pos = ImGui::GetCursorPos();
		ImGui::SetCursorPos(ImVec2(pos.x, pos.y - mElementSize));
		if (auto icon = mTextureCache.find(imPath); icon != mTextureCache.end() && icon->second) {
			ImGui::Image((ImTextureID)icon->second->getImguiId(), { static_cast<float>(mElementSize), static_cast<float>(mElementSize) },
				ImVec2(0, 1), ImVec2(1, 0));
		}
		else {
			ImGui::Dummy(ImVec2(mElementSize, mElementSize));
		}
		ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + 100);
		ImGui::TextUnformatted(fileName.c_str());
		ImGui::PopTextWrapPos();

		ImGui::EndGroup();
		i = (i + 1) % cols;
		if (i) {
			ImGui::SameLine();
		}
		// ImGui::NextColumn();
		ImGui::PopID();
	}
	ImGui::EndChild();
	// ImGui::Columns(2);
	if (newPath) {
		mSelectedPath.clear();
		mSelectedFolderPath = newPath.value();
	}
}

void FileBrowserWindow::drawItem(File& file) {
	ImGui::PushID(("fileTree_" + std::to_string(file.uid)).c_str());
	auto path = file.path.generic_string();
	ImGuiTreeNodeFlags nodeFlags = ImGuiTreeNodeFlags_AllowOverlap;
	if (path == mSelectedFolderPath || path == mSelectedPath) {
		nodeFlags |= ImGuiTreeNodeFlags_Selected;
	}
	bool isDirectory = file.type == File::FileType::DIR;
	if (!isDirectory) {
		nodeFlags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
	}
	else {
		nodeFlags |= ImGuiTreeNodeFlags_None;
	}
	const auto fileName = std::filesystem::path(path).filename().string();
	const std::string name = fileName.empty() ? "assets" : fileName;
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 0.0f, 0.0f });
	bool inSearch = mSearchedFileTreeIds.contains(file.uid);
	if (inSearch) {
		ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextLink));
	}
	bool nodeIsOpen = ImGui::TreeNodeBehavior(file.uid, nodeFlags, name.c_str());
	if (inSearch) {
		ImGui::PopStyleColor();
	}
	ImGui::PopStyleVar();

	// ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{ 5.0f, 5.0f });
	// if (ImGui::BeginPopupContextItem("__SCENE_TREE_CONTEXTMENU__")) {
	//	if (ImGui::MenuItem("Create new")) {
	//
	//	}
	//	if (ImGui::MenuItem("Delete")) {
	//
	//	}
	//
	//	ImGui::EndPopup();
	// }
	// ImGui::PopStyleVar();

	// ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{ 10.0f, 10.0f });
	// if (ImGui::BeginDragDropSource()) {
	//	ImGui::SetDragDropPayload("__SCENE_NODE_DRAG__", &node, sizeof(IKIGAI::ECS::Object*));
	//	ImGui::TextUnformatted(name.c_str());
	//	ImGui::EndDragDropSource();
	// }
	// ImGui::PopStyleVar();

	// if (ImGui::BeginDragDropTarget()) {
	//	if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("__SCENE_NODE_DRAG__")) {
	//		auto other = *static_cast<IKIGAI::ECS::Object**>(payload->Data);
	//
	//		//change node parent
	//		auto parent = other->getParent();
	//		if (parent) {
	//			//parent->removeChild(other);
	//			//other->setParent(nullptr);
	//		}
	//		//node.second->addChild(other);
	//	}
	//	ImGui::EndDragDropTarget();
	// }

	if (!isDirectory && ImGui::IsItemClicked()) {
		mSelectedPath = path;
		SelectDependencyAsset(path);
		if (file.path.parent_path().generic_string() != mSelectedFolderPath) {
			mHistory.push(mSelectedFolderPath);
			mSelectedFolderPath = file.path.parent_path().generic_string();
		}
	}
	if (!isDirectory) {
		AssetActions(file.type, path, fileName);
	}
	if (isDirectory && ImGui::IsItemClicked()) {
		mHistory.push(mSelectedFolderPath);
		mSelectedPath.clear();
		mSelectedFolderPath = path.empty() ? "/" : path;
	}
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 0.0f, 0.0f });
	ImGui::InvisibleButton("__NODE_ORDER_SET__", { -1, 5 });
	ImGui::PopStyleVar();

	// if (ImGui::BeginDragDropTarget()) {
	//	if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("__SCENE_NODE_DRAG__")) {
	//		auto other = *static_cast<IKIGAI::ECS::Object**>(payload->Data);
	//		if (node.get() != other && node->getParent()) {
	//			auto parent = other->getParent();
	//			if (parent) {
	//				//parent->removeChild(other);
	//				//other->setParent(nullptr);
	//			}
	//			//node.second->getParent()->addChild(other->getID(), other, i + 1);
	//		}
	//	}
	//	ImGui::EndDragDropTarget();
	// }

	if (isDirectory && nodeIsOpen) {
		if (!file.listed) {
			initFileTree(file);
		}
		for (auto& entry : file.files) {
			drawItem(entry);
		}
		ImGui::TreePop();
	}
	ImGui::PopID();
}
#endif
