#include "postProcessVolumeComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/jsonLoader.h"
#include "resourceModule/serviceManager.h"
#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>

namespace IKIGAI::ECS {
namespace {
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<PostProcessVolumeComponent>();

	std::shared_ptr<ColorLut> readCube(const std::string& path) {
		auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getFile(path);
		if (!path.ends_with(".cube") || !file || !file->isValid()) {
			throw std::invalid_argument("Missing .cube LUT: " + path);
		}
		std::istringstream stream(file->readStr());
		auto lut = std::make_shared<ColorLut>();
		int count = 0;
		int lineNumber = 0;
		const auto error = [&] { throw std::invalid_argument("Invalid LDR .cube LUT at " + path + ":" + std::to_string(lineNumber)); };
		for (std::string line; std::getline(stream, line);) {
			++lineNumber;
			line = line.substr(0, line.find('#'));
			std::istringstream row(line);
			row.imbue(std::locale::classic());
			std::string key;
			if (!(row >> key) || key == "TITLE") {
				continue;
			}
			if (key == "LUT_3D_SIZE") {
				if (lut->size != 0 || !(row >> lut->size) || lut->size < 2 || lut->size > 64) {
					error();
				}
				lut->pixels.resize(4 * lut->size * lut->size * lut->size, 255);
			}
			else if (key == "DOMAIN_MIN" || key == "DOMAIN_MAX") {
				for (int i = 0; i < 3; ++i) {
					float channel = 0;
					if (!(row >> channel) || channel != (key == "DOMAIN_MIN" ? 0.f : 1.f)) {
						error();
					}
				}
			}
			else {
				const int n = lut->size;
				if (count >= n * n * n) {
					error();
				}
				row.clear();
				row.seekg(0);
				const int red = count % n;
				const int green = (count / n) % n;
				const int blue = count / (n * n);
				const int offset = 4 * ((green * n + blue) * n + red);
				for (int i = 0; i < 3; ++i) {
					float channel = 0;
					if (!(row >> channel) || !std::isfinite(channel)) {
						error();
					}
					lut->pixels[offset + i] = static_cast<uint8_t>(std::lround(std::clamp(channel, 0.f, 1.f) * 255.f));
				}
				++count;
			}
			if (row >> key) {
				error();
			}
		}
		if (!count || count != lut->size * lut->size * lut->size) {
			error();
		}
		return lut;
	}

	void check(float value, float low, float high, const char* name) {
		if (!std::isfinite(value) || value < low || value > high) {
			throw std::invalid_argument(std::string("Invalid post-process value: ") + name);
		}
	}
	void validate(const PostProcessProfile& profile) {
		if (profile.Exposure) {
			check(*profile.Exposure, 0.00001, 65536, "Exposure");
		}
		if (profile.Compensation) {
			check(*profile.Compensation, -24, 24, "Compensation");
		}
		if (profile.MinEV100) {
			check(*profile.MinEV100, -24, 24, "MinEV100");
		}
		if (profile.MaxEV100) {
			check(*profile.MaxEV100, -24, 24, "MaxEV100");
		}
		if (profile.SpeedUp) {
			check(*profile.SpeedUp, 0, 100, "SpeedUp");
		}
		if (profile.SpeedDown) {
			check(*profile.SpeedDown, 0, 100, "SpeedDown");
		}
		if (profile.LowPercent) {
			check(*profile.LowPercent, 0, 0.99, "LowPercent");
		}
		if (profile.HighPercent) {
			check(*profile.HighPercent, 0.01, 1, "HighPercent");
		}
		if (profile.BloomStrength) {
			check(*profile.BloomStrength, 0, 10, "BloomStrength");
		}
		if (profile.Saturation) {
			check(*profile.Saturation, 0, 4, "Saturation");
		}
		if (profile.Vignette) {
			check(*profile.Vignette, 0, 1, "Vignette");
		}
		if (profile.Radius) {
			check(*profile.Radius, 0, 1, "Radius");
		}
		if (profile.Softness) {
			check(*profile.Softness, 0.001, 1, "Softness");
		}
		if (profile.Roundness) {
			check(*profile.Roundness, 0, 1, "Roundness");
		}
		if (profile.LutIntensity) {
			check(*profile.LutIntensity, 0, 1, "LutIntensity");
		}
		if (profile.VignetteColor) {
			const auto color = *profile.VignetteColor;
			for (float channel : { color.x, color.y, color.z }) {
				check(channel, 0, 1, "VignetteColor");
			}
		}
		if ((profile.MinEV100 && profile.MaxEV100 && *profile.MinEV100 > *profile.MaxEV100)
			|| (profile.LowPercent && profile.HighPercent && *profile.LowPercent >= *profile.HighPercent)) {
			throw std::invalid_argument("Inverted exposure range");
		}
	}
}

PostProcessVolumeComponent::PostProcessVolumeComponent(UTILS::Ref<Object> object)
	: ComponentBase(object) {
	__NAME__ = GetComponentName<PostProcessVolumeComponent>();
	mSettings.Type = GetType<PostProcessVolumeComponent>();
}
PostProcessVolumeComponent::PostProcessVolumeComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor)
	: PostProcessVolumeComponent(object) {
	configure(static_cast<const Descriptor&>(descriptor));
}
PostProcessVolumeComponent::Descriptor PostProcessVolumeComponent::getDescriptor() const {
	return mSettings;
}

void PostProcessVolumeComponent::configure(const Descriptor& settings, bool reload) {
	auto shape = PostProcessShape::Global;
	if (settings.Shape == "Box") {
		shape = PostProcessShape::Box;
	}
	else if (settings.Shape == "Sphere") {
		shape = PostProcessShape::Sphere;
	}
	else if (settings.Shape != "Global") {
		throw std::invalid_argument("Unknown volume shape: " + settings.Shape);
	}
	check(settings.Weight, 0, 1, "Weight");
	check(settings.BlendDistance, 0, 1e9f, "BlendDistance");
	check(settings.Radius, .0001f, 1e9f, "Radius");
	for (float extent : { settings.HalfExtents.x, settings.HalfExtents.y, settings.HalfExtents.z }) {
		check(extent, .0001f, 1e9f, "HalfExtents");
	}
	if (reload || settings.Profile != mSettings.Profile) {
		PostProcessProfile profile {};
		std::optional<ExposureMode> mode {};
		std::shared_ptr<const ColorLut> lut {};
		if (!settings.Profile.empty()) {
			auto result = UTILS::FromJson<PostProcessProfile>(settings.Profile);
			if (result.isErr()) {
				throw std::invalid_argument("Cannot load post-process profile " + settings.Profile + ": " + result.unwrapErr().text);
			}
			profile = result.unwrap();
			validate(profile);
			if (profile.Mode) {
				if (*profile.Mode == "Manual") {
					mode = ExposureMode::Manual;
				}
				else if (*profile.Mode == "Average") {
					mode = ExposureMode::Average;
				}
				else if (*profile.Mode == "Histogram") {
					mode = ExposureMode::Histogram;
				}
				else {
					throw std::invalid_argument("Unknown exposure mode: " + *profile.Mode);
				}
			}
			if (profile.Lut && !profile.Lut->empty()) {
				lut = readCube(*profile.Lut);
			}
		}
		mProfile = std::move(profile);
		mMode = mode;
		mLut = std::move(lut);
	}
	mSettings = settings;
	mShape = shape;
}
}
