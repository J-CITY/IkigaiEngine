#pragma once
#include "surfaceModule/surfaceSettings.h"
#include <serdepp/serde.hpp>
#include <string>
#include <vector>

namespace IKIGAI::SCENE_SYSTEM {
struct StreamingCell {
	int X = 0;
	int Z = 0;
	std::string Prefab = {};

	template <class Context> static constexpr void serde(Context& context, StreamingCell& value) {
		serde::serde_struct(context, value).field(&StreamingCell::X, "X").field(&StreamingCell::Z, "Z").field(&StreamingCell::Prefab, "Prefab");
	}
};

struct StreamingTerrain {
	bool Enabled = false;
	SURFACE::NoiseSettings Noise = {};
	std::string Material = {};
	unsigned Resolution = 32;
	float TextureScale = .1f;

	template <class Context> static constexpr void serde(Context& context, StreamingTerrain& value) {
		using serde::attribute::default_;
		serde::serde_struct(context, value)
			.field(&StreamingTerrain::Enabled, "Enabled", default_ { false })
			.field(&StreamingTerrain::Noise, "Noise", default_ { SURFACE::NoiseSettings {} })
			.field(&StreamingTerrain::Material, "Material", default_ { std::string {} })
			.field(&StreamingTerrain::Resolution, "Resolution", default_ { 32u })
			.field(&StreamingTerrain::TextureScale, "TextureScale", default_ { .1f });
	}
};

struct StreamingGrid {
	float CellSize = 256.f;
	int OriginX = 0;
	int OriginZ = 0;
	int LoadRadius = 1;
	int UnloadRadius = 2;
	int SourceId = 0;
	int ActivationBatch = 32;
	float ActivationBudgetMs = 2.f;
	bool KeepState = false;
	std::vector<StreamingCell> Cells = {};
	int UnloadBatch = 0;
	bool Profile = false;
	StreamingTerrain Terrain = {};
	std::vector<int> AdditionalSourceIds = {};

	template <class Context> static constexpr void serde(Context& context, StreamingGrid& value) {
		using serde::attribute::default_;
		serde::serde_struct(context, value)
			.field(&StreamingGrid::CellSize, "CellSize", default_ { 256.f })
			.field(&StreamingGrid::OriginX, "OriginX", default_ { 0 })
			.field(&StreamingGrid::OriginZ, "OriginZ", default_ { 0 })
			.field(&StreamingGrid::LoadRadius, "LoadRadius", default_ { 1 })
			.field(&StreamingGrid::UnloadRadius, "UnloadRadius", default_ { 2 })
			.field(&StreamingGrid::SourceId, "SourceId", default_ { 0 })
			.field(&StreamingGrid::ActivationBatch, "ActivationBatch", default_ { 32 })
			.field(&StreamingGrid::ActivationBudgetMs, "ActivationBudgetMs", default_ { 2.f })
			.field(&StreamingGrid::KeepState, "KeepState", default_ { false })
			.field(&StreamingGrid::Cells, "Cells", default_ { std::vector<StreamingCell> {} })
			.field(&StreamingGrid::UnloadBatch, "UnloadBatch", default_ { 0 })
			.field(&StreamingGrid::Profile, "Profile", default_ { false })
			.field(&StreamingGrid::Terrain, "Terrain", default_ { StreamingTerrain {} })
			.field(&StreamingGrid::AdditionalSourceIds, "AdditionalSourceIds", default_ { std::vector<int> {} });
	}
};
}
