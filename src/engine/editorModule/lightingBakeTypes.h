#pragma once
#ifdef USE_EDITOR
#include "mathModule/math.h"
#include "utilsModule/serialization/jsonAdapters.h"
#include <serdepp/serializer.hpp>
#include <string>
#include <vector>

namespace IKIGAI::EDITOR {
struct LightingBakeJob {
	std::string Name {};
	std::vector<int> Objects {};
	bool Grid = true;
	MATH::Vector3f Origin { -2.f, 0.f, -2.f };
	MATH::Vector3f Spacing { 1.f, 1.f, 1.f };
	MATH::Vector3i Count { 5, 4, 5 };
	bool Lightmaps = false;
	bool Unwrap = false;
	int Size = 1024;
	int Margin = 4;
	int Samples = 32;
	std::vector<int> Reflections {};
	std::vector<std::string> Images {};
	int Height = 64;
	int FilterSamples = 128;
	float Exposure = 0.f;
	template <class C> static void serde(C& context, LightingBakeJob& job) {
		using Self = LightingBakeJob;
		serde::serde_struct(context, job)
			.field(&Self::Name, "Name")
			.field(&Self::Objects, "Objects")
			.field(&Self::Grid, "Grid")
			.field(&Self::Origin, "Origin")
			.field(&Self::Spacing, "Spacing")
			.field(&Self::Count, "Count")
			.field(&Self::Lightmaps, "Lightmaps")
			.field(&Self::Unwrap, "Unwrap")
			.field(&Self::Size, "Size")
			.field(&Self::Margin, "Margin")
			.field(&Self::Samples, "Samples")
			.field(&Self::Reflections, "Reflections")
			.field(&Self::Images, "Images")
			.field(&Self::Height, "Height")
			.field(&Self::FilterSamples, "FilterSamples")
			.field(&Self::Exposure, "Exposure");
	}
};

struct LightingBakeLightmap {
	int Id = 0;
	MATH::Vector4f ScaleOffset {};
	std::string Model {};
	template <class C> static void serde(C& context, LightingBakeLightmap& map) {
		using Self = LightingBakeLightmap;
		serde::serde_struct(context, map).field(&Self::Id, "Id").field(&Self::ScaleOffset, "ScaleOffset").field(&Self::Model, "Model");
	}
};

struct LightingBakeAtlas {
	int Id = 0;
	std::string Atlas {};
	int Clipped = 0;
	template <class C> static void serde(C& context, LightingBakeAtlas& atlas) {
		using Self = LightingBakeAtlas;
		serde::serde_struct(context, atlas).field(&Self::Id, "Id").field(&Self::Atlas, "Atlas").field(&Self::Clipped, "Clipped");
	}
};

struct LightingBakeResult {
	std::vector<LightingBakeLightmap> Lightmaps {};
	std::vector<LightingBakeAtlas> Reflections {};
	template <class C> static void serde(C& context, LightingBakeResult& result) {
		using Self = LightingBakeResult;
		serde::serde_struct(context, result).field(&Self::Lightmaps, "Lightmaps").field(&Self::Reflections, "Reflections");
	}
};
}
#endif
