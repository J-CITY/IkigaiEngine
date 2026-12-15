#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace SoLoud {
class AudioSource;
}

namespace IKIGAI::AUDIO {
// Captures the resolved backing, never a path to reopen from the mixer.
struct ClipRange {
	std::uint64_t size = 0;
	std::function<std::vector<std::uint8_t>(std::uint64_t, std::size_t)> read;
};

struct ClipByteSource {
	std::uint64_t (*generation)();
	std::string (*normalizePath)(std::string);
	std::vector<std::uint8_t> (*read)(const std::string&);
	// Only an unsupported mount may fall back to a compressed snapshot.
	std::optional<ClipRange> (*openRange)(const std::string&) = nullptr;
};

std::shared_ptr<SoLoud::AudioSource> OpenAudioStream(const ClipByteSource& source, const std::string& path);
}
