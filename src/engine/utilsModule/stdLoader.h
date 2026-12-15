#pragma once

namespace IKIGAI::UTILS {
void STBiSetFlipVerticallyOnLoad(bool b);
unsigned char* STBiLoadTopDownRGBA(const unsigned char* buffer, int length, int& width, int& height, int& channels);
float* STBiLoadf(char const* filename, int* x, int* y, int* channels_in_file, int desired_channels);
float* STBiLoadfFromMemory(const unsigned char* buffer, int len, int* x, int* y, int* channels_in_file, int desired_channels);
unsigned char* STBiLoad(char const* filename, int* x, int* y, int* channels_in_file, int desired_channels);
unsigned char* STBiLoadFromMemory(const unsigned char* buffer, int len, int* x, int* y, int* channels_in_file, int desired_channels);
void STBiImageFree(float*);
void STBiImageFree(unsigned char* data);
}
