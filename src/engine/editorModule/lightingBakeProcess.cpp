#include "lightingBakeProcess.h"

#ifdef USE_EDITOR
#include <cstdlib>
#include <stdexcept>
#include <string_view>
#include <system_error>

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#include <unistd.h>
#endif

namespace IKIGAI::EDITOR {
namespace {
	namespace fs = std::filesystem;
#ifdef _WIN32
	constexpr auto executableName = L"blender.exe";
	constexpr auto pathSeparator = L';';
	constexpr auto environment = _wgetenv;
	constexpr auto overrideName = L"IKIGAI_BLENDER";
	constexpr auto searchPath = L"PATH";
#else
	constexpr auto executableName = "blender";
	constexpr auto pathSeparator = ':';
	constexpr auto environment = std::getenv;
	constexpr auto overrideName = "IKIGAI_BLENDER";
	constexpr auto searchPath = "PATH";
#endif

	bool executable(const fs::path& path) {
		std::error_code error;
		if (!fs::is_regular_file(path, error)) {
			return false;
		}
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
		return access(path.c_str(), X_OK) == 0;
#else
		return true;
#endif
	}
}

LightingBakeProcess::~LightingBakeProcess() {
	mProcess.stop();
}

std::filesystem::path LightingBakeProcess::findBlender() {
	if (const auto* configured = environment(overrideName); configured && executable(configured)) {
		return configured;
	}
	if (const auto* paths = environment(searchPath)) {
		std::basic_string_view<fs::path::value_type> remaining(paths);
		while (!remaining.empty()) {
			const auto separator = remaining.find(pathSeparator);
			const fs::path directory(remaining.substr(0, separator));
			if (directory.is_absolute() && executable(directory / executableName)) {
				return directory / executableName;
			}
			if (separator == remaining.npos) {
				break;
			}
			remaining.remove_prefix(separator + 1);
		}
	}
#ifdef _WIN32
	if (const auto* programFiles = environment(L"ProgramFiles")) {
		std::error_code error;
		const auto root = fs::path(programFiles) / "Blender Foundation";
		fs::path selected;
		for (fs::directory_iterator it(root, error); !error && it != fs::directory_iterator {}; it.increment(error)) {
			const auto candidate = it->path() / executableName;
			if (it->path().filename().native().starts_with(L"Blender") && candidate > selected && executable(candidate)) {
				selected = candidate;
			}
		}
		return selected;
	}
#elif defined(__APPLE__)
	const fs::path app("/Applications/Blender.app/Contents/MacOS/Blender");
	if (executable(app)) {
		return app;
	}
#endif
	return {};
}

void LightingBakeProcess::start(const fs::path& blender, const fs::path& script, const fs::path& jobFile, bool validateOnly) {
	if (!executable(blender)) {
		throw std::invalid_argument("Choose an installed Blender executable.");
	}
	if (!fs::is_regular_file(script) || !fs::is_regular_file(jobFile)) {
		throw std::invalid_argument("The lighting bake script or scene snapshot is missing.");
	}
	const auto job = fs::absolute(jobFile);
	std::vector<fs::path> arguments { "--background", "--factory-startup", "--disable-autoexec", "--python-exit-code", "1", "--python",
		fs::absolute(script), "--", job };
	if (validateOnly) {
		arguments.emplace_back("--validate");
	}
	mProcess.start(fs::absolute(blender), job.parent_path(), arguments);
}

void LightingBakeProcess::cancel() {
	mProcess.cancel();
}

void LightingBakeProcess::poll() {
	mProcess.poll();
}

bool LightingBakeProcess::running() const {
	return mProcess.running();
}

int LightingBakeProcess::exitCode() const {
	return mProcess.exitCode();
}

const std::string& LightingBakeProcess::output() const {
	return mProcess.output();
}
}
#endif
