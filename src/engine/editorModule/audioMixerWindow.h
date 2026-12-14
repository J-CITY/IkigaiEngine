#pragma once
#include <string>
namespace IKIGAI::EDITOR {
class AudioMixerWindow {
public:
	bool open = false;
	void draw();

private:
	char mPath[512] {};
	std::string mError {};
};
}
