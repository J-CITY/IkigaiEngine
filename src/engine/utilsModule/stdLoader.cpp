#include "stdLoader.h"
#include <algorithm>
#define STB_IMAGE_IMPLEMENTATION
#include "../../3rd/stb/stb_image.h"

using namespace IKIGAI::UTILS;

void IKIGAI::UTILS::STBiSetFlipVerticallyOnLoad(bool b) {
	stbi_set_flip_vertically_on_load(b);
}

unsigned char* IKIGAI::UTILS::STBiLoadTopDownRGBA(const unsigned char* buffer, int length, int& width, int& height, int& channels) {
	auto* pixels = stbi_load_from_memory(buffer, length, &width, &height, &channels, 4);
	// Respect the engine's current decoder orientation without changing it for concurrent loads.
	if (pixels && stbi__vertically_flip_on_load) {
		const size_t stride = size_t(width) * 4;
		for (int y = 0; y < height / 2; ++y) {
			std::swap_ranges(pixels + y * stride, pixels + (y + 1) * stride, pixels + (height - y - 1) * stride);
		}
	}
	return pixels;
}

float* IKIGAI::UTILS::STBiLoadf(char const* filename, int* x, int* y, int* channels_in_file, int desired_channels) {
	return stbi_loadf(filename, x, y, channels_in_file, desired_channels);
}

float* IKIGAI::UTILS::STBiLoadfFromMemory(const unsigned char* buffer, int len, int* x, int* y, int* channels_in_file, int desired_channels) {
	return stbi_loadf_from_memory(buffer, len, x, y, channels_in_file, desired_channels);
}

unsigned char* IKIGAI::UTILS::STBiLoad(char const* filename, int* x, int* y, int* channels_in_file, int desired_channels) {
	return stbi_load(filename, x, y, channels_in_file, desired_channels);
}

unsigned char* IKIGAI::UTILS::STBiLoadFromMemory(const unsigned char* buffer, int len, int* x, int* y, int* channels_in_file, int desired_channels) {
	return stbi_load_from_memory(buffer, len, x, y, channels_in_file, desired_channels);
}

void IKIGAI::UTILS::STBiImageFree(float* data) {
	stbi_image_free(data);
}

void IKIGAI::UTILS::STBiImageFree(unsigned char* data) {
	stbi_image_free(data);
}
