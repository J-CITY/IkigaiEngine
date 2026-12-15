#pragma once
#include "component.h"
#include "mathModule/math.h"
#include <deque>
#include <memory>
#include <vector>

namespace IKIGAI::RESOURCES {
struct ParticleAsset;
}
namespace IKIGAI::ECS {
class TrailComponent final : public ComponentBase {
public:
	struct Key {
		float Time = 0.f;
		float Width = 1.f;
		MATH::Vector4f Color = { 1, 1, 1, 1 };
		template <class C> static void serde(C& context, Key& key) {
			using namespace serde::attribute;
			serde::serde_struct(context, key)
				.field(&Key::Time, "Time")
				.field(&Key::Width, "Width", default_ { 1.f })
				.field(&Key::Color, "Color", default_ { MATH::Vector4f { 1, 1, 1, 1 } });
		}
	};
	struct Descriptor : ComponentBase::Descriptor {
		std::string Type = "TrailComponent";
		bool Enabled = false;
		float Lifetime = 1.f;
		float MinDistance = .05f;
		float BreakDistance = 5.f;
		unsigned MaxPoints = 256;
		float Width = .1f;
		float TileLength = 0.f;
		bool WorldUp = false;
		bool Additive = false;
		bool DepthTest = true;
		std::string Texture = {};
		std::vector<Key> Profile = {};
		template <class C> static void serde(C& context, Descriptor& d) {
			using namespace serde::attribute;
			serde::serde_struct(context, d)
				.field(&Descriptor::Type, "TrailComponentType")
				.field(&Descriptor::Enabled, "Enabled", default_ { false })
				.field(&Descriptor::Lifetime, "Lifetime", default_ { 1.f })
				.field(&Descriptor::MinDistance, "MinDistance", default_ { .05f })
				.field(&Descriptor::BreakDistance, "BreakDistance", default_ { 5.f })
				.field(&Descriptor::MaxPoints, "MaxPoints", default_ { 256u })
				.field(&Descriptor::Width, "Width", default_ { .1f })
				.field(&Descriptor::TileLength, "TileLength", default_ { 0.f })
				.field(&Descriptor::WorldUp, "WorldUp", default_ { false })
				.field(&Descriptor::Additive, "Additive", default_ { false })
				.field(&Descriptor::DepthTest, "DepthTest", default_ { true })
				.field(&Descriptor::Texture, "Texture", default_ { std::string {} })
				.field(&Descriptor::Profile, "Profile", default_ { std::vector<Key> {} });
		}
	};
	struct Sample {
		MATH::Vector3f position = {};
		double timestamp = 0;
	};
	explicit TrailComponent(UTILS::Ref<Object> object);
	TrailComponent(UTILS::Ref<Object> object, const ComponentBase::Descriptor& descriptor);
	Descriptor getDescriptor() const;
	bool isEnabled() const;
	void setEnabled(bool enabled);
	float width() const;
	void setWidth(float width);
	void onDisable() override;
	void clear();
	const std::deque<Sample>& history() const;
	const Descriptor& settings() const;
	Key evaluate(const Sample& sample) const;
	const RESOURCES::ParticleAsset& renderAsset();
	static auto GetMembers() {
		return std::tuple { UTILS::MakeMemberInfo("Enabled", &TrailComponent::isEnabled, &TrailComponent::setEnabled,
								UTILS::Meta_t {
								{ UTILS::MetaParam::FLAGS, UTILS::MetaInfo::USE_IN_EDITOR_COMPONENT_INSPECTOR },
								{ UTILS::MetaParam::EDIT_WIDGET, UTILS::WidgetType::BOOL },
								}),
			UTILS::MakeMemberInfo("Width", &TrailComponent::width, &TrailComponent::setWidth,
				UTILS::Meta_t {
				{ UTILS::MetaParam::FLAGS, UTILS::MetaInfo::USE_IN_EDITOR_COMPONENT_INSPECTOR },
				{ UTILS::MetaParam::EDIT_WIDGET, UTILS::WidgetType::DRAG_FLOAT },
				{ UTILS::MetaParam::EDIT_RANGE, MATH::Vector2f { .001f, 100.f } },
				{ UTILS::MetaParam::EDIT_STEP, .01f },
				}) };
	}

private:
	friend class TrailSystem;
	Descriptor mDescriptor = {};
	std::deque<Sample> mSamples = {};
	double mClock = 0;
	bool mProvisionalHead = false;
	std::shared_ptr<RESOURCES::ParticleAsset> mAsset = {};
};
template <> inline std::string GetType<TrailComponent>() {
	return "class IKIGAI::ECS::TrailComponent";
}
template <> inline std::string GetComponentName<TrailComponent>() {
	return "TrailComponent";
}
}
