#include "phoneHaptics.h"
#include <SDL3/SDL_system.h>
#include <algorithm>
#include <cmath>
#include <jni.h>
#include <limits>

namespace IKIGAI::HAPTICS::PhoneHaptics {
namespace {
	// SDL owns the activity and can replace it across lifecycle transitions.
	template <class Invoke> HapticResult request(const char* name, const char* signature, Invoke invoke) {
		auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
		if (!env) {
			return HapticResult::Disconnected;
		}
		if (env->PushLocalFrame(4) < 0) {
			env->ExceptionClear();
			return HapticResult::Failed;
		}
		auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
		auto type = activity ? env->GetObjectClass(activity) : nullptr;
		auto method = type ? env->GetMethodID(type, name, signature) : nullptr;
		const bool accepted = method && invoke(env, activity, method);
		const bool disconnected = !activity;
		const bool failed = env->ExceptionCheck();
		if (failed) {
			env->ExceptionClear();
		}
		env->PopLocalFrame(nullptr);
		if (failed) {
			return HapticResult::Failed;
		}
		if (disconnected) {
			return HapticResult::Disconnected;
		}
		return accepted ? HapticResult::Accepted : HapticResult::Unsupported;
	}

	HapticResult request(jint effect, jfloat strength, jlong durationMs) {
		return request("phoneHaptic", "(IFJ)Z",
			[=](JNIEnv* env, jobject activity, jmethodID method) { return env->CallBooleanMethod(activity, method, effect, strength, durationMs); });
	}
}

bool available() {
	return request(-1, 0.f, 0) == HapticResult::Accepted;
}

HapticResult playPulse(float amplitude, std::uint32_t durationMs) {
	return request(0, amplitude, durationMs);
}

HapticResult playPattern(const HapticPattern& pattern, float strength) {
	if (pattern.steps.size() >= std::numeric_limits<jsize>::max()) {
		return HapticResult::Invalid;
	}
	const auto count = static_cast<jsize>(pattern.steps.size());
	std::vector<jlong> timings(count);
	std::vector<jint> amplitudes(count);
	for (jsize i = 0; i < count; ++i) {
		const auto& step = pattern.steps[i];
		timings[i] = step.durationMs;
		amplitudes[i] = step.strength == 0.f ? 0 : std::max(1L, std::lround(step.strength * strength * 255.f));
	}
	return request("phoneHapticPattern", "([J[IZ)Z", [&](JNIEnv* env, jobject activity, jmethodID method) {
		auto times = env->NewLongArray(count);
		auto levels = times ? env->NewIntArray(count) : nullptr;
		if (!levels) {
			return false;
		}
		env->SetLongArrayRegion(times, 0, count, timings.data());
		if (env->ExceptionCheck()) {
			return false;
		}
		env->SetIntArrayRegion(levels, 0, count, amplitudes.data());
		return !env->ExceptionCheck() && env->CallBooleanMethod(activity, method, times, levels, pattern.loop);
	});
}

HapticResult playEffect(HapticEffect effect, float strength) {
	return request(static_cast<jint>(effect), strength, 0);
}

HapticResult stop() {
	return request(0, 0.f, 0);
}
}
