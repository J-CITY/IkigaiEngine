#include "textureStreaming.h"
#include "fileSystem/fileSystem.h"
#include "renderModule/backends/interface/resourceStruct.h"
#include "renderModule/render.h"
#include "serviceManager.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::RESOURCES {
namespace {
	unsigned extent(int dimension, unsigned mip) {
		return std::max(1u, static_cast<unsigned>(dimension) >> mip);
	}

	uint64_t levelBytes(const RENDER::TextureResource& descriptor, unsigned mip) {
		return 4ull * extent(descriptor.width, mip) * extent(descriptor.height, mip);
	}
}

struct TextureStreaming::Entry {
	RENDER::TextureResource descriptor {};
	std::weak_ptr<RENDER::TextureInterface> texture {};
	uint64_t generation = 0;
	uint64_t revision = 0;
	std::vector<uint64_t> costs {};
	std::string error {};
	float demand = 0;
	unsigned idle = 0;
	unsigned resident = 0;
	unsigned target = 0;

	unsigned floorMip() const {
		return static_cast<unsigned>(costs.size() - 1);
	}
};

std::shared_ptr<File> TextureStreaming::openMip(const RENDER::TextureResource& descriptor, unsigned mip) {
	const auto largest = std::max(descriptor.width, descriptor.height);
	if (descriptor.texType != RENDER::TextureType::TEXTURE_2D || descriptor.pixelType != RENDER::PixelFormat::RGBA_INT || descriptor.isFloat
		|| descriptor.storage || !descriptor.useMipmap || descriptor.mipMapCount != 0 || !descriptor.colorData.empty()
		|| !descriptor.pathTexture.empty() || descriptor.width <= 0 || descriptor.height <= 0 || largest > 16384 || descriptor.depth < 0
		|| descriptor.depth > 1 || descriptor.channels != 4 || descriptor.streamMips.size() > std::bit_width(static_cast<unsigned>(largest))
		|| mip >= descriptor.streamMips.size()
		|| std::ranges::any_of(descriptor.streamMips, [](const auto& path) { return !path.starts_with('/'); })) {
		throw std::invalid_argument("StreamMips requires a 2D RGBA8 mip chain with absolute VFS paths: " + descriptor.path);
	}
	const auto& source = descriptor.streamMips[mip];
	auto file = ServiceManager::Get<FileSystem>().getFile(source, FileMode::READ);
	if (!file || !file->isValid() || file->getSize() != levelBytes(descriptor, mip)) {
		throw std::runtime_error("Missing or incorrectly sized RGBA8 mip: " + source);
	}
	return file;
}

void TextureStreaming::prepareMip(RENDER::TextureResource& descriptor, unsigned mip, std::vector<uint8_t> pixels) {
	if (pixels.size() != levelBytes(descriptor, mip)) {
		throw std::runtime_error("Incomplete texture mip: " + descriptor.path);
	}
	descriptor.width = extent(descriptor.width, mip);
	descriptor.height = extent(descriptor.height, mip);
	descriptor.depth = 1;
	descriptor.mipMapCount = std::bit_width(static_cast<unsigned>(std::max(descriptor.width, descriptor.height)));
	descriptor.colorData = std::move(pixels);
	descriptor.streamMips.clear();
}

void TextureStreaming::loadInitialMip(RENDER::TextureResource& descriptor) {
	const auto mip = static_cast<unsigned>(descriptor.streamMips.size() - 1);
	auto file = openMip(descriptor, mip);
	prepareMip(descriptor, mip, file->read());
}

void TextureStreaming::track(
	const std::shared_ptr<RENDER::TextureInterface>& texture, const RENDER::TextureResource& descriptor, uint64_t generation) {
	if (descriptor.streamMips.empty()) {
		mEntries.erase(texture.get());
		return;
	}
	auto entry = std::make_shared<Entry>();
	entry->texture = texture;
	entry->descriptor = descriptor;
	entry->generation = generation;
	entry->revision = texture->getRevision();
	const unsigned levels = std::bit_width(static_cast<unsigned>(std::max(descriptor.width, descriptor.height)));
	entry->costs.resize(descriptor.streamMips.size());
	uint64_t bytes = 0;
	for (unsigned level = levels; level > 0; --level) {
		bytes += levelBytes(descriptor, level - 1);
		if (level <= entry->costs.size()) {
			entry->costs[level - 1] = bytes;
		}
	}
	entry->target = entry->resident = entry->floorMip();
	mEntries.insert_or_assign(texture.get(), std::move(entry));
}

void TextureStreaming::request(const RENDER::TextureInterface& texture, float screenDiameter) {
	const auto it = mEntries.find(&texture);
	if (it != mEntries.end() && std::isfinite(screenDiameter)) {
		it->second->demand = std::max(it->second->demand, screenDiameter);
	}
}

std::vector<TextureResidency> TextureStreaming::snapshot() const {
	std::vector<TextureResidency> result;
	for (const auto& [texture, entry] : mEntries) {
		if (!entry->texture.expired()) {
			result.push_back(
				{ entry->descriptor.path, entry->error, entry->costs[entry->resident], entry->resident, entry->target, entry->floorMip() });
		}
	}
	std::ranges::sort(result, {}, &TextureResidency::path);
	return result;
}

void TextureStreaming::update() {
	if (mEntries.empty()) {
		return;
	}
	auto& files = ServiceManager::Get<FileSystem>();
	const auto generation = files.generation();
	std::erase_if(mEntries, [generation](const auto& item) {
		const auto& entry = *item.second;
		auto texture = entry.texture.lock();
		return !texture || entry.generation != generation || entry.revision != texture->getRevision();
	});
	std::vector<std::shared_ptr<Entry>> queue;
	uint64_t floorBytes = 0;
	for (const auto& [texture, value] : mEntries) {
		auto& entry = *value;
		if (!entry.error.empty()) {
			floorBytes += entry.costs[entry.resident];
			continue;
		}
		floorBytes += entry.costs.back();
		queue.push_back(value);
	}
	// Reserve every minimum first. An invisible texture can retain detail briefly
	// but is always lower priority than a visible one.
	std::ranges::sort(queue, [](const auto& left, const auto& right) {
		return left->demand != right->demand ? left->demand > right->demand : left->descriptor.path < right->descriptor.path;
	});
	uint64_t available = mBudgetBytes - std::min(mBudgetBytes, floorBytes);
	std::shared_ptr<Entry> promote;
	std::shared_ptr<Entry> evict;
	for (const auto& entry : queue) {
		auto level = entry->floorMip();
		if (entry->demand > 0) {
			entry->idle = 0;
			const int largest = std::max(entry->descriptor.width, entry->descriptor.height);
			while (level > 0 && entry->demand > extent(largest, level) * (level > entry->resident ? .8f : 1.f)) {
				--level;
			}
		}
		else if (entry->idle < 30) {
			++entry->idle;
			level = entry->resident;
		}
		entry->demand = 0;
		while (level < entry->floorMip()
			&& (entry->costs[level] - entry->costs.back() > available || levelBytes(entry->descriptor, level) > mUploadLimitBytes)) {
			++level;
		}
		available -= entry->costs[level] - entry->costs.back();
		entry->target = level;
		if (level > entry->resident) {
			evict = entry;
		}
		else if (level < entry->resident && !promote) {
			promote = entry;
		}
	}
	// A single outstanding transfer also bounds CPU staging and GPU uploads.
	const auto& next = evict ? evict : promote;
	if (!next || (mTransfer && !mTransfer.done()) || !ServiceManager::Check<COROUTINE::Scheduler>()) {
		return;
	}
	auto& scheduler = ServiceManager::Get<COROUTINE::Scheduler>();
	if (scheduler.acceptingTasks()) {
		mTransfer = scheduler.start(transfer(next, next->target), "Texture mip: " + next->descriptor.path);
	}
}

COROUTINE::Task<> TextureStreaming::transfer(std::weak_ptr<Entry> destination, unsigned mip) {
	try {
		auto entry = destination.lock();
		if (!entry || entry->texture.expired() || entry->target != mip) {
			co_return;
		}
		auto file = openMip(entry->descriptor, mip);
		entry.reset();
		auto pixels = co_await file->readAllTask();
		entry = destination.lock();
		if (!entry || entry->target != mip) {
			co_return;
		}
		auto texture = entry->texture.lock();
		if (!texture || texture->getRevision() != entry->revision) {
			co_return;
		}
		texture->requireReloadOwner();
		auto upload = entry->descriptor;
		prepareMip(upload, mip, std::move(pixels));
		auto replacement = ServiceManager::Get<RENDER::Renderer>().createTexture(upload);
		auto generation = ServiceManager::Get<FileSystem>().lockGeneration(entry->generation);
		if (!generation.owns_lock()) {
			co_return;
		}
		if (!replacement || !texture->adoptReloadedTexture(*replacement)) {
			throw std::runtime_error("GPU texture replacement failed");
		}
		entry->resident = mip;
		entry->revision = texture->getRevision();
	} catch (const std::exception& error) {
		if (auto entry = destination.lock()) {
			entry->error = error.what();
			entry->target = entry->resident;
		}
	}
}
}
