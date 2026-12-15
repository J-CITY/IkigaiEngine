#pragma once
#include "component.h"
#include "materialRenderer.h"
#include "modelRenderer.h"
#include "reflectionModule/reflection_macros.h"

namespace IKIGAI::ECS {
class Object;
}

namespace IKIGAI::ECS {
IKI_CLASS(Groups = [Component])
class BatchComponent : public ComponentBase {
	IKI_GENERATED_BODY(BatchComponent)
public:
	IKI_CLASS(Name = BatchComponent::Descriptor)
	struct Descriptor : public ComponentBase::Descriptor {
		IKI_GENERATED_BODY(BatchComponent::Descriptor)
		IKI_PROPERTY(SEREALIZE(name = "BatchComponentType"))
		std::string Type {};
		IKI_PROPERTY(SEREALIZE(name = "IncludeChildren", default = false))
		bool IncludeChildren = false;
		IKI_PROPERTY(SEREALIZE(name = "HlodDistance", default = 0.0f))
		float HlodDistance = 0.f;
		IKI_PROPERTY(SEREALIZE(name = "ProxyModel", default = std::string {}))
		std::string ProxyModel {};
		IKI_PROPERTY(SEREALIZE(name = "OverrideMaterial", default = std::string {}))
		std::string OverrideMaterial {};
	};
	struct Part {
		std::shared_ptr<RENDER::MeshInterface> mesh {};
		std::shared_ptr<RENDER::MaterialInterface> material {};
	};
	struct Selection {
		std::vector<ECS::Entity> members {};
		std::vector<Part> parts {};
		bool cull = true;
	};
	inline static std::vector<unsigned> ids;
	BatchComponent(UTILS::Ref<ECS::Object> obj);
	BatchComponent(UTILS::Ref<ECS::Object> obj, const Descriptor& descriptor);
	BatchComponent(UTILS::Ref<ECS::Object> obj, const ComponentBase::Descriptor& descriptor)
		: BatchComponent(obj, static_cast<const Descriptor&>(descriptor)) { }

	[[nodiscard]] Descriptor getDescriptor() const;
	// Select on the render thread. Source components stay intact for editing, picking and saving.
	[[nodiscard]] const Selection* select(float distance);
	void invalidate();
#ifdef OPENGL_BACKEND
	void init();
	void CreateAtlases(const MaterialRenderer& material);
	void createBuffers(ModelRenderer& model, MaterialRenderer& material);
#endif
public:
	static auto GetMembers() {
		return std::tuple {};
	}

private:
	struct Source {
		Part part {};
		MATH::Matrix4f relative {};
	};
	bool gather(Object& owner, const MATH::Matrix4f& relative);
	bool bake();
	Descriptor mSettings {};
	std::shared_ptr<RENDER::ModelInterface> mProxy {};
	std::shared_ptr<RENDER::MaterialInterface> mOverride {};
	std::vector<Source> mSources {};
	std::vector<Source> mCachedSources {};
	Selection mSelection {};
};

template <> inline std::string ECS::GetType<BatchComponent>() {
	return "class IKIGAI::ECS::BatchComponent";
}
template <> inline std::string IKIGAI::ECS::GetComponentName<BatchComponent>() {
	return "BatchComponent";
}
}

#include "generated/batchComponent.generated.h"
