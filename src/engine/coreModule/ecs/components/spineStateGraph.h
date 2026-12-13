#pragma once
#include "utilsModule/serialization/jsonAdapters.h"
#include <map>
#include <nlohmann/json.hpp>
#include <serdepp/serde.hpp>
#include <string>
#include <vector>

namespace IKIGAI::RENDER::SPINE {
class SpineController;
}

namespace IKIGAI::ECS {
struct SpineGraphTransitionDescriptor {
	std::string Target;
	std::string Parameter;
	bool Equals = true;
	float MixTime = 0.15f;
	template <class Context> static auto serde(Context& context, SpineGraphTransitionDescriptor& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&SpineGraphTransitionDescriptor::Target, "Target")
			.field(&SpineGraphTransitionDescriptor::Parameter, "Parameter", default_ { std::string {} })
			.field(&SpineGraphTransitionDescriptor::Equals, "Equals", default_ { true })
			.field(&SpineGraphTransitionDescriptor::MixTime, "MixTime", default_ { 0.15f });
	}
};

struct SpineGraphStateDescriptor {
	std::string Animation;
	bool Loop = true;
	std::vector<SpineGraphTransitionDescriptor> Transitions;
	template <class Context> static auto serde(Context& context, SpineGraphStateDescriptor& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&SpineGraphStateDescriptor::Animation, "Animation")
			.field(&SpineGraphStateDescriptor::Loop, "Loop", default_ { true })
			.field(&SpineGraphStateDescriptor::Transitions, "Transitions", default_ { std::vector<SpineGraphTransitionDescriptor> {} });
	}
};

struct SpineGraphDescriptor {
	int Version = 1;
	std::string SkeletonPath;
	std::string AtlasPath;
	std::string InitialState;
	std::map<std::string, bool> Parameters;
	std::map<std::string, SpineGraphStateDescriptor> States;
	template <class Context> static auto serde(Context& context, SpineGraphDescriptor& value) {
		using namespace serde::attribute;
		serde::serde_struct(context, value)
			.field(&SpineGraphDescriptor::Version, "Version")
			.field(&SpineGraphDescriptor::SkeletonPath, "SkeletonPath")
			.field(&SpineGraphDescriptor::AtlasPath, "AtlasPath")
			.field(&SpineGraphDescriptor::InitialState, "InitialState")
			.field(&SpineGraphDescriptor::Parameters, "Parameters", default_ { std::map<std::string, bool> {} })
			.field(&SpineGraphDescriptor::States, "States");
	}
};

class SpineStateGraph {
public:
	static SpineGraphDescriptor compile(const nlohmann::json& document, RENDER::SPINE::SpineController* controller = nullptr);
	void start(SpineGraphDescriptor descriptor, RENDER::SPINE::SpineController& controller);
	void update(float dt, RENDER::SPINE::SpineController& controller);
	bool setParameter(const std::string& name, bool value);
	const std::string& state() const {
		return mState;
	}
	const std::map<std::string, bool>& parameters() const {
		return mParameters;
	}
	const SpineGraphDescriptor& descriptor() const {
		return mDescriptor;
	}

private:
	SpineGraphDescriptor mDescriptor;
	std::map<std::string, bool> mParameters;
	std::string mState;
};
}
