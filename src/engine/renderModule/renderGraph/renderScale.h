#pragma once

#include <optional>
#include <serdepp/attribute/default.hpp>
#include <serdepp/serializer.hpp>

namespace IKIGAI::RENDER {
struct RenderScaleSettings {
	float scale = 1.0f;
	bool dynamic = false;
	float minimum = 0.5f;
	float targetMilliseconds = 16.67f;
	bool operator==(const RenderScaleSettings&) const = default;
	void validate() const;

	template <class Context> static constexpr auto serde(Context& context, RenderScaleSettings& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&RenderScaleSettings::scale, "scale", default_ { 1.0f })
			.field(&RenderScaleSettings::dynamic, "dynamic", default_ { false })
			.field(&RenderScaleSettings::minimum, "minimum", default_ { 0.5f })
			.field(&RenderScaleSettings::targetMilliseconds, "targetMilliseconds", default_ { 16.67f });
	}
};

// Each sample is a completed GPU frame, not a CPU delta or a profiler percentile.
class RenderScaleController {
	float mScale = 1.0f;
	double mAverage = 0.0;
	unsigned mSamples = 0;
	unsigned mSkipSamples = 0;
	unsigned mOverBudget = 0;
	unsigned mUnderBudget = 0;

public:
	float update(const RenderScaleSettings& settings, std::optional<double> elapsedMilliseconds, bool reset);
};
}
