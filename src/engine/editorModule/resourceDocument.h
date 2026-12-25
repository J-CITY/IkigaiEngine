#pragma once
#ifdef USE_EDITOR
#include <functional>
#include <future>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

namespace IKIGAI::EDITOR {
// History contains the full, resolved document. The bytes on disk can be a compact patch.
class ResourceDocument {
public:
	using Json = nlohmann::json;
	static std::string read(const std::string& path);
	void reset(std::string path, Json initial, std::optional<std::string> source);
	void record(Json next, unsigned gesture = 0);
	void endGesture();
	bool undo();
	bool redo();
	void verifySource() const;
	bool dirty() const;
	bool empty() const;
	bool saving() const;
	bool canUndo() const;
	bool canRedo() const;
	const std::string& path() const;
	const Json& current() const;
	void write(std::string target, std::string bytes, Json snapshot);
	void writeExact(std::string target, std::string bytes, Json snapshot);
	bool finishWrite();

private:
	std::string mPath {};
	std::optional<std::string> mSource {};
	std::vector<Json> mHistory {};
	size_t mIndex = 0;
	Json mSaved {};
	unsigned mGesture = 0;
	struct Write {
		std::string path;
		std::string bytes;
		Json snapshot;
		std::shared_future<void> completion;
	};
	std::optional<Write> mWrite {};
};

enum class ResourceAction { Save, SaveAs, Undo, Redo };
std::optional<ResourceAction> resourceShortcut();
bool resourceWindowFocused(const char* title);

class ResourceEditor {
public:
	virtual ~ResourceEditor() = default;
	const ResourceDocument& document() const;
	const std::string& status() const;
	void dispatch(ResourceAction action);
	void requestReplace(std::function<void()> action);
	void drawDialogs();
	bool busy() const;
	void poll();

protected:
	enum class SaveMode { Save, Copy, Child };
	ResourceDocument mDocument {};
	std::string mStatus {};
	void saveAs(SaveMode mode, std::string initialPath);
	void run(const std::function<void()>& action);
	virtual void save(const std::string& path, SaveMode mode) = 0;
	virtual void restored() = 0;
	virtual void saved() = 0;
	virtual std::string suggestedPath() const = 0;

private:
	std::function<void()> mPending {};
	std::optional<SaveMode> mSaveDialog {};
	std::string mTarget {};
	bool mContinueAfterSave = false;
	void saveCurrent();
	void proceed();
};
}
#endif
