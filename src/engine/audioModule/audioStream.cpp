#include "audioStream.h"
#include "audioStreamDecoder.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <soloud.h>
#include <stdexcept>
#include <thread>

namespace IKIGAI::AUDIO {
namespace {
	constexpr unsigned FramesPerBlock = 4096;
	constexpr unsigned BlockCount = 4;

	struct Block {
		std::vector<float> samples;
		unsigned frames = 0;
		bool failed = false;
	};

	// One producer (decoder), one consumer (SoLoud). Publishing a slot also
	// publishes its samples. The producer may only reuse a consumed slot.
	class StreamQueue {
		std::unique_ptr<StreamDecoder> mDecoder;
		std::array<Block, BlockCount> mBlocks {};
		std::atomic<unsigned> mWritten { 0 };
		std::atomic<unsigned> mConsumed { 0 };
		bool mAtEnd = false;
		bool mFailed = false;

	public:
		std::atomic<bool> looping { false };
		explicit StreamQueue(std::unique_ptr<StreamDecoder> decoder)
			: mDecoder(std::move(decoder)) {
			auto& first = mBlocks.front();
			first.samples.resize(FramesPerBlock * mDecoder->channels);
			first.frames = mDecoder->read(first.samples.data(), FramesPerBlock);
			if (!first.frames) {
				throw std::runtime_error("Empty audio stream");
			}
			mWritten.store(1);
			if (first.frames < FramesPerBlock) {
				// The first block alone can service all loop iterations.
				mDecoder.reset();
				return;
			}
			for (unsigned i = 1; i < BlockCount; ++i) {
				mBlocks[i].samples.resize(first.samples.size());
			}
		}

		bool singleBlock() const {
			return !mDecoder;
		}

		bool produce() {
			const auto write = mWritten.load(std::memory_order_relaxed);
			if (mFailed || write - mConsumed.load(std::memory_order_acquire) == BlockCount || (mAtEnd && !looping.load())) {
				return false;
			}
			auto& block = mBlocks[write % BlockCount];
			try {
				if (mAtEnd) {
					mDecoder->rewind();
				}
				block.frames = mDecoder->read(block.samples.data(), FramesPerBlock);
				if (mAtEnd && !block.frames) {
					throw std::runtime_error("Empty audio stream after rewind");
				}
				mAtEnd = block.frames < FramesPerBlock;
			} catch (...) {
				block.frames = 0;
				block.failed = true;
				mFailed = true;
			}
			mWritten.store(write + 1, std::memory_order_release);
			return true;
		}

		const Block* front() {
			const auto read = mConsumed.load(std::memory_order_relaxed);
			if (read == mWritten.load(std::memory_order_acquire)) {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
				// The single-threaded Web build reads from its in-memory filesystem.
				if (!produce()) {
					return nullptr;
				}
#else
				return nullptr;
#endif
			}
			return &mBlocks[read % BlockCount];
		}

		void consume() {
			if (!singleBlock()) {
				mConsumed.fetch_add(1, std::memory_order_release);
			}
		}
	};

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
	// Keep ownership here until SoLoud drops its instance. Stopping a voice
	// never waits for I/O or destroys its decoder on the mixing thread.
	class StreamWorker {
		std::mutex mMutex;
		std::condition_variable mWake;
		std::vector<std::shared_ptr<StreamQueue>> mPending;
		std::jthread mThread;

		void run(std::stop_token stop) {
			std::vector<std::shared_ptr<StreamQueue>> active;
			bool progress = false;
			while (!stop.stop_requested()) {
				{
					std::unique_lock lock(mMutex);
					const auto ready = [&] { return stop.stop_requested() || !mPending.empty(); };
					if (active.empty()) {
						mWake.wait(lock, ready);
					}
					else if (!progress) {
						mWake.wait_for(lock, std::chrono::milliseconds(5), ready);
					}
					active.insert(active.end(), mPending.begin(), mPending.end());
					mPending.clear();
				}
				std::erase_if(active, [](const auto& queue) { return queue.use_count() == 1; });
				progress = false;
				for (auto& queue : active) {
					if (stop.stop_requested()) {
						return;
					}
					progress |= queue->produce();
				}
			}
		}

	public:
		StreamWorker()
			: mThread([this](std::stop_token stop) { run(stop); }) { }
		~StreamWorker() {
			{
				std::lock_guard lock(mMutex);
				mThread.request_stop();
			}
			mWake.notify_one();
		}
		void add(const std::shared_ptr<StreamQueue>& queue) {
			{
				std::lock_guard lock(mMutex);
				mPending.push_back(queue);
			}
			mWake.notify_one();
		}
	};
#endif

	class StreamVoice final : public SoLoud::AudioSourceInstance {
		std::shared_ptr<StreamQueue> mQueue;
		unsigned mOffset = 0;
		bool mEnded = false;
		bool mFailed = false;

	public:
		explicit StreamVoice(std::unique_ptr<StreamDecoder> decoder)
			: mQueue(std::make_shared<StreamQueue>(std::move(decoder))) {
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
			if (!mQueue->singleBlock()) {
				static StreamWorker worker;
				worker.add(mQueue);
			}
#endif
		}

		unsigned getAudio(float* output, unsigned frames, unsigned stride) override {
			mQueue->looping.store((mFlags & LOOPING) != 0);
			unsigned copied = 0;
			while (copied < frames && !mEnded) {
				const auto* block = mQueue->front();
				if (!block) {
					// Starvation is transient. A short return would trigger SoLoud's loop seek.
					for (unsigned channel = 0; channel < mChannels; ++channel) {
						std::fill_n(output + channel * stride + copied, frames - copied, 0.f);
					}
					return frames;
				}
				const auto count = std::min(frames - copied, block->frames - mOffset);
				for (unsigned channel = 0; channel < mChannels; ++channel) {
					for (unsigned i = 0; i < count; ++i) {
						output[channel * stride + copied + i] = block->samples[(mOffset + i) * mChannels + channel];
					}
				}
				copied += count;
				mOffset += count;
				if (mOffset == block->frames) {
					mEnded = block->frames < FramesPerBlock;
					mFailed = block->failed;
					if (mFailed) {
						mFlags &= ~LOOPING;
					}
					mOffset = 0;
					mQueue->consume();
				}
			}
			return copied;
		}
		bool hasEnded() override {
			return mEnded;
		}
		SoLoud::result rewind() override {
			// The worker has already queued the next iteration behind the EOF marker.
			if (!mEnded || mFailed) {
				return SoLoud::NOT_IMPLEMENTED;
			}
			mStreamPosition = 0.;
			mEnded = false;
			return SoLoud::SO_NO_ERROR;
		}
	};

	class StreamClip final : public SoLoud::AudioSource {
		ClipRange mRange;
		std::string mPath;

	public:
		StreamClip(ClipRange range, std::string path)
			: mRange(std::move(range))
			, mPath(std::move(path)) {
			const auto decoder = StreamDecoder::Open(mRange, mPath);
			mChannels = decoder->channels;
			mBaseSamplerate = static_cast<float>(decoder->sampleRate);
		}

		SoLoud::AudioSourceInstance* createInstance() override {
			auto decoder = StreamDecoder::Open(mRange, mPath);
			if (decoder->channels != mChannels || decoder->sampleRate != mBaseSamplerate) {
				throw std::runtime_error("Audio format changed during playback: " + mPath);
			}
			return new StreamVoice(std::move(decoder));
		}
	};
}

std::shared_ptr<SoLoud::AudioSource> OpenAudioStream(const ClipByteSource& source, const std::string& path) {
	if (source.openRange) {
		if (auto range = source.openRange(path)) {
			return std::make_shared<StreamClip>(std::move(*range), path);
		}
	}
	auto bytes = std::make_shared<const std::vector<std::uint8_t>>(source.read(path));
	ClipRange range { bytes->size(), [bytes](std::uint64_t offset, std::size_t count) {
						 const auto begin = bytes->begin() + offset;
						 return std::vector<std::uint8_t>(begin, begin + count);
					 } };
	return std::make_shared<StreamClip>(std::move(range), path);
}
}
