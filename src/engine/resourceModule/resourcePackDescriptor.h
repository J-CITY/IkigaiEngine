#pragma once
#include <map>
#include <serdepp/attribute/default.hpp>
#include <serdepp/serde.hpp>
#include <string>
#include <vector>
namespace IKIGAI::RESOURCES {
struct ResourcePackItem {
	std::string path {};
	std::string method = "resource";
	std::string atlas {};

	template <class Context> constexpr static auto serde(Context& context, ResourcePackItem& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&ResourcePackItem::path, "path")
			.field(&ResourcePackItem::method, "method", default_ { "resource" })
			.field(&ResourcePackItem::atlas, "atlas", default_ { "" });
	}
};

struct ResourcePackDef {
	std::vector<std::string> packs {};
	std::map<std::string, std::vector<ResourcePackItem>> resources {};

	template <class Context> constexpr static auto serde(Context& context, ResourcePackDef& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&ResourcePackDef::packs, "packs", default_ { std::vector<std::string>() })
			.field(&ResourcePackDef::resources, "resources", default_ { std::map<std::string, std::vector<ResourcePackItem>>() });
	}
};
}
