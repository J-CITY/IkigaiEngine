#pragma once
#include "component.h"
#include "reflectionModule/reflection_macros.h"
#include <memory>
#include <optional>
#include <string>
#include <tuple>
namespace IKIGAI::RENDER {
class TextureInterface;
class MaterialInterface;
class ModelInterface;
}
namespace IKIGAI::ECS {
struct DirectionalSpriteData;
enum class SpriteShading { Lit, Albedo, Normal, Diffuse, Occlusion, Roughness, Metallic };
struct DirectionalSpriteFrame {
	std::shared_ptr<RENDER::TextureInterface> texture;
	std::shared_ptr<RENDER::TextureInterface> normal;
	std::shared_ptr<RENDER::TextureInterface> orm;
	float left = 0;
	float top = 0;
	float width = 0;
	float height = 0;
	float u = 0;
	float v = 0;
	float du = 0;
	float dv = 0;
	std::shared_ptr<RENDER::TextureInterface> selfShadow = {};
};
struct DirectionalSpriteSample {
	const DirectionalSpriteFrame* first = nullptr;
	const DirectionalSpriteFrame* second = nullptr;
	float weight = 0.f;
};
IKI_CLASS(Groups = [Component])
class DirectionalSpriteComponent : public ComponentBase {
	IKI_GENERATED_BODY(DirectionalSpriteComponent)
public:
	IKI_CLASS(Name = DirectionalSpriteComponent::Descriptor)
	struct Descriptor : public ComponentBase::Descriptor {
		IKI_GENERATED_BODY(DirectionalSpriteComponent::Descriptor)
		IKI_PROPERTY(SEREALIZE(name = "DirectionalSpriteComponentType"))
		std::string Type;
		IKI_PROPERTY(SEREALIZE(name = "Manifest"))
		std::string Manifest = {};
		IKI_PROPERTY(SEREALIZE(name = "ShadowModel", default = std::string {}))
		std::string ShadowModel = {};
		IKI_PROPERTY(SEREALIZE(name = "PixelsPerUnit"))
		float PixelsPerUnit = 100.f;
		IKI_PROPERTY(SEREALIZE(name = "YawOffset"))
		float YawOffset = 0.f;
		IKI_PROPERTY(SEREALIZE(name = "BlendViews", default = false))
		bool BlendViews = false;
	};
	DirectionalSpriteComponent(UTILS::Ref<ECS::Object> obj);
	DirectionalSpriteComponent(UTILS::Ref<ECS::Object> obj, const Descriptor& descriptor);
	DirectionalSpriteComponent(UTILS::Ref<ECS::Object> obj, const ComponentBase::Descriptor& descriptor)
		: DirectionalSpriteComponent(obj, static_cast<const Descriptor&>(descriptor)) { }
	static std::tuple<> GetMembers() {
		return {};
	}
	[[nodiscard]] Descriptor getDescriptor() const;
	const std::shared_ptr<RENDER::ModelInterface>& getShadowModel() const {
		return shadowModel;
	}
	std::optional<size_t> findClip(const std::string& name) const;
	double duration(size_t clip) const;
	const std::shared_ptr<RENDER::MaterialInterface>& getShadowMaterial() const {
		return shadowMaterial;
	}
	float modelYaw(float heading) const;
	SpriteShading shading = SpriteShading::Lit;
	bool hasOrm() const;
	bool selfShadowEnabled = true;
	std::optional<float> roughnessOverride {};
	std::optional<float> metallicOverride {};
	float pixelsPerUnit() const {
		return mSettings.PixelsPerUnit;
	}
	const DirectionalSpriteFrame* sample(size_t clip, double time, float yawRadians, float elevationRadians) const;
	DirectionalSpriteSample sampleViews(size_t clip, double time, float yawRadians, float elevationRadians) const;
	bool blendViews() const {
		return mSettings.BlendViews;
	}
	void setBlendViews(bool enabled) {
		mSettings.BlendViews = enabled;
	}

private:
	std::shared_ptr<RENDER::ModelInterface> shadowModel = {};
	std::shared_ptr<RENDER::MaterialInterface> shadowMaterial = {};
	Descriptor mSettings;
	std::shared_ptr<const DirectionalSpriteData> mData;
};
template <> inline std::string GetType<DirectionalSpriteComponent>() {
	return "class IKIGAI::ECS::DirectionalSpriteComponent";
}
template <> inline std::string GetComponentName<DirectionalSpriteComponent>() {
	return "DirectionalSpriteComponent";
}
}
#include "generated/directionalSpriteComponent.generated.h"
