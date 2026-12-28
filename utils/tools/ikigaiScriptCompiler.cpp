#include "utilsModule/stringUtils.h"
#include <Library/ikigaiScript.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {
void compile(const std::filesystem::path& input, const std::filesystem::path& output) {
	std::ifstream file(input, std::ios::binary);
	if (!file) {
		throw std::runtime_error("Cannot open source file");
	}
	const std::string bytes(std::istreambuf_iterator<char> { file }, {});
	const auto source = IKIGAI::UTILS::NormalizeTextInput(bytes);
	IkigaiScript::IkigaiScriptInterpreter compiler;
	// IKBC v5 distinguishes a module call from a method call at compile time.
	// Only the namespaces are needed here. The host supplies the members at load time.
	for (const char* name : { "Audio", "Debug", "FrustumBehaviour", "Host", "Inputs", "Key", "Math", "Matrix3", "Matrix4", "MouseButton",
		 "ProjectionMode", "Quaternion", "Resources", "Scenes", "UI", "Vector3", "Window" }) {
		compiler.newModule(name, 0, {});
	}
	const auto chunk = compiler.compileScript(source);
	if (!chunk || compiler.__EXEPTION__ != IkigaiScript::ExceptionType::None) {
		throw std::runtime_error("Compilation failed " + compiler.__DEBUG_OUT__);
	}
	const auto bytecode = compiler.serializeCompiledScript(*chunk);
	if (output.has_parent_path()) {
		std::filesystem::create_directories(output.parent_path());
	}
	std::ofstream stream(output, std::ios::binary);
	stream.write(bytecode.data(), static_cast<std::streamsize>(bytecode.size()));
	stream.close();
	if (!stream) {
		throw std::runtime_error("Cannot write " + output.string());
	}
}
}

int main(int argc, char** argv) {
	if (argc != 3 || std::filesystem::path(argv[1]).extension() != ".ik" || std::filesystem::path(argv[2]).extension() != ".ikbc") {
		std::cerr << "Usage: IkigaiScriptCompiler input.ik output.ikbc\n";
		return 2;
	}
	try {
		compile(argv[1], argv[2]);
		return 0;
	} catch (const IkigaiScript::Exception& error) {
		std::cerr << argv[1] << ": " << error.errStr << '\n';
	} catch (const std::exception& error) {
		std::cerr << argv[1] << ": " << error.what() << '\n';
	}
	return 1;
}
