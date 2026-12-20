#include "phoneHaptics.h"
#include <SDL3/SDL_system.h>
#include <jni.h>

namespace IKIGAI::WINDOW::PhoneHaptics {
namespace {
	// SDL owns the activity and can replace it across lifecycle transitions.
	HapticResult request(jint effect, jfloat strength, jlong durationMs) {
		auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
		if (!env) {
			return HapticResult::Disconnected;
		}
		auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
		if (!activity) {
			if (env->ExceptionCheck()) {
				env->ExceptionClear();
				return HapticResult::Failed;
			}
			return HapticResult::Disconnected;
		}
		auto type = env->GetObjectClass(activity);
		auto method = type ? env->GetMethodID(type, "phoneHaptic", "(IFJ)Z") : nullptr;
		const bool accepted = method && env->CallBooleanMethod(activity, method, effect, strength, durationMs);
		const bool failed = env->ExceptionCheck();
		if (failed) {
			env->ExceptionClear();
		}
		env->DeleteLocalRef(type);
		env->DeleteLocalRef(activity);
		if (failed) {
			return HapticResult::Failed;
		}
		return accepted ? HapticResult::Accepted : HapticResult::Unsupported;
	}
}

bool available() {
	return request(-1, 0.f, 0) == HapticResult::Accepted;
}

HapticResult playPulse(float amplitude, std::uint32_t durationMs) {
	return request(0, amplitude, durationMs);
}

HapticResult playEffect(HapticEffect effect, float strength) {
	return request(static_cast<jint>(effect), strength, 0);
}

HapticResult stop() {
	return request(0, 0.f, 0);
}
}
