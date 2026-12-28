#include "buildPipelineRunner.h"

#ifdef USE_EDITOR

#if USE_JSON_VIEWS && !defined(OCULUS)
#include "coreModule/config.h"
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <system_error>

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IPHONE)
// Only desktop editors can launch the project's Python tools. Android also defines __linux__.
#define IKIGAI_BUILD_MANAGER_POSIX
#include <cerrno>
#include <csignal>
#ifdef __APPLE__
#include <crt_externs.h>
#endif
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#endif

namespace IKIGAI::EDITOR {
namespace {
	namespace fs = std::filesystem;
	constexpr size_t OutputLimit = 256 * 1024;
	constexpr size_t ReadLimitPerFrame = 64 * 1024;

#if USE_JSON_VIEWS && !defined(OCULUS)
	constexpr auto PipelineScript = "utils/assets/asset_pipeline.py";
	fs::path utf8Path(std::string_view text) {
		return fs::path(std::u8string(text.begin(), text.end()));
	}

	fs::path projectRoot() {
		const auto containingProject = [](fs::path directory) -> fs::path {
			while (!directory.empty()) {
				if (fs::is_regular_file(directory / PipelineScript) && fs::is_regular_file(directory / "CMakePresets.json")) {
					return directory;
				}
				const auto parent = directory.parent_path();
				if (directory == parent) {
					break;
				}
				directory = parent;
			}
			return {};
		};
		if (!Config::ROOT.empty()) {
			const auto root = containingProject(fs::absolute(utf8Path(Config::ROOT)));
			if (!root.empty()) {
				return root;
			}
		}
		if (const auto root = containingProject(fs::current_path()); !root.empty()) {
			return root;
		}
		throw std::runtime_error("Open the editor from an IkigaiEngine project checkout to use Build Manager.");
	}

	fs::path projectPython(const fs::path& root) {
#ifdef _WIN32
		const auto path = root / ".venv/Scripts/python.exe";
		constexpr auto setupCommand = "run.cmd --content utils/assets/asset_pipeline.py --help";
#else
		const auto path = root / ".venv/bin/python";
		constexpr auto setupCommand = "./run.sh --content utils/assets/asset_pipeline.py --help";
#endif
		if (!fs::is_regular_file(path)) {
			throw std::runtime_error(std::string("Project Python is missing. Initialize it from the checkout with ") + setupCommand);
		}
		return path;
	}

#endif

	void discardOldOutput(std::string& output) {
		if (output.size() <= OutputLimit) {
			return;
		}
		auto offset = output.size() - OutputLimit;
		const auto newline = output.find('\n', offset);
		if (newline != std::string::npos && newline - offset < 4096) {
			offset = newline + 1;
		}
		else {
			while (offset < output.size() && (static_cast<unsigned char>(output[offset]) & 0xc0) == 0x80) {
				++offset;
			}
		}
		output.erase(0, offset);
	}

#ifdef _WIN32
	struct HandleCloser {
		void operator()(HANDLE handle) const {
			if (handle != INVALID_HANDLE_VALUE) {
				CloseHandle(handle);
			}
		}
	};
	using Handle = std::unique_ptr<void, HandleCloser>;

	[[noreturn]] void windowsError(const char* action) {
		throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), action);
	}

	// CreateProcessW accepts one command line. Encode the inverse of the Windows
	// argument parser, including runs of backslashes before quotes and at the end.
	void appendArgument(std::wstring& command, std::wstring_view argument) {
		if (!command.empty()) {
			command.push_back(L' ');
		}
		command.push_back(L'"');
		size_t backslashes = 0;
		for (const auto character : argument) {
			if (character == L'\\') {
				++backslashes;
				continue;
			}
			if (character == L'"') {
				command.append(backslashes + 1, L'\\');
			}
			command.append(backslashes, L'\\');
			backslashes = 0;
			command.push_back(character);
		}
		command.append(backslashes * 2, L'\\');
		command.push_back(L'"');
	}

	class ProcessAttributes {
	public:
		ProcessAttributes() {
			SIZE_T size = 0;
			InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
			if (!size) {
				windowsError("Determine child process attribute capacity");
			}
			mStorage = std::make_unique<std::byte[]>(size);
			if (!InitializeProcThreadAttributeList(get(), 1, 0, &size)) {
				windowsError("Initialize child process attributes");
			}
		}

		~ProcessAttributes() {
			DeleteProcThreadAttributeList(get());
		}

		LPPROC_THREAD_ATTRIBUTE_LIST get() const {
			return reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(mStorage.get());
		}

	private:
		std::unique_ptr<std::byte[]> mStorage {};
	};
#elif defined(IKIGAI_BUILD_MANAGER_POSIX)
	void checkPosix(int error, const char* action) {
		if (error != 0) {
			throw std::system_error(error, std::generic_category(), action);
		}
	}

	class Descriptor {
	public:
		Descriptor() = default;
		explicit Descriptor(int value)
			: mValue(value) { }
		Descriptor(const Descriptor&) = delete;
		Descriptor& operator=(const Descriptor&) = delete;

		~Descriptor() {
			reset();
		}

		int get() const {
			return mValue;
		}

		void reset(int value = -1) {
			if (mValue != -1) {
				close(mValue);
			}
			mValue = value;
		}

		void isolateFromStandardStreams() {
			// Keep pipe endpoints distinct from the descriptors being redirected.
			if (mValue > STDERR_FILENO) {
				checkPosix(fcntl(mValue, F_SETFD, FD_CLOEXEC) == -1 ? errno : 0, "Isolate Build Manager pipe");
				return;
			}
			const auto value = fcntl(mValue, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
			checkPosix(value == -1 ? errno : 0, "Isolate Build Manager pipe");
			reset(value);
		}

	private:
		int mValue = -1;
	};

	class SpawnActions {
	public:
		SpawnActions() {
			checkPosix(posix_spawn_file_actions_init(&value), "Initialize Build Manager spawn actions");
		}

		~SpawnActions() {
			posix_spawn_file_actions_destroy(&value);
		}

		posix_spawn_file_actions_t value {};
	};
#endif
}

struct EditorProcess::Process {
#if defined(_WIN32)
	Handle reader {};
	Handle child {};

	Process(const fs::path& root, const fs::path& executable, const std::vector<fs::path>& arguments) {
		std::wstring command;
		appendArgument(command, executable.native());
		for (const auto& argument : arguments) {
			appendArgument(command, argument.native());
		}

		SECURITY_ATTRIBUTES inherited { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
		HANDLE readHandle = nullptr;
		HANDLE writeHandle = nullptr;
		if (!CreatePipe(&readHandle, &writeHandle, &inherited, 0)) {
			windowsError("Create Build Manager output pipe");
		}
		reader.reset(readHandle);
		const Handle writer(writeHandle);
		if (!SetHandleInformation(reader.get(), HANDLE_FLAG_INHERIT, 0)) {
			windowsError("Set Build Manager output pipe access");
		}
		const Handle stdinHandle(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherited, OPEN_EXISTING, 0, nullptr));
		if (stdinHandle.get() == INVALID_HANDLE_VALUE) {
			windowsError("Open Build Manager input stream");
		}

		ProcessAttributes attributes;
		HANDLE inheritedHandles[] { writer.get(), stdinHandle.get() };
		if (!UpdateProcThreadAttribute(
				attributes.get(), 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inheritedHandles, sizeof(inheritedHandles), nullptr, nullptr)) {
			windowsError("Set Build Manager child handles");
		}

		STARTUPINFOEXW startup {};
		startup.StartupInfo.cb = sizeof(startup);
		startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
		startup.StartupInfo.hStdInput = stdinHandle.get();
		startup.StartupInfo.hStdOutput = writer.get();
		startup.StartupInfo.hStdError = writer.get();
		startup.lpAttributeList = attributes.get();
		PROCESS_INFORMATION process {};
		if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr,
				root.c_str(), &startup.StartupInfo, &process)) {
			windowsError("Launch editor process");
		}
		const Handle mainThread(process.hThread);
		child.reset(process.hProcess);
	}

	void terminate() const {
		if (!TerminateProcess(child.get(), 130) && WaitForSingleObject(child.get(), 0) != WAIT_OBJECT_0) {
			windowsError("Cancel editor process");
		}
	}

	void wait() noexcept {
		WaitForSingleObject(child.get(), INFINITE);
	}

	size_t read(char* destination, size_t maximum) {
		if (!reader) {
			return 0;
		}
		DWORD available = 0;
		if (!PeekNamedPipe(reader.get(), nullptr, 0, nullptr, &available, nullptr)) {
			if (GetLastError() != ERROR_BROKEN_PIPE && GetLastError() != ERROR_PIPE_NOT_CONNECTED) {
				windowsError("Read asset pipeline output");
			}
			reader.reset();
			return 0;
		}
		if (!available) {
			return 0;
		}
		DWORD count = 0;
		if (!ReadFile(reader.get(), destination, static_cast<DWORD>(std::min<size_t>(available, maximum)), &count, nullptr)) {
			windowsError("Read asset pipeline output");
		}
		return count;
	}

	std::optional<int> exitStatus() const {
		switch (WaitForSingleObject(child.get(), 0)) {
		case WAIT_TIMEOUT:
			return {};
		case WAIT_OBJECT_0: {
			DWORD code = 0;
			if (!GetExitCodeProcess(child.get(), &code)) {
				windowsError("Read asset pipeline exit code");
			}
			return static_cast<int>(code);
		}
		default:
			windowsError("Poll asset pipeline");
		}
	}
#elif defined(IKIGAI_BUILD_MANAGER_POSIX)
	Descriptor reader {};
	pid_t child = -1;

	Process(const fs::path& root, const fs::path& executable, const std::vector<fs::path>& arguments) {
		int pipes[2] {};
#if defined(__linux__)
		checkPosix(pipe2(pipes, O_CLOEXEC) == -1 ? errno : 0, "Create Build Manager output pipe");
#else
		checkPosix(pipe(pipes) == -1 ? errno : 0, "Create Build Manager output pipe");
#endif
		reader.reset(pipes[0]);
		Descriptor writer(pipes[1]);
		reader.isolateFromStandardStreams();
		writer.isolateFromStandardStreams();
		checkPosix(fcntl(reader.get(), F_SETFL, O_NONBLOCK) == -1 ? errno : 0, "Set Build Manager output pipe access");

		SpawnActions actions;
		checkPosix(posix_spawn_file_actions_addopen(&actions.value, STDIN_FILENO, "/dev/null", O_RDONLY, 0), "Redirect Build Manager input");
		checkPosix(posix_spawn_file_actions_adddup2(&actions.value, writer.get(), STDOUT_FILENO), "Redirect Build Manager output");
		checkPosix(posix_spawn_file_actions_adddup2(&actions.value, writer.get(), STDERR_FILENO), "Redirect Build Manager errors");

		checkPosix(posix_spawn_file_actions_addchdir_np(&actions.value, root.c_str()), "Set editor process directory");
		std::vector<std::string> command { executable.native() };
		for (const auto& argument : arguments) {
			command.push_back(argument.native());
		}
		std::vector<char*> argv;
		for (auto& argument : command) {
			argv.push_back(argument.data());
		}
		argv.push_back(nullptr);
#ifdef __APPLE__
		auto* environment = *_NSGetEnviron();
#else
		auto* environment = environ;
#endif
		checkPosix(posix_spawn(&child, executable.c_str(), &actions.value, nullptr, argv.data(), environment), "Launch editor process");
	}

	void terminate() const {
		if (child != -1 && kill(child, SIGKILL) == -1 && errno != ESRCH) {
			checkPosix(errno, "Cancel editor process");
		}
	}

	void wait() noexcept {
		if (child != -1) {
			while (waitpid(child, nullptr, 0) == -1 && errno == EINTR) { }
			child = -1;
		}
	}

	~Process() {
		if (child != -1) {
			// The editor can release its window without waiting on a running child.
			try {
				std::thread([process = child] {
					while (waitpid(process, nullptr, 0) == -1 && errno == EINTR) { }
				}).detach();
			} catch (const std::system_error&) {
				waitpid(child, nullptr, WNOHANG);
			}
		}
	}

	size_t read(char* destination, size_t maximum) {
		if (reader.get() == -1) {
			return 0;
		}
		const auto count = ::read(reader.get(), destination, maximum);
		if (count > 0) {
			return static_cast<size_t>(count);
		}
		if (count == 0) {
			reader.reset();
		}
		else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
			checkPosix(errno, "Read asset pipeline output");
		}
		return 0;
	}

	std::optional<int> exitStatus() {
		int status = 0;
		const auto result = waitpid(child, &status, WNOHANG);
		if (result == 0 || (result == -1 && errno == EINTR)) {
			return {};
		}
		checkPosix(result == -1 ? errno : 0, "Poll asset pipeline");
		child = -1;
		return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
	}
#else
	Process(const fs::path&, const fs::path&, const std::vector<fs::path>&) {
		throw std::runtime_error("Launching project tools requires a desktop editor.");
	}

	void terminate() { }
	void wait() noexcept { }

	size_t read(char*, size_t) {
		return 0;
	}

	std::optional<int> exitStatus() {
		return 1;
	}
#endif
	std::optional<int> completed {};
};

EditorProcess::EditorProcess() = default;
EditorProcess::~EditorProcess() = default;

void EditorProcess::start(const fs::path& executable, const fs::path& directory, const std::vector<fs::path>& arguments) {
	if (mProcess) {
		throw std::logic_error("An editor process is already running.");
	}
	mOutput.clear();
	mExitCode = 1;
	mCancelled = false;
	const auto check = [](const fs::path& argument) {
		if (argument.native().find(fs::path::value_type {}) != fs::path::string_type::npos) {
			throw std::invalid_argument("Process arguments cannot contain null bytes.");
		}
	};
	check(executable);
	check(directory);
	for (const auto& argument : arguments) {
		check(argument);
	}
	mProcess = std::make_unique<Process>(directory, executable, arguments);
	mExitCode = 0;
}

void EditorProcess::cancel() {
	if (mProcess && !mCancelled) {
		if (!mProcess->completed) {
			mProcess->terminate();
		}
		mCancelled = true;
	}
}

void EditorProcess::stop() noexcept {
	if (!mProcess) {
		return;
	}
	try {
		cancel();
	} catch (const std::system_error&) {
		// A failed termination still requires reaping the child before releasing its job directory.
	}
	mProcess->wait();
	mExitCode = mCancelled ? 130 : 1;
	mProcess.reset();
}

void EditorProcess::poll() {
	if (!mProcess) {
		return;
	}
	try {
		if (!mProcess->completed) {
			mProcess->completed = mProcess->exitStatus();
		}
		size_t remaining = ReadLimitPerFrame;
		std::array<char, 8192> buffer;
		while (remaining) {
			const auto count = mProcess->read(buffer.data(), std::min(buffer.size(), remaining));
			if (!count) {
				break;
			}
			mOutput.append(buffer.data(), count);
			remaining -= count;
		}
		discardOldOutput(mOutput);
		if (mProcess->completed && remaining) {
			mExitCode = mCancelled ? 130 : *mProcess->completed;
			mProcess.reset();
		}
	} catch (const std::exception& error) {
		mOutput += std::string("\n[error] ") + error.what() + '\n';
		discardOldOutput(mOutput);
		stop();
		mExitCode = 1;
	}
}

bool EditorProcess::running() const {
	return static_cast<bool>(mProcess);
}

int EditorProcess::exitCode() const {
	return mExitCode;
}

const std::string& EditorProcess::output() const {
	return mOutput;
}

#if USE_JSON_VIEWS && !defined(OCULUS)
BuildPipelineRunner::BuildPipelineRunner() = default;
BuildPipelineRunner::~BuildPipelineRunner() = default;

bool BuildPipelineRunner::start(const std::vector<std::string>& arguments) {
	if (running()) {
		return false;
	}
	mError.clear();
	try {
		const auto root = projectRoot();
		std::vector<fs::path> command { "-E", "-s", "-X", "utf8", "-u", root / PipelineScript };
		for (const auto& argument : arguments) {
			command.push_back(utf8Path(argument));
		}
		mProcess.start(projectPython(root), root, command);
		return true;
	} catch (const std::exception& error) {
		mError = std::string("[error] ") + error.what() + '\n';
		return false;
	}
}

void BuildPipelineRunner::poll() {
	mProcess.poll();
}

bool BuildPipelineRunner::running() const {
	return mProcess.running();
}

int BuildPipelineRunner::exitCode() const {
	return mError.empty() ? mProcess.exitCode() : 1;
}

const std::string& BuildPipelineRunner::output() const {
	return mError.empty() ? mProcess.output() : mError;
}
#endif
}

#endif
