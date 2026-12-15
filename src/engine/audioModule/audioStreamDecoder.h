#pragma once
#include "audioStream.h"

namespace IKIGAI::AUDIO {
class StreamDecoder {
public:
	virtual ~StreamDecoder() = default;
	unsigned channels = 0;
	unsigned sampleRate = 0;
	virtual unsigned read(float* interleaved, unsigned frames) = 0;
	virtual void rewind() = 0;

	static std::unique_ptr<StreamDecoder> Open(const ClipRange& range, const std::string& path);
};
}
