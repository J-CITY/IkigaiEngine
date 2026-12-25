#pragma once

#if defined(USE_EDITOR) && USE_IKIGAI_SCRIPT
#include <Library/debug/DebugSession.hpp>
#include <unordered_set>

namespace IkigaiScript {
class IkigaiScriptInterpreter;
}

namespace IKIGAI::SCRIPTING::SCRIPT_DEBUG {
struct Hit {
	IkigaiScript::DebugSnapshot snapshot {};
	int line = 0;
	std::uint64_t runtimeId = 0;
};

// Arm one saved source revision. The first matching instance wins each frame.
void arm(std::string path, std::string source, std::unordered_set<int> lines);
void disarm();
std::optional<Hit> takeHit();

struct Target;
class CallbackTrace final : public IkigaiScript::DebugObserver {
public:
	CallbackTrace(IkigaiScript::IkigaiScriptInterpreter& vm, const std::string& path, const std::string& source, std::uint64_t runtimeId);
	~CallbackTrace() override;
	CallbackTrace(const CallbackTrace&) = delete;
	CallbackTrace& operator=(const CallbackTrace&) = delete;

private:
	bool interruptRequested() const override;
	bool beforeStatement(const IkigaiScript::DebugLocation& location, const std::function<IkigaiScript::DebugSnapshot()>& capture) override;
	void output(std::string_view text) override;

	IkigaiScript::IkigaiScriptInterpreter& mVm;
	std::shared_ptr<Target> mTarget {};
	std::uint64_t mRuntimeId = 0;
};
}
#endif
