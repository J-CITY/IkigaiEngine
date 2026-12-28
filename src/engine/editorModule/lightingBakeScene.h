#pragma once
#ifdef USE_EDITOR

#include "mathModule/math.h"
#include "utilsModule/serialization/jsonAdapters.h"
#include <filesystem>
#include <serdepp/serializer.hpp>
#include <string>
#include <vector>

namespace IKIGAI::SCENE_SYSTEM {
class Scene;
}

namespace IKIGAI::EDITOR {
struct LightingBakeMesh {
	std::string File {};
	int Slot = 0;
	std::string Material {};
	MATH::Vector3f Albedo { 1.f, 1.f, 1.f };
	MATH::Vector3f Emission {};
	bool HasUv2 = false;
	unsigned Vertices = 0;
	unsigned Indices = 0;
	std::string Fingerprint {};
	std::string Texture {};
	MATH::Vector2f Tiling { 1.f, 1.f };
	MATH::Vector2f Offset {};

	template <class C> static void serde(C& context, LightingBakeMesh& value) {
		using Self = LightingBakeMesh;
		serde::serde_struct(context, value)
			.field(&Self::File, "File")
			.field(&Self::Slot, "Slot")
			.field(&Self::Material, "Material")
			.field(&Self::Albedo, "Albedo")
			.field(&Self::Emission, "Emission")
			.field(&Self::HasUv2, "HasUv2")
			.field(&Self::Vertices, "Vertices")
			.field(&Self::Indices, "Indices")
			.field(&Self::Fingerprint, "Fingerprint")
			.field(&Self::Texture, "Texture")
			.field(&Self::Tiling, "Tiling")
			.field(&Self::Offset, "Offset");
	}
};

struct LightingBakeObject {
	int Id = 0;
	std::string Name {};
	std::string Model {};
	std::string Excluded {};
	std::string LightmapExcluded {};
	MATH::Vector3f Position {};
	MATH::Vector3f Min {};
	MATH::Vector3f Max {};
	MATH::Vector4f Rotation { 0.f, 0.f, 0.f, 1.f };
	MATH::Vector3f Scale { 1.f, 1.f, 1.f };
	std::vector<LightingBakeMesh> Meshes {};

	template <class C> static void serde(C& context, LightingBakeObject& value) {
		using Self = LightingBakeObject;
		serde::serde_struct(context, value)
			.field(&Self::Id, "Id")
			.field(&Self::Name, "Name")
			.field(&Self::Model, "Model")
			.field(&Self::Excluded, "Excluded")
			.field(&Self::LightmapExcluded, "LightmapExcluded")
			.field(&Self::Position, "Position")
			.field(&Self::Min, "Min")
			.field(&Self::Max, "Max")
			.field(&Self::Rotation, "Rotation")
			.field(&Self::Scale, "Scale")
			.field(&Self::Meshes, "Meshes");
	}
};

struct LightingBakeLight {
	int Id = 0;
	std::string Name {};
	std::string Type {};
	MATH::Vector3f Position {};
	MATH::Vector3f Direction {};
	MATH::Vector3f Color {};
	float Intensity = 0.f;
	float Angle = 0.f;
	float Width = 0.f;
	float Height = 0.f;
	MATH::Vector3f Right {};

	template <class C> static void serde(C& context, LightingBakeLight& value) {
		using Self = LightingBakeLight;
		serde::serde_struct(context, value)
			.field(&Self::Id, "Id")
			.field(&Self::Name, "Name")
			.field(&Self::Type, "Type")
			.field(&Self::Position, "Position")
			.field(&Self::Direction, "Direction")
			.field(&Self::Color, "Color")
			.field(&Self::Intensity, "Intensity")
			.field(&Self::Angle, "Angle")
			.field(&Self::Width, "Width")
			.field(&Self::Height, "Height")
			.field(&Self::Right, "Right");
	}
};

struct LightingBakeReflection {
	int Id = 0;
	std::string Name {};
	MATH::Vector3f Position {};
	MATH::Vector3f HalfExtent {};
	bool Sphere = false;
	float BlendDistance = 0.f;
	float Intensity = 0.f;
	int Priority = 0;
	std::string Atlas {};

	template <class C> static void serde(C& context, LightingBakeReflection& value) {
		using Self = LightingBakeReflection;
		serde::serde_struct(context, value)
			.field(&Self::Id, "Id")
			.field(&Self::Name, "Name")
			.field(&Self::Position, "Position")
			.field(&Self::HalfExtent, "HalfExtent")
			.field(&Self::Sphere, "Sphere")
			.field(&Self::BlendDistance, "BlendDistance")
			.field(&Self::Intensity, "Intensity")
			.field(&Self::Priority, "Priority")
			.field(&Self::Atlas, "Atlas");
	}
};

struct LightingBakeScene {
	std::vector<LightingBakeObject> Objects {};
	std::vector<LightingBakeLight> Lights {};
	std::vector<LightingBakeReflection> Reflections {};
	MATH::Vector3f Ambient {};
	MATH::Vector3f World {};
	std::string Environment {};

	template <class C> static void serde(C& context, LightingBakeScene& value) {
		using Self = LightingBakeScene;
		serde::serde_struct(context, value)
			.field(&Self::Objects, "Objects")
			.field(&Self::Lights, "Lights")
			.field(&Self::Reflections, "Reflections")
			.field(&Self::Ambient, "Ambient")
			.field(&Self::World, "World")
			.field(&Self::Environment, "Environment");
	}
};

// The caller owns the job directory. An empty path captures the same metadata without writing files.
LightingBakeScene CaptureLightingBakeScene(SCENE_SYSTEM::Scene& scene, const std::filesystem::path& directory = {});
}
#endif
