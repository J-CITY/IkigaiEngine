#include "hapticPatternStorage.h"
#include "resourceModule/jsonLoader.h"
#include "utilsModule/serialization/strictJsonFields.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include <limits>

namespace IKIGAI::CORE {
namespace {
	struct StepDescriptor {
		double strength = 0.0;
		std::uint32_t durationMs = 0;

		template <class Context> static void serde(Context& context, StepDescriptor& value) {
			serde::serde_struct(context, value)
				.field(&StepDescriptor::strength, "strength")
				.field(&StepDescriptor::durationMs, "durationMs",
					DATA::JsonIntegerRange { 1, std::numeric_limits<std::uint32_t>::max(), "Expected a positive integer durationMs" });
		}
	};
	struct PatternDescriptor {
		std::vector<StepDescriptor> steps;
		bool loop = false;
		bool triggers = false;

		template <class Context> static void serde(Context& context, PatternDescriptor& value) {
			serde::serde_struct(context, value)
				.field(&PatternDescriptor::steps, "steps", DATA::JsonContainer { nlohmann::json::value_t::array, 1 })
				.field(&PatternDescriptor::loop, "loop", serde::attribute::default_ { false })
				.field(&PatternDescriptor::triggers, "triggers", serde::attribute::default_ { false });
		}
	};
}

UTILS::Result<HAPTICS::HapticPattern, UTILS::JsonError> LoadHapticPattern(const std::string& path) {
	using Kind = UTILS::JsonError::Kind;
	if (!path.ends_with(".haptic")) {
		return UTILS::Err(UTILS::JsonError(Kind::INVALID_PATH, "Expected a .haptic asset", path));
	}
	auto resolved = UTILS::JsonDetail::ReadResolvedJson(path, nullptr);
	if (resolved.isErr()) {
		return UTILS::Err(resolved.unwrapErr());
	}
	try {
		auto document = resolved.unwrap();
		if (document.is_object()) {
			document.erase(UTILS::PARENT_KEY);
		}
		const auto descriptor = DATA::readDescriptor<PatternDescriptor>(document);
		HAPTICS::HapticPattern pattern;
		pattern.loop = descriptor.loop;
		pattern.triggers = descriptor.triggers;
		pattern.steps.reserve(descriptor.steps.size());
		for (const auto& step : descriptor.steps) {
			if (!(step.strength >= 0.0 && step.strength <= 1.0)) {
				throw std::invalid_argument("Expected strength in [0,1] at step " + std::to_string(pattern.steps.size()));
			}
			pattern.steps.push_back({ static_cast<float>(step.strength), step.durationMs });
		}
		if (!pattern.durationMs()) {
			throw std::invalid_argument("Pattern is silent or total duration exceeds uint32 milliseconds");
		}
		return UTILS::Ok(std::move(pattern));
	} catch (const std::exception& error) {
		return UTILS::Err(UTILS::JsonError(Kind::PARSE, error.what(), path));
	}
}
}
