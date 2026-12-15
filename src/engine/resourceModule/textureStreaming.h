#pragma once
#include "coroutineModule/task.h"
#include "coroutineModule/taskHandle.h"
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace IKIGAI::RENDER {
class TextureInterface;
struct TextureResource;
}

namespace IKIGAI::RESOURCES {
class File;
class TextureLoader;

struct TextureResidency {
	std::string path {};
	std::string error {};
	uint64_t bytes = 0;
	unsigned residentMip = 0;
	unsigned targetMip = 0;
	unsigned floorMip = 0;
};

// Access on the resource owner. Only VFS reads cross the thread boundary.
class TextureStreaming {
public:
	[[nodiscard]] bool empty() const {
		return mEntries.empty();
	}
	[[nodiscard]] uint64_t budgetBytes() const {
		return mBudgetBytes;
	}
	void setBudgetBytes(uint64_t bytes) {
		mBudgetBytes = bytes;
	}
	[[nodiscard]] uint64_t uploadLimitBytes() const {
		return mUploadLimitBytes;
	}
	void setUploadLimitBytes(uint64_t bytes) {
		mUploadLimitBytes = bytes;
	}
	[[nodiscard]] std::vector<TextureResidency> snapshot() const;
	void request(const RENDER::TextureInterface& texture, float screenDiameter);
	void update();

private:
	friend class TextureLoader;
	struct Entry;
	static std::shared_ptr<File> openMip(const RENDER::TextureResource& descriptor, unsigned mip);
	static void prepareMip(RENDER::TextureResource& descriptor, unsigned mip, std::vector<uint8_t> pixels);
	static void loadInitialMip(RENDER::TextureResource& descriptor);
	static COROUTINE::Task<> transfer(std::weak_ptr<Entry> destination, unsigned mip);
	void track(const std::shared_ptr<RENDER::TextureInterface>& texture, const RENDER::TextureResource& descriptor, uint64_t generation);
	uint64_t mBudgetBytes = 256ull * 1024 * 1024;
	uint64_t mUploadLimitBytes = 64ull * 1024 * 1024;
	std::unordered_map<const RENDER::TextureInterface*, std::shared_ptr<Entry>> mEntries {};
	COROUTINE::TaskHandle mTransfer {};
};
}
