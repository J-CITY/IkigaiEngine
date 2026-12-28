#pragma once
#include "editorWindow.h"
#ifdef USE_EDITOR
#include <chrono>
#include <filesystem>
#include <functional>
#include <list>
#include <ostream>
#include <set>
#include <stack>
#include <string>
#include <unordered_map>
#include <vector>
namespace IKIGAI {
namespace RENDER {
	class TextureInterface;
}
}

namespace IKIGAI::EDITOR {

struct File {
	enum class FileType {
		DIR,
		SCENE,
		IMAGE,
		MODEL,
		TEXT,
		FONT,
		MATERIAL,
		TEXTURE_RES,
		SHADER_RES,
		SHADER_SOURCE,
		AUDIO_RES,
		MODEL_RES,
		INPUT_RES,
		TRACK_ANIM,
		STATE_GRAPH,
		SPINE_GRAPH,
		RENDER_PIPELINE,
		PARTICLE,
		SHADER_GRAPH,
		PREFAB,
		BEHAVIOR_TREE,
		PCG_GRAPH,
		SCRIPT,
		VISUAL_SCRIPT,
	};
	FileType type;
	std::filesystem::path path;
	std::filesystem::path file;
	std::string ext;
	std::list<File> files;
	bool listed = false;

	int uid = 0;
	File(std::filesystem::path path, bool isDirectory = false);

private:
	inline static std::set<std::string> imageExt = { ".png", ".jpg", ".jpeg", ".tga", ".dds" };
	inline static std::set<std::string> objExt = { ".obj", ".fbx", ".dae", ".glb", ".gltf" };
	inline static std::set<std::string> fontExt = { ".ttf" };
	inline static std::set<std::string> materialExt = { ".mat" };
	inline static std::set<std::string> textureResExt = { ".texture" };
	inline static std::set<std::string> shaderResExt = { ".shader" };
	inline static std::set<std::string> audioResExt = { ".sound" };
	inline static std::set<std::string> modelResExt = { ".model" };
	inline static std::set<std::string> inputResExt = { ".input" };
	inline static std::set<std::string> trackAnimExt = { ".trackanim" };
	inline static std::set<std::string> stateGraphExt = { ".stategraph" };
	inline static std::set<std::string> spineGraphExt = { ".spinegraph" };

public:
	static FileType GetFileType(const std::filesystem::path& path);
	static std::string GetExtension(const std::filesystem::path& path);
};
inline std::ostream& operator<<(std::ostream& os, File::FileType type) {
	return os << static_cast<int>(type);
}

class FileBrowserWindow : public EditorWindow {
	std::string mPath;
	std::string mSelectedFolderPath;
	std::stack<std::string> mHistory;
	int mElementSize = 100;

	File mRoot;
	std::set<int> mSearchedFileTreeIds;
	std::unordered_map<std::string, std::shared_ptr<RENDER::TextureInterface>> mTextureCache;

public:
	FileBrowserWindow(const std::string& path);
	virtual ~FileBrowserWindow() override = default;
	void draw() override;
	void drawContents();
	void refresh();
	std::string searchInFolder;
	std::function<void(std::string)> createShaderGraph {};
	std::function<void(std::string)> createPcgGraph {};
	std::function<void(std::string)> createVisualScript {};
	std::function<void(std::string)> inspectImport {};
	std::function<void(std::string)> createRenderGraph {};

private:
	std::string mSelectedPath;
	std::string mFolderSnapshot;
	std::string mTreeSearch;
	std::vector<File> mEntries;
	std::chrono::steady_clock::time_point mNextScan {};
	uint64_t mMountGeneration = 0;
	int mTypeFilter = 0;
	bool mRefreshSearch = false;
	void initFileTree(File& fileTree);
	void drawFolder(std::string_view path);
	void drawItem(File& file);
};
}
#endif
