#include "audioStreamDecoder.h"
#include <algorithm>
#include <cstring>
#include <exception>
#include <limits>
#include <soloud_file.h>
#include <stdexcept>

// Use the codecs already compiled into SoLoud. WavStream::loadmp3 scans the
// entire track for its duration. Playback only needs the format and EOF.
#include "../../../3rd/soloud/src/audiosource/wav/dr_flac.h"
#include "../../../3rd/soloud/src/audiosource/wav/dr_mp3.h"
#include "../../../3rd/soloud/src/audiosource/wav/dr_wav.h"
#include "../../../3rd/soloud/src/audiosource/wav/stb_vorbis.h"

namespace IKIGAI::AUDIO {
namespace {
	class DecoderFile final : public SoLoud::File {
		static constexpr unsigned PageSize = 32 * 1024;
		ClipRange mRange;
		std::uint64_t mPosition = 0;
		std::uint64_t mPageStart = 0;
		std::vector<std::uint8_t> mPage;
		std::exception_ptr mError;

	public:
		explicit DecoderFile(const ClipRange& range)
			: mRange(range) { }
		std::uint64_t size() const {
			return mRange.size;
		}
		// Only stb_vorbis uses the narrow SoLoud file offsets.
		unsigned length() override {
			return static_cast<unsigned>(mRange.size);
		}
		unsigned pos() override {
			return static_cast<unsigned>(mPosition);
		}
		int eof() override {
			return mError || mPosition >= mRange.size;
		}
		void seek(int offset) override {
			mPosition = offset < 0 ? 0 : std::min(static_cast<unsigned>(offset), length());
		}
		void check() const {
			if (mError) {
				std::rethrow_exception(mError);
			}
		}
		unsigned read(unsigned char* output, unsigned bytes) override {
			unsigned copied = 0;
			try {
				while (copied < bytes && !eof()) {
					if (mPosition < mPageStart || mPosition - mPageStart >= mPage.size()) {
						mPageStart = mPosition;
						const auto count = static_cast<unsigned>(std::min<std::uint64_t>(PageSize, mRange.size - mPageStart));
						mPage = mRange.read(mPageStart, count);
						if (mPage.size() != count) {
							throw std::runtime_error("Short audio range read");
						}
					}
					const auto offset = static_cast<unsigned>(mPosition - mPageStart);
					const auto count = std::min(bytes - copied, static_cast<unsigned>(mPage.size()) - offset);
					std::memcpy(output + copied, mPage.data() + offset, count);
					mPosition += count;
					copied += count;
				}
			} catch (...) {
				// Never unwind through a C decoder. Report the failure after it returns.
				mError = std::current_exception();
			}
			return copied;
		}

		static size_t Read(void* context, void* output, size_t bytes) {
			return static_cast<DecoderFile*>(context)->read(
				static_cast<unsigned char*>(output), static_cast<unsigned>(std::min<size_t>(bytes, std::numeric_limits<unsigned>::max())));
		}

		template <typename Origin> static unsigned Seek(void* context, int offset, Origin origin) {
			auto& file = *static_cast<DecoderFile*>(context);
			// All three dr_* codecs specify nonnegative offsets from start or current.
			const auto base = origin == 0 ? 0 : file.mPosition;
			if (offset < 0 || static_cast<unsigned>(offset) > file.mRange.size - base) {
				return 0;
			}
			file.mPosition = base + offset;
			return 1;
		}
	};

	class Decoder final : public StreamDecoder {
		DecoderFile mFile;
		std::unique_ptr<drwav> mWav;
		std::unique_ptr<drmp3> mMp3;
		std::unique_ptr<drflac, decltype(&drflac_close)> mFlac { nullptr, drflac_close };
		std::unique_ptr<stb_vorbis, decltype(&stb_vorbis_close)> mVorbis { nullptr, stb_vorbis_close };

	public:
		explicit Decoder(const ClipRange& range)
			: mFile(range) { }
		~Decoder() override {
			if (mWav) {
				drwav_uninit(mWav.get());
			}
			if (mMp3) {
				drmp3_uninit(mMp3.get());
			}
		}

		void open() {
			char tag[4] {};
			mFile.read(reinterpret_cast<unsigned char*>(tag), sizeof(tag));
			mFile.check();
			mFile.seek(0);
			if (std::memcmp(tag, "RIFF", 4) == 0 || std::memcmp(tag, "RF64", 4) == 0) {
				auto wav = std::make_unique<drwav>();
				if (drwav_init_ex(wav.get(), DecoderFile::Read, DecoderFile::Seek, nullptr, &mFile, nullptr, DRWAV_SEQUENTIAL, nullptr)) {
					channels = wav->channels;
					sampleRate = wav->sampleRate;
					mWav = std::move(wav);
				}
			}
			else if (std::memcmp(tag, "OggS", 4) == 0) {
				if (mFile.size() > std::numeric_limits<int>::max()) {
					return;
				}
				mVorbis.reset(stb_vorbis_open_file(reinterpret_cast<Soloud_Filehack*>(static_cast<SoLoud::File*>(&mFile)), 0, nullptr, nullptr));
				if (mVorbis) {
					const auto info = stb_vorbis_get_info(mVorbis.get());
					channels = info.channels;
					sampleRate = info.sample_rate;
				}
			}
			else if (std::memcmp(tag, "fLaC", 4) == 0) {
				mFlac.reset(drflac_open(DecoderFile::Read, DecoderFile::Seek, &mFile, nullptr));
				if (mFlac) {
					channels = mFlac->channels;
					sampleRate = mFlac->sampleRate;
				}
			}
			else {
				auto mp3 = std::make_unique<drmp3>();
				if (drmp3_init(mp3.get(), DecoderFile::Read, DecoderFile::Seek, &mFile, nullptr)) {
					channels = mp3->channels;
					sampleRate = mp3->sampleRate;
					mMp3 = std::move(mp3);
				}
			}
			mFile.check();
		}

		unsigned read(float* output, unsigned frames) override {
			std::uint64_t count = 0;
			if (mWav) {
				count = drwav_read_pcm_frames_f32(mWav.get(), frames, output);
			}
			else if (mFlac) {
				count = drflac_read_pcm_frames_f32(mFlac.get(), frames, output);
			}
			else if (mMp3) {
				count = drmp3_read_pcm_frames_f32(mMp3.get(), frames, output);
			}
			else {
				count = stb_vorbis_get_samples_float_interleaved(mVorbis.get(), channels, output, frames * channels);
			}
			mFile.check();
			return static_cast<unsigned>(count);
		}

		void rewind() override {
			const bool ok = mWav ? drwav_seek_to_pcm_frame(mWav.get(), 0)
				: mFlac			 ? drflac_seek_to_pcm_frame(mFlac.get(), 0)
				: mMp3			 ? drmp3_seek_to_pcm_frame(mMp3.get(), 0)
								 : stb_vorbis_seek_start(mVorbis.get());
			mFile.check();
			if (!ok) {
				throw std::runtime_error("Cannot rewind audio stream");
			}
		}
	};
}

std::unique_ptr<StreamDecoder> StreamDecoder::Open(const ClipRange& range, const std::string& path) {
	if (!range.read || range.size < 4) {
		throw std::runtime_error("Invalid audio stream size: " + path);
	}
	auto decoder = std::make_unique<Decoder>(range);
	decoder->open();
	if (decoder->channels == 0 || decoder->channels > MAX_CHANNELS || decoder->sampleRate == 0) {
		throw std::runtime_error("Cannot decode audio stream: " + path);
	}
	return decoder;
}
}
