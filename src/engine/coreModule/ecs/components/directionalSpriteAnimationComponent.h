#pragma once
#include "component.h"
#include "reflectionModule/reflection_macros.h"
#include <memory>
#include <optional>
#include <string>
#include <tuple>
namespace IKIGAI::RENDER {
class TextureInterface;
}
namespace IKIGAI::ECS {
class DirectionalSpriteComponent;
IKI_CLASS(Groups = [Component])
class DirectionalSpriteAnimationComponent : public ComponentBase {
	IKI_GENERATED_BODY(DirectionalSpriteAnimationComponent)
public:
	IKI_CLASS(Name = DirectionalSpriteAnimationComponent::Descriptor)
	struct Descriptor : public ComponentBase::Descriptor {
		IKI_GENERATED_BODY(DirectionalSpriteAnimationComponent::Descriptor)
		IKI_PROPERTY(SEREALIZE(name = "DirectionalSpriteAnimationComponentType"))
		std::string Type;
		IKI_PROPERTY(SEREALIZE(name = "Clip"))
		std::string Clip = {};
		IKI_PROPERTY(SEREALIZE(name = "Speed"))
		float Speed = 1.f;
	};
	DirectionalSpriteAnimationComponent(UTILS::Ref<ECS::Object> obj);
	DirectionalSpriteAnimationComponent(UTILS::Ref<ECS::Object> obj, const Descriptor& descriptor);
	DirectionalSpriteAnimationComponent(UTILS::Ref<ECS::Object> obj, const ComponentBase::Descriptor& descriptor)
		: DirectionalSpriteAnimationComponent(obj, static_cast<const Descriptor&>(descriptor)) { }
	static std::tuple<> GetMembers() {
		return {};
	}
	[[nodiscard]] Descriptor getDescriptor() const;
	IKI_FUNCTION(ScriptName = DirectionalSpritePlay, ScriptArgs = [clip])
	bool play(const std::string& clip);
	void advance(double seconds);
	size_t clipIndex() const {
		return mClip;
	}
	double time() const {
		return mTime;
	}

private:
	Descriptor mSettings;
	size_t mClip = 0;
	double mTime = 0;
	bool mInitialized = false;
};
template <> inline std::string GetType<DirectionalSpriteAnimationComponent>() {
	return "class IKIGAI::ECS::DirectionalSpriteAnimationComponent";
}
template <> inline std::string GetComponentName<DirectionalSpriteAnimationComponent>() {
	return "DirectionalSpriteAnimationComponent";
}
}
#include "generated/directionalSpriteAnimationComponent.generated.h"
