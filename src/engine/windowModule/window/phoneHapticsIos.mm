#include "phoneHaptics.h"
#import <CoreHaptics/CoreHaptics.h>
#import <UIKit/UIKit.h>

namespace IKIGAI::WINDOW::PhoneHaptics {
namespace {
	// One built-in actuator, owned by the SDL main thread. Never replay an interrupted pulse.
	CHHapticEngine* engine = nil;
	id<CHHapticPatternPlayer> player = nil;

	bool stopPlayer() {
		const bool stopped = !player || [player stopAtTime:CHHapticTimeImmediate error:nullptr];
		player = nil;
		return stopped;
	}
}

bool available() {
	return [CHHapticEngine capabilitiesForHardware].supportsHaptics;
}

HapticResult playPulse(float amplitude, std::uint32_t durationMs) {
	if (!available()) {
		return HapticResult::Unsupported;
	}
	if (durationMs > 30000) {
		return HapticResult::Invalid;
	}
	if (![NSThread isMainThread]) {
		return HapticResult::Failed;
	}
	@autoreleasepool {
		if (!engine) {
			engine = [[CHHapticEngine alloc] initAndReturnError:nullptr];
			engine.playsHapticsOnly = YES;
			engine.autoShutdownEnabled = YES;
		}
		// Restart after idle shutdown or interruption, using a fresh player even after a server reset.
		if (![engine startAndReturnError:nullptr]) {
			engine = nil;
			player = nil;
			return HapticResult::Failed;
		}
		auto* intensity = [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:amplitude];
		auto* event = [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous
													parameters:@[ intensity ]
												  relativeTime:0
													  duration:durationMs / 1000.0];
		auto* pattern = [[CHHapticPattern alloc] initWithEvents:@[ event ] parameters:@[] error:nullptr];
		if (!pattern) {
			return HapticResult::Failed;
		}
		auto next = [engine createPlayerWithPattern:pattern error:nullptr];
		if (!next) {
			return HapticResult::Failed;
		}
		stopPlayer();
		if (![next startAtTime:CHHapticTimeImmediate error:nullptr]) {
			return HapticResult::Failed;
		}
		player = next;
		return HapticResult::Accepted;
	}
}

HapticResult playEffect(HapticEffect effect, float strength) {
	if (!available()) {
		return HapticResult::Unsupported;
	}
	if (![NSThread isMainThread]) {
		return HapticResult::Failed;
	}
	@autoreleasepool {
		stopPlayer();
		switch (effect) {
		case HapticEffect::LightImpact:
		case HapticEffect::HeavyImpact: {
			const auto style = effect == HapticEffect::LightImpact ? UIImpactFeedbackStyleLight : UIImpactFeedbackStyleHeavy;
			auto* impact = [[UIImpactFeedbackGenerator alloc] initWithStyle:style];
			if (strength == 1.f) {
				[impact impactOccurred];
			}
			else {
				[impact impactOccurredWithIntensity:strength];
			}
			break;
		}
		case HapticEffect::Selection:
			[[UISelectionFeedbackGenerator new] selectionChanged];
			break;
		case HapticEffect::Success:
		case HapticEffect::Error: {
			const auto type = effect == HapticEffect::Success ? UINotificationFeedbackTypeSuccess : UINotificationFeedbackTypeError;
			[[UINotificationFeedbackGenerator new] notificationOccurred:type];
			break;
		}
		default:
			return HapticResult::Invalid;
		}
		return HapticResult::Accepted;
	}
}

HapticResult stop() {
	if (!available()) {
		return HapticResult::Unsupported;
	}
	if (![NSThread isMainThread]) {
		return HapticResult::Failed;
	}
	return stopPlayer() ? HapticResult::Accepted : HapticResult::Failed;
}
}
