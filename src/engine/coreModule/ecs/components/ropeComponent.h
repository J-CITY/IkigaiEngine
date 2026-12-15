#pragma once
#if USE_PHYSICS_3D
#include "component.h"
#include "physics3dLease.h"
#include "reflectionModule/reflection_macros.h"
namespace IKIGAI::ECS {
IKI_CLASS(Groups = [Component])
class RopeComponent : public ComponentBase {
	IKI_GENERATED_BODY(RopeComponent)
public:
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type {};
		MATH::Vector3f EndOffset = MATH::Vector3f(0, -2, 0);
		int Segments = 16;
		float Length = 2.f;
		float Radius = .025f;
		float ParticleMass = .05f;
		float Compliance = 0.f;
		float Damping = .5f;
		bool PinStart = true;
		bool PinEnd = false;
		bool SelfCollision = false;

		template <class C> static void serde(C& context, Descriptor& value) {
			serde::serde_struct(context, value)
				.field(&Descriptor::Type, "RopeComponentType")
				.field(&Descriptor::EndOffset, "EndOffset", serde::attribute::default_ { MATH::Vector3f(0, -2, 0) })
				.field(&Descriptor::Segments, "Segments", serde::attribute::default_ { 16 })
				.field(&Descriptor::Length, "Length", serde::attribute::default_ { 2.f })
				.field(&Descriptor::Radius, "Radius", serde::attribute::default_ { .025f })
				.field(&Descriptor::ParticleMass, "ParticleMass", serde::attribute::default_ { .05f })
				.field(&Descriptor::Compliance, "Compliance", serde::attribute::default_ { 0.f })
				.field(&Descriptor::Damping, "Damping", serde::attribute::default_ { .5f })
				.field(&Descriptor::PinStart, "PinStart", serde::attribute::default_ { true })
				.field(&Descriptor::PinEnd, "PinEnd", serde::attribute::default_ { false })
				.field(&Descriptor::SelfCollision, "SelfCollision", serde::attribute::default_ { false });
		}
	};
	explicit RopeComponent(UTILS::Ref<Object> object);
	RopeComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	Descriptor getDescriptor() const {
		return settings;
	}
	Descriptor settings {};
	std::shared_ptr<Physics3DLease> runtime {};
	std::uint64_t simulationId() const {
		return runtime ? runtime->id : 0;
	}
	void onDisable() override {
		runtime.reset();
	}
	void onDestroy() override {
		runtime.reset();
	}
	MATH::Vector3f getEndOffset() const {
		return settings.EndOffset;
	}
	void setEndOffset(MATH::Vector3f value) {
		settings.EndOffset = value;
	}
	IKI_PROPERTY(Name = EndOffset, Type = MATH::Vector3f, Getter = getEndOffset, Setter = setEndOffset, Flags = [USE_IN_EDITOR_COMPONENT_INSPECTOR],
		EditWidget = DRAG_FLOAT_3)
	int getSegments() const {
		return settings.Segments;
	}
	void setSegments(int value) {
		settings.Segments = value;
	}
	IKI_PROPERTY(
		Name = Segments, Type = int, Getter = getSegments, Setter = setSegments, Flags = [USE_IN_EDITOR_COMPONENT_INSPECTOR], EditWidget = DRAG_INT)
	float getLength() const {
		return settings.Length;
	}
	void setLength(float value) {
		settings.Length = value;
	}
	IKI_PROPERTY(
		Name = Length, Type = float, Getter = getLength, Setter = setLength, Flags = [USE_IN_EDITOR_COMPONENT_INSPECTOR], EditWidget = DRAG_FLOAT)
	float getRadius() const {
		return settings.Radius;
	}
	void setRadius(float value) {
		settings.Radius = value;
	}
	IKI_PROPERTY(
		Name = Radius, Type = float, Getter = getRadius, Setter = setRadius, Flags = [USE_IN_EDITOR_COMPONENT_INSPECTOR], EditWidget = DRAG_FLOAT)
	float getParticleMass() const {
		return settings.ParticleMass;
	}
	void setParticleMass(float value) {
		settings.ParticleMass = value;
	}
	IKI_PROPERTY(Name = ParticleMass, Type = float, Getter = getParticleMass, Setter = setParticleMass, Flags = [USE_IN_EDITOR_COMPONENT_INSPECTOR],
		EditWidget = DRAG_FLOAT)
	float getCompliance() const {
		return settings.Compliance;
	}
	void setCompliance(float value) {
		settings.Compliance = value;
	}
	IKI_PROPERTY(Name = Compliance, Type = float, Getter = getCompliance, Setter = setCompliance, Flags = [USE_IN_EDITOR_COMPONENT_INSPECTOR],
		EditWidget = DRAG_FLOAT)
	float getDamping() const {
		return settings.Damping;
	}
	void setDamping(float value) {
		settings.Damping = value;
	}
	IKI_PROPERTY(
		Name = Damping, Type = float, Getter = getDamping, Setter = setDamping, Flags = [USE_IN_EDITOR_COMPONENT_INSPECTOR], EditWidget = DRAG_FLOAT)
	bool getPinStart() const {
		return settings.PinStart;
	}
	void setPinStart(bool value) {
		settings.PinStart = value;
	}
	IKI_PROPERTY(
		Name = PinStart, Type = bool, Getter = getPinStart, Setter = setPinStart, Flags = [USE_IN_EDITOR_COMPONENT_INSPECTOR], EditWidget = BOOL)
	bool getPinEnd() const {
		return settings.PinEnd;
	}
	void setPinEnd(bool value) {
		settings.PinEnd = value;
	}
	IKI_PROPERTY(Name = PinEnd, Type = bool, Getter = getPinEnd, Setter = setPinEnd, Flags = [USE_IN_EDITOR_COMPONENT_INSPECTOR], EditWidget = BOOL)
	bool getSelfCollision() const {
		return settings.SelfCollision;
	}
	void setSelfCollision(bool value) {
		settings.SelfCollision = value;
	}
	IKI_PROPERTY(Name = SelfCollision, Type = bool, Getter = getSelfCollision, Setter = setSelfCollision, Flags = [USE_IN_EDITOR_COMPONENT_INSPECTOR],
		EditWidget = BOOL)

	static auto GetMembers() {
		return std::tuple {};
	}
};
template <> inline std::string GetType<RopeComponent>() {
	return "class IKIGAI::ECS::RopeComponent";
}
template <> inline std::string GetComponentName<RopeComponent>() {
	return "RopeComponent";
}
}
#include "generated/ropeComponent.generated.h"
#endif
