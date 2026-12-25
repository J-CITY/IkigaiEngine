#if USE_IKIGAI_SCRIPT
#include "ikigaiScriptRuntime.h"
#include "ikigaiScriptLoader.h"
#include "scriptVfsPath.h"
#include "utilsModule/log/loggerDefine.h"
#include <Library/exception.h>
#include <Library/ikigaiScript.h>
#if defined(USE_EDITOR)
#include "scriptBreakpoint.h"
#include "visualScriptDebug.h"
#include <algorithm>
#include <atomic>
#include <charconv>
#include <mutex>
#include <span>
#include <string_view>
#endif

namespace IKIGAI::SCRIPTING {
namespace {
	void reportScriptError(const std::string& path, const char* callback, const std::string& reason) {
		const auto message = "IkigaiScript '" + path + "' " + callback + ": " + reason;
		LOG_ERROR << message;
		IKIGAI_COUT(message);
	}

#if defined(USE_EDITOR)
	std::atomic<std::uint64_t> nextDebugRuntimeId = 1;

	std::string formatWatchString(std::string_view value) {
		constexpr std::size_t maxBytes = 160;
		auto length = std::min(value.size(), maxBytes);
		// A multibyte code point must remain intact in the ImGui text buffer.
		while (length > 0 && length < value.size() && (static_cast<unsigned char>(value[length]) & 0xc0) == 0x80) {
			--length;
		}
		std::string text = "\"";
		for (char character : value.substr(0, length)) {
			switch (character) {
			case '\\':
				text += "\\\\";
				break;
			case '"':
				text += "\\\"";
				break;
			case '\n':
				text += "\\n";
				break;
			case '\r':
				text += "\\r";
				break;
			case '\t':
				text += "\\t";
				break;
			case '\0':
				text += "\\0";
				break;
			default:
				text += character;
				break;
			}
		}
		text += '"';
		if (length < value.size()) {
			text += "...";
		}
		return text;
	}

	std::optional<std::string> formatWatchValue(const IkigaiScript::Value& value) {
		using IkigaiScript::Type;
		switch (value.getType()) {
		case Type::Null:
			return "null";
		case Type::Bool:
			return value.value.asBool ? "true" : "false";
		case Type::Int:
			return std::to_string(value.value.asInt);
		case Type::Float: {
			char number[64];
			const auto conversion = std::to_chars(number, number + sizeof(number), value.value.asFloat);
			return std::string(number, conversion.ptr);
		}
		case Type::String:
			return formatWatchString(value.value.asString);
		default:
			return {};
		}
	}

	std::vector<VISUAL_DEBUG::WatchValue> captureWatches(IkigaiScript::IkigaiScriptInterpreter& vm) {
		constexpr std::size_t maxWatches = 32;
		std::vector<VISUAL_DEBUG::WatchValue> watches;
		const auto scope = vm.getGlobalScope();
		if (!scope) {
			return watches;
		}
		std::scoped_lock lock(scope->varInsert);
		for (const auto& [name, binding] : scope->variables) {
			if (binding) {
				if (auto value = formatWatchValue(binding->value)) {
					watches.push_back({ name, std::move(*value) });
				}
			}
			if (watches.size() == maxWatches) {
				break;
			}
		}
		std::ranges::sort(watches, {}, &VISUAL_DEBUG::WatchValue::name);
		return watches;
	}

	class ExecutionTrace final : public IkigaiScript::ExecutionObserver {
	public:
		ExecutionTrace(IkigaiScript::IkigaiScriptInterpreter& vm, std::string_view filename, std::uint64_t runtimeId, const char* callback)
			: mVm(vm)
			, mPath(filename)
			, mRuntimeId(runtimeId)
			, mCallback(callback)
			, mSession(filename.ends_with(".generated.ik") ? VISUAL_DEBUG::DETAIL::activeSession() : 0) {
			if (mSession) {
				mPrevious = mVm.executionObserver;
				mVm.setExecutionObserver(this);
			}
		}

		~ExecutionTrace() override {
			if (mSession) {
				mVm.setExecutionObserver(mPrevious);
			}
		}

		void setArguments(std::span<const std::string> names, std::span<const IkigaiScript::ValuePtr> values) noexcept {
			mArgNames = names;
			mArgValues = values;
		}

		void onEnterNode(int nodeId) noexcept override {
			mLastNodeId = nodeId;
			try {
				if (VISUAL_DEBUG::DETAIL::claimBreakpoint(mSession, mPath, mRuntimeId, nodeId)) {
					publish({}, true);
				}
			} catch (...) {
				// Debug instrumentation cannot alter execution of a gameplay callback.
			}
		}

		void finish(std::string_view diagnostic = {}) noexcept {
			if (mSession) {
				publish(diagnostic, false);
			}
		}

	private:
		void publish(std::string_view diagnostic, bool hit) noexcept {
			try {
				VISUAL_DEBUG::Snapshot snapshot;
				snapshot.lastNodeId = mLastNodeId;
				snapshot.runtimeId = mRuntimeId;
				snapshot.callback = mCallback;
				snapshot.diagnostic = diagnostic.substr(0, 4096);
				snapshot.watches = captureWatches(mVm);
				const auto argumentCount = std::min(mArgNames.size(), mArgValues.size());
				for (std::size_t index = 0; index < argumentCount; ++index) {
					if (mArgValues[index]) {
						if (auto value = formatWatchValue(*mArgValues[index])) {
							snapshot.watches.push_back({ "arg." + mArgNames[index], std::move(*value) });
						}
					}
				}
				snapshot.breakpointHit = hit;
				VISUAL_DEBUG::DETAIL::publish(mSession, mPath, std::move(snapshot));
			} catch (...) {
				// Out-of-memory or logging failures leave the engine runtime unaffected.
			}
		}

		IkigaiScript::IkigaiScriptInterpreter& mVm;
		std::string_view mPath;
		std::uint64_t mRuntimeId = 0;
		const char* mCallback = nullptr;
		std::uint64_t mSession = 0;
		IkigaiScript::ExecutionObserver* mPrevious = nullptr;
		int mLastNodeId = 0;
		std::span<const std::string> mArgNames {};
		std::span<const IkigaiScript::ValuePtr> mArgValues {};
	};
#endif
}

struct IkigaiScriptRuntime::State {
	std::string source;
	std::string filename;
	IkigaiScript::IkigaiScriptInterpreter vm;
	// Native functions can refer to their binding object until the VM is cleared.
	std::shared_ptr<void> bindings;
#if defined(USE_EDITOR)
	std::uint64_t debugRuntimeId = 0;
#endif
	~State() {
		vm.clearState();
	}
};

bool IkigaiScriptRuntime::loadFromVfs(const InstallBindings& installBindings) {
	healthy = false;
	try {
#if defined(USE_EDITOR)
		const auto runtimeId = state ? state->debugRuntimeId : nextDebugRuntimeId.fetch_add(1);
#endif
		state = std::make_unique<State>();
		state->filename = IkigaiScriptVfsPath(path);
#if defined(USE_EDITOR)
		state->debugRuntimeId = runtimeId;
		ExecutionTrace trace(state->vm, state->filename, runtimeId, "load");
		try {
#endif
			state->bindings = installBindings(state->vm);

			const auto bytes = readBytes(state->filename);
			if (!bytes) {
				throw std::runtime_error("Cannot open " + state->filename);
			}
#if defined(USE_EDITOR)
			SCRIPT_DEBUG::CallbackTrace sourceTrace(state->vm, state->filename, *bytes, runtimeId);
#endif
			loadIkigaiScript(state->vm, state->filename, *bytes, state->source);
#if defined(USE_EDITOR)
			trace.finish();
		} catch (const IkigaiScript::Exception& error) {
			trace.finish(error.errStr);
			throw;
		} catch (const std::exception& error) {
			trace.finish(error.what());
			throw;
		}
#endif
		healthy = true;
		return true;
	} catch (const IkigaiScript::Exception& e) {
		reportScriptError(path, "load", e.errStr);
	} catch (const std::exception& e) {
		reportScriptError(path, "load", e.what());
	}
	return false;
}

IkigaiScriptRuntime::IkigaiScriptRuntime(const std::string& script, ReadScriptBytes& readBytes, const InstallBindings& installBindings)
	: path(script)
	, readBytes(readBytes) {
	loadFromVfs(installBindings);
}
IkigaiScriptRuntime::~IkigaiScriptRuntime() = default;

bool IkigaiScriptRuntime::reload(const InstallBindings& installBindings) {
	return loadFromVfs(installBindings);
}

void IkigaiScriptRuntime::call(const char* method) {
	callInternal(method, {});
}

void IkigaiScriptRuntime::call(const char* method, double dt) {
	callInternal(method, { dt });
}
void IkigaiScriptRuntime::callEntity(const char* method, int entity) {
	callInternal(method, { entity });
}
void IkigaiScriptRuntime::callNamedEvent(const char* method, std::string_view name) {
	callInternal(method, { name });
}
void IkigaiScriptRuntime::callAnimation(
	const char* method, const std::string& name, const std::string& clip, double timeSeconds, int phase, double value, const std::string& text) {
	callInternal(method, { std::string_view(name), std::string_view(clip), timeSeconds, phase, value, std::string_view(text) });
}

void IkigaiScriptRuntime::callInternal(const char* method, std::initializer_list<Argument> arguments) {
	if (!healthy) {
		return;
	}
	auto& functions = state->vm.getGlobalScope()->functions;
	auto it = functions.find(method);
	if (it == functions.end()) {
		return;
	}
	auto fn = it->second;
	IkigaiScript::List values;
#if defined(USE_EDITOR)
	ExecutionTrace trace(state->vm, state->filename, state->debugRuntimeId, method);
	SCRIPT_DEBUG::CallbackTrace sourceTrace(state->vm, state->filename, state->source, state->debugRuntimeId);
#endif
	try {
		values.reserve(arguments.size());
		for (const auto& argument : arguments) {
			if (auto integer = std::get_if<int>(&argument)) {
				values.push_back(state->vm.makeValue(static_cast<IkigaiScript::Int>(*integer)));
			}
			else if (auto number = std::get_if<double>(&argument)) {
				values.push_back(state->vm.makeValue(static_cast<IkigaiScript::Float>(*number)));
			}
			else {
				values.push_back(state->vm.makeValue(std::string(std::get<std::string_view>(argument))));
			}
		}
#if defined(USE_EDITOR)
		trace.setArguments(fn->argNames, values);
#endif
		state->vm.callFunction(fn, values);
		if (state->vm.__EXEPTION__ != IkigaiScript::ExceptionType::None) {
			throw std::runtime_error(
				state->vm.__DEBUG_OUT__.empty() ? "Script evaluation failed (see interpreter diagnostic)" : state->vm.__DEBUG_OUT__);
		}
#if defined(USE_EDITOR)
		trace.finish();
#endif
	} catch (const IkigaiScript::Exception& e) {
		healthy = false;
#if defined(USE_EDITOR)
		trace.finish(e.errStr);
#endif
		reportScriptError(path, method, e.errStr);
	} catch (const std::exception& e) {
		healthy = false;
#if defined(USE_EDITOR)
		trace.finish(e.what());
#endif
		reportScriptError(path, method, e.what());
	}
}
}
#endif
