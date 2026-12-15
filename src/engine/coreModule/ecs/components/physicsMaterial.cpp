#include "physicsMaterial.h"
#if USE_PHYSICS_2D || USE_PHYSICS_3D
#include "resourceModule/jsonLoader.h"
#include <cmath>
#include <stdexcept>
namespace IKIGAI::ECS {
namespace {
	struct MaterialDescriptor {
		float Friction = -1;
		float Restitution = -1;
		template <class Context> static void serde(Context& context, MaterialDescriptor& value) {
			serde::serde_struct(context, value)
				.field(&MaterialDescriptor::Friction, "Friction")
				.field(&MaterialDescriptor::Restitution, "Restitution");
		}
	};
}
PhysicsMaterial PhysicsMaterialBinding::resolve(const std::string& path, float friction, float restitution) {
	if (path.empty()) {
		mPath.clear();
		return { friction, restitution };
	}
	if (mPath != path) {
		auto result = UTILS::FromJson<MaterialDescriptor>(path);
		if (result.isErr()) {
			throw std::invalid_argument("Physics material " + path + ": " + result.unwrapErr().text);
		}
		const auto& material = result.unwrap();
		if (!std::isfinite(material.Friction) || material.Friction < 0 || !std::isfinite(material.Restitution) || material.Restitution < 0
			|| material.Restitution > 1) {
			throw std::invalid_argument("Invalid physics material " + path);
		}
		mMaterial = { material.Friction, material.Restitution };
		mPath = path;
	}
	return mMaterial;
}
}
#endif
