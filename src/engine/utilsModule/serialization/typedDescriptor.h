#pragma once
#include "utilsModule/serialization/jsonAdapters.h"
#include <nlohmann/json.hpp>
#include <serdepp/serde.hpp>
#include <stdexcept>
namespace IKIGAI::DATA {
void validateDescriptorShape(const nlohmann::json&, const nlohmann::json&, const std::string& path = {});
// JSON is confined to the authoring boundary. Registered extensions use this
// same typed boundary; their compiled callbacks never interpret JSON.
template <class T> T readDescriptor(const nlohmann::json& document) {
	if (!document.is_object()) {
		throw std::runtime_error("Expected descriptor object");
	}
	// Probing a variant can insert missing fields (e.g. W when trying Vector4 before Vector3).
	// Keep the authored document intact for validation.
	auto result = serde::deserialize<T>(nlohmann::json(document));
	auto shape = serde::serialize<nlohmann::json>(result);
	validateDescriptorShape(document, shape);
	return result;
}
}
