#pragma once
#include "component.h"
#include "mathModule/math.h"
#include <optional>

namespace IKIGAI::ECS {
enum class PostProcessShape { Global, Box, Sphere };
enum class ExposureMode { Manual, Average, Histogram };

// A missing value leaves lower priority volumes untouched.
struct PostProcessProfile {
	std::optional<std::string> Mode {};
	std::optional<std::string> Lut {};
	std::optional<MATH::Vector3f> VignetteColor {};
	std::optional<float> Exposure {};
	std::optional<float> Compensation {};
	std::optional<float> MinEV100 {};
	std::optional<float> MaxEV100 {};
	std::optional<float> SpeedUp {};
	std::optional<float> SpeedDown {};
	std::optional<float> LowPercent {};
	std::optional<float> HighPercent {};
	std::optional<float> BloomStrength {};
	std::optional<float> Saturation {};
	std::optional<float> Vignette {};
	std::optional<float> Radius {};
	std::optional<float> Softness {};
	std::optional<float> Roundness {};
	std::optional<float> LutIntensity {};
	template <class C> static void serde(C& context, PostProcessProfile& value) {
		using Self = PostProcessProfile;
		serde::serde_struct(context, value)
			.field(&Self::Mode, "Mode")
			.field(&Self::Lut, "Lut")
			.field(&Self::VignetteColor, "VignetteColor")
			.field(&Self::Exposure, "Exposure")
			.field(&Self::Compensation, "Compensation")
			.field(&Self::MinEV100, "MinEV100")
			.field(&Self::MaxEV100, "MaxEV100")
			.field(&Self::SpeedUp, "SpeedUp")
			.field(&Self::SpeedDown, "SpeedDown")
			.field(&Self::LowPercent, "LowPercent")
			.field(&Self::HighPercent, "HighPercent")
			.field(&Self::BloomStrength, "BloomStrength")
			.field(&Self::Saturation, "Saturation")
			.field(&Self::Vignette, "Vignette")
			.field(&Self::Radius, "Radius")
			.field(&Self::Softness, "Softness")
			.field(&Self::Roundness, "Roundness")
			.field(&Self::LutIntensity, "LutIntensity");
	}
};

struct ColorLut {
	int size = 0;
	// RGBA8 slices laid out horizontally. Red varies fastest in a .cube file.
	std::vector<uint8_t> pixels {};
};

class PostProcessVolumeComponent : public ComponentBase {
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		std::string Profile {};
		std::string Shape = "Global";
		bool Enabled = true;
		int Priority = 0;
		float Weight = 1;
		float BlendDistance = 0;
		float Radius = 1;
		MATH::Vector3f HalfExtents { 1, 1, 1 };
		template <class C> static void serde(C& context, Descriptor& value) {
			using namespace serde::attribute;
			serde::serde_struct(context, value)
				.field(&Descriptor::Type, "PostProcessVolumeComponentType")
				.field(&Descriptor::Profile, "Profile", default_ { std::string {} })
				.field(&Descriptor::Shape, "Shape", default_ { std::string { "Global" } })
				.field(&Descriptor::Enabled, "Enabled", default_ { true })
				.field(&Descriptor::Priority, "Priority", default_ { 0 })
				.field(&Descriptor::Weight, "Weight", default_ { 1.f })
				.field(&Descriptor::BlendDistance, "BlendDistance", default_ { 0.f })
				.field(&Descriptor::Radius, "Radius", default_ { 1.f })
				.field(&Descriptor::HalfExtents, "HalfExtents", default_ { MATH::Vector3f { 1, 1, 1 } });
		}
	};
	explicit PostProcessVolumeComponent(UTILS::Ref<Object> object);
	PostProcessVolumeComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	Descriptor getDescriptor() const;
	void configure(const Descriptor& settings, bool reload = false);
	static auto GetMembers() {
		return std::tuple {};
	}

private:
	friend class PostProcessVolumeSystem;
	Descriptor mSettings {};
	PostProcessShape mShape = PostProcessShape::Global;
	PostProcessProfile mProfile {};
	std::optional<ExposureMode> mMode {};
	std::shared_ptr<const ColorLut> mLut {};
};

template <> inline std::string GetType<PostProcessVolumeComponent>() {
	return "class IKIGAI::ECS::PostProcessVolumeComponent";
}
template <> inline std::string GetComponentName<PostProcessVolumeComponent>() {
	return "PostProcessVolumeComponent";
}
}
