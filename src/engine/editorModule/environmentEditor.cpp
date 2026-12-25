#include "environmentEditor.h"
#ifdef USE_EDITOR
#include "coreModule/ecs/components/environmentComponent.h"
#include "coreModule/ecs/components/vegetationInteractorComponent.h"
#include <algorithm>
#include <array>
#include <imgui.h>

namespace IKIGAI::EDITOR {
void DrawEnvironmentEditor(ECS::EnvironmentComponent& component) {
	auto quality = component.quality();
	int tier = int(quality.Tier);
	bool qualityChanged = ImGui::Combo("Environment quality", &tier, "Custom\0Low\0Medium\0High\0");
	if (qualityChanged) {
		// Switching to Custom starts from the displayed tier's budgets.
		quality = quality.resolved();
		quality.Tier = ENVIRONMENT::QualityTier(tier);
	}
	if (quality.Tier == ENVIRONMENT::QualityTier::Custom && ImGui::TreeNode("Quality budgets")) {
		auto budget = [&](const char* label, unsigned& value, int minimum, int maximum) {
			int edited = int(value);
			if (ImGui::SliderInt(label, &edited, minimum, maximum)) {
				value = unsigned(edited);
				qualityChanged = true;
			}
		};
		budget("Cloud view steps", quality.CloudSteps, 8, 96);
		budget("Cloud light steps", quality.CloudLightSteps, 1, 6);
		budget("Cloud shadow steps", quality.CloudShadowSteps, 1, 8);
		budget("Cloud shadow interval (frames)", quality.CloudShadowUpdateFrames, 1, 120);
		budget("Maximum weather particles", quality.ParticleLimit, 0, 32768);
		budget("Maximum particle collision queries", quality.CollisionLimit, 0, 4096);
		budget("Maximum surface shelter queries", quality.SurfaceQueryLimit, 0, 4096);
		budget("Interaction capsule samples", quality.InteractionSamples, 0, 32);
		budget("Maximum fur shells", quality.FurShellLimit, 2, 32);
		qualityChanged |= ImGui::SliderFloat("Minimum IBL interval (seconds)", &quality.MinimumIblUpdateSeconds, 0, 30);
		ImGui::TreePop();
	}
	if (qualityChanged) {
		component.applyQuality(quality);
	}
	auto settings = component.effectiveSettings();
	bool changed = false;
	float hours = component.runtime().timeOfDay();
	if (ImGui::SliderFloat("Time of day (hours)", &hours, 0, 24, "%.2f")) {
		settings.TimeOfDay = hours;
		changed = true;
	}
	changed |= ImGui::Checkbox("Animate time", &settings.AnimateTime);
	changed |= ImGui::SliderFloat("Day duration (seconds)", &settings.DayDuration, 10, 3600, "%.0f", ImGuiSliderFlags_Logarithmic);
	changed |= ImGui::SliderFloat("Sun azimuth (degrees)", &settings.SunAzimuth, -180, 180);
	changed |= ImGui::SliderFloat("Sun intensity", &settings.SunIntensity, 0, 30);
	changed |= ImGui::SliderFloat("Sun scattering", &settings.SunScattering, 0, 4, "%.2f");
	changed |= ImGui::SliderFloat("Turbidity", &settings.Turbidity, 1, 20);
	changed |= ImGui::SliderFloat("Atmosphere density", &settings.AtmosphereDensity, .01f, 3);
	changed |= ImGui::SliderFloat("Haze density", &settings.FogDensity, 0, .01f, "%.4f");
	auto& fog = settings.HeightFog;
	changed |= ImGui::Checkbox("Height fog", &fog.Enabled);
	if (fog.Enabled) {
		changed |= ImGui::SliderFloat("Height fog density", &fog.Density, 0, 1, "%.4f", ImGuiSliderFlags_Logarithmic);
		changed |= ImGui::DragFloat("Base height", &fog.BaseHeight, .1f, -1e6f, 1e6f);
		changed |= ImGui::SliderFloat("Height falloff", &fog.HeightFalloff, 0, 2, "%.4f");
		changed |= ImGui::DragFloat("Fog start distance", &fog.StartDistance, .1f, 0.f, 1e6f);
		changed |= ImGui::SliderFloat("Maximum fog opacity", &fog.MaxOpacity, 0.f, 1.f);
		changed |= ImGui::ColorEdit3("Height fog color", &fog.Color.x);
	}
	if (ImGui::TreeNode("Local fog volumes")) {
		for (size_t index = 0; index < settings.LocalFog.size(); ++index) {
			auto& volume = settings.LocalFog[index];
			ImGui::PushID(int(index));
			ImGui::Text("Box %zu", index + 1);
			changed |= ImGui::Checkbox("Enabled", &volume.Enabled);
			changed |= ImGui::DragFloat3("Center", &volume.Center.x, .1f, -1e6f, 1e6f);
			changed |= ImGui::DragFloat3("Half size", &volume.HalfSize.x, .1f, .001f, 1e6f);
			changed |= ImGui::SliderFloat("Density", &volume.Density, 0.f, 10.f, "%.4f", ImGuiSliderFlags_Logarithmic);
			changed |= ImGui::ColorEdit3("Color", &volume.Color.x);
			const bool remove = ImGui::Button("Remove box");
			ImGui::PopID();
			if (remove) {
				settings.LocalFog.erase(settings.LocalFog.begin() + index);
				changed = true;
				break;
			}
		}
		if (settings.LocalFog.size() < ENVIRONMENT::MaxFogVolumes && ImGui::Button("Add box")) {
			settings.LocalFog.emplace_back().Enabled = true;
			changed = true;
		}
		ImGui::TreePop();
	}
	changed |= ImGui::SliderFloat("Sky update interval (seconds)", &settings.AtmosphereUpdateSeconds, 0, 1, "%.2f");
	changed |= ImGui::SliderFloat("Sky sun direction threshold", &settings.AtmosphereSunThreshold, .0001f, .05f, "%.4f");
	changed |= ImGui::SliderFloat("Sky height threshold (world units)", &settings.AtmosphereHeightThreshold, .1f, 20, "%.1f");
	changed |= ImGui::Checkbox("Aerial perspective", &settings.AerialPerspective);
	int cloud = int(settings.Clouds);
	if (ImGui::Combo("Cloud type", &cloud, "Cumulus\0Stratus\0Storm\0")) {
		settings.Clouds = ENVIRONMENT::CloudType(cloud);
		changed = true;
	}
	changed |= ImGui::SliderFloat("Cloud coverage", &settings.CloudCoverage, 0, 1);
	changed |= ImGui::SliderFloat("Cloud density", &settings.CloudDensity, 0, .1f);
	changed |= ImGui::SliderFloat("Cloud darkness", &settings.CloudDarkness, 0, 1);
	changed |= ImGui::SliderFloat("Cloud base height", &settings.CloudBottom, 1, 1000);
	settings.CloudTop = std::max(settings.CloudTop, settings.CloudBottom + 1);
	changed |= ImGui::SliderFloat("Cloud top height", &settings.CloudTop, settings.CloudBottom + 1, settings.CloudBottom + 1000);
	changed |= ImGui::SliderFloat("Cloud shadows", &settings.CloudShadowStrength, 0, 1);
	changed |= ImGui::SliderFloat2("Wind direction X/Z", &settings.WindDirection.x, -1, 1);
	changed |= ImGui::SliderFloat("Wind speed", &settings.WindSpeed, 0, 30);
	changed |= ImGui::SliderFloat("Cloud wind multiplier", &settings.CloudWindMultiplier, 0, 10);
	changed |= ImGui::SliderFloat("Wind gusts", &settings.GustStrength, 0, 2);
	int weather = int(settings.Precipitation);
	if (ImGui::Combo("Precipitation", &weather, "Clear\0Rain\0Snow\0")) {
		settings.Precipitation = ENVIRONMENT::Weather(weather);
		changed = true;
	}
	changed |= ImGui::SliderFloat("Precipitation intensity", &settings.PrecipitationIntensity, 0, 1);
	changed |= ImGui::SliderFloat("Transition (seconds)", &settings.TransitionSeconds, 0, 30);
	changed |= ImGui::Checkbox("Accumulate snow", &settings.SnowAccumulation);
	if (settings.SnowAccumulation) {
		changed |= ImGui::Checkbox("Snow grain and normals", &settings.SnowDetail);
		changed |= ImGui::SliderFloat("Snow accumulation rate", &settings.SnowAccumulationRate, 0, 1);
		changed |= ImGui::SliderFloat("Snow melt rate", &settings.SnowMeltRate, 0, 1);
		changed |= ImGui::Checkbox("Temperature affects snow", &settings.TemperatureEnabled);
		if (settings.TemperatureEnabled) {
			changed |= ImGui::SliderFloat("Temperature (C)", &settings.Temperature, -50, 50);
		}
	}
	auto& tracks = settings.SurfaceTracks;
	changed |= ImGui::Checkbox("Surface tracks", &tracks.Enabled);
	if (tracks.Enabled) {
		changed |= ImGui::SliderFloat("Track radius around camera", &tracks.Radius, 1, 128);
		changed |= ImGui::SliderFloat("Track recovery (seconds)", &tracks.RecoverySeconds, .01f, 3600, "%.2f", ImGuiSliderFlags_Logarithmic);
		changed |= ImGui::SliderFloat("Snow refill rate", &tracks.SnowRefillRate, 0, 1);
		changed |= ImGui::SliderFloat("Bare ground track strength", &tracks.GroundStrength, 0, 1);
		ImGui::Text("Active track stamps %.0f", component.surfaceWeather().gpu().Tracks.Grid.w);
	}
	changed |= ImGui::SliderFloat("Surface weather radius (world units)", &settings.SurfaceWeatherRadius, 1, 128);
	int surfaceQueries = int(settings.SurfaceWeatherQueryBudget);
	if (ImGui::SliderInt("Surface shelter queries per update", &surfaceQueries, 0, 256)) {
		settings.SurfaceWeatherQueryBudget = unsigned(surfaceQueries);
		changed = true;
	}
	int particles = int(settings.MaxParticles);
	if (ImGui::SliderInt("Particle budget", &particles, 0, 8192)) {
		settings.MaxParticles = unsigned(particles);
		changed = true;
	}
	if (changed) {
		component.apply(settings);
	}
	constexpr std::array<const char*, 6> presetLabels
		= { "Clear preset", "White clouds preset", "Overcast preset", "Storm preset", "Rain preset", "Snow preset" };
	for (size_t index = 0; index < presetLabels.size(); ++index) {
		if (index % 2 != 0) {
			ImGui::SameLine();
		}
		if (ImGui::Button(presetLabels[index])) {
			component.applyPreset(ENVIRONMENT::Preset(index + 1), settings.TransitionSeconds);
		}
	}
	nlohmann::json presetName = component.preset();
	ImGui::Text("Preset: %s", presetName.get<std::string>().c_str());
	if (component.presetProgress() < 1) {
		ImGui::ProgressBar(component.presetProgress(), ImVec2(-1, 0), "Environment transition");
	}
	const auto& state = component.runtime().gpu();
	ImGui::Text("Wetness %.2f, snow %.2f", state.WeatherState.z, state.WeatherState.w);
	ImGui::Text("Particles %zu, collision queries %u", component.weather().particles().size(), component.weather().queries());
	ImGui::Text("Surface shelter queries %u", component.surfaceWeather().queries());
}
void DrawVegetationInteractorEditor(ECS::VegetationInteractorComponent& component) {
	ImGui::SliderFloat("Interaction radius", &component.settings.Radius, .01f, 10);
	ImGui::SliderFloat("Capsule height", &component.settings.Height, 0, 10);
	ImGui::SliderFloat("Interaction strength", &component.settings.Strength, 0, 5);
	ImGui::SliderFloat("Recovery (seconds)", &component.settings.RecoverySeconds, 0, 5);
	ImGui::DragFloat3("Capsule offset", &component.settings.Offset.x, .01f);
	ImGui::Checkbox("Leave surface tracks", &component.settings.SurfaceTracks);
	if (component.settings.SurfaceTracks) {
		ImGui::Checkbox("Continuous wheel track", &component.settings.ContinuousTrack);
		ImGui::SliderFloat("Track radius", &component.settings.TrackRadius, .01f, 5.f);
		if (!component.settings.ContinuousTrack) {
			ImGui::SliderFloat("Foot axis length", &component.settings.FootLength, 0.f, 10.f);
		}
		ImGui::SliderFloat("Track strength", &component.settings.TrackStrength, 0.f, 1.f);
	}
}
}
#endif
