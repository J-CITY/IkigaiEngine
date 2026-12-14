#if USE_IKIGAI_SCRIPT
#include "ikigaiScriptLoader.h"
#include "scriptVfsPath.h"
#include "utilsModule/stringUtils.h"
#include <Library/ikigaiScript.h>
#include <stdexcept>

namespace IKIGAI::SCRIPTING {
void loadIkigaiScript(IkigaiScript::IkigaiScriptInterpreter& vm, const std::string& path, std::string_view bytes, std::string& sourceStorage) {
	try {
		bool failed = false;
		if (IsIkigaiBytecode(path)) {
			vm.runCompiledScriptString(bytes);
		}
		else {
			sourceStorage = UTILS::NormalizeTextInput(bytes);
			failed = vm.evaluate(sourceStorage);
		}
		if (failed || vm.__EXEPTION__ != IkigaiScript::ExceptionType::None) {
			throw std::runtime_error(vm.__DEBUG_OUT__.empty() ? "Script evaluation failed" : vm.__DEBUG_OUT__);
		}
	} catch (const IkigaiScript::Exception& error) {
		throw std::runtime_error(path + ": " + error.errStr);
	} catch (const std::exception& error) {
		throw std::runtime_error(path + ": " + error.what());
	}
}
}
#endif
