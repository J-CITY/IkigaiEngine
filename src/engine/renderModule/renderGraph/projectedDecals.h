#pragma once
#include <serdepp/attribute/default.hpp>
#include <serdepp/serializer.hpp>
#include <string>

namespace IKIGAI::RENDER {
struct ProjectedDecalSettings {
	bool Enabled = false;
	std::string AlbedoAtlas = {};
	std::string NormalAtlas = {};
	template <class C> static void serde(C& context, ProjectedDecalSettings& value) {
		using namespace serde::attribute;
		using Self = ProjectedDecalSettings;
		serde::serde_struct(context, value)
			.field(&Self::Enabled, "Enabled", default_ { false })
			.field(&Self::AlbedoAtlas, "AlbedoAtlas", default_ { std::string {} })
			.field(&Self::NormalAtlas, "NormalAtlas", default_ { std::string {} });
	}
};
}
