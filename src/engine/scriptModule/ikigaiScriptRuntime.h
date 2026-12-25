#pragma once
#if USE_IKIGAI_SCRIPT
#include "scriptSource.h"
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
namespace IkigaiScript {
class IkigaiScriptInterpreter;
}
namespace IKIGAI::SCRIPTING {
class IkigaiScriptRuntime {
public:
	using InstallBindings = std::function<std::shared_ptr<void>(IkigaiScript::IkigaiScriptInterpreter&)>;

private:
	struct State;
	std::unique_ptr<State> state;
	std::string path;
	ReadScriptBytes& readBytes;
	bool healthy = false;

	bool loadFromVfs(const InstallBindings& installBindings);

public:
	IkigaiScriptRuntime(const std::string& script, ReadScriptBytes& readBytes, const InstallBindings& installBindings);
	~IkigaiScriptRuntime();
	bool reload(const InstallBindings& installBindings);
	bool isOk() const {
		return healthy;
	}
	void call(const char* method);
	void call(const char* method, double dt);
	void callEntity(const char* method, int entity);
	void callNamedEvent(const char* method, std::string_view name);
	void callAnimation(
		const char* method, const std::string& name, const std::string& clip, double timeSeconds, int phase, double value, const std::string& text);

private:
	using Argument = std::variant<int, double, std::string_view>;
	void callInternal(const char* method, std::initializer_list<Argument> arguments);
};
}
#endif
