#include "spineStateGraph.h"
#include "renderModule/spine/spineDrawable.h"
#include <cmath>
#include <serdepp/serde.hpp>
#include <stdexcept>

namespace IKIGAI::ECS {
SpineGraphDescriptor SpineStateGraph::compile(const nlohmann::json& document, RENDER::SPINE::SpineController* controller) {
	auto source = document;
	auto descriptor = serde::deserialize<SpineGraphDescriptor>(source);
	if (descriptor.Version != 1) {
		throw std::runtime_error("Unsupported Spine graph Version");
	}
	if (descriptor.SkeletonPath.empty() || descriptor.AtlasPath.empty()) {
		throw std::runtime_error("Spine graph requires SkeletonPath and AtlasPath");
	}
	if (descriptor.States.empty() || !descriptor.States.contains(descriptor.InitialState)) {
		throw std::runtime_error("Spine graph requires a valid InitialState");
	}
	for (const auto& [name, state] : descriptor.States) {
		if (name.empty() || state.Animation.empty()) {
			throw std::runtime_error("Spine graph state and animation names must be nonempty");
		}
		if (controller && !controller->hasAnimation(state.Animation)) {
			throw std::runtime_error("Spine animation is missing: " + state.Animation);
		}
		for (const auto& transition : state.Transitions) {
			if (!descriptor.States.contains(transition.Target)) {
				throw std::runtime_error("Spine transition from " + name + " has unknown target: " + transition.Target);
			}
			if (!transition.Parameter.empty() && !descriptor.Parameters.contains(transition.Parameter)) {
				throw std::runtime_error("Spine transition from " + name + " has unknown parameter: " + transition.Parameter);
			}
			if (!std::isfinite(transition.MixTime) || transition.MixTime < 0.f) {
				throw std::runtime_error("Spine transition from " + name + " has invalid MixTime");
			}
		}
	}
	return descriptor;
}

void SpineStateGraph::start(SpineGraphDescriptor descriptor, RENDER::SPINE::SpineController& controller) {
	const auto& initial = descriptor.States.at(descriptor.InitialState);
	if (!controller.setAnimation(initial.Animation, initial.Loop)) {
		throw std::runtime_error("Cannot play Spine animation: " + initial.Animation);
	}
	mParameters = descriptor.Parameters;
	mState = descriptor.InitialState;
	mDescriptor = std::move(descriptor);
}

void SpineStateGraph::update(float dt, RENDER::SPINE::SpineController& controller) {
	if (mState.empty()) {
		return;
	}
	const auto& current = mDescriptor.States.at(mState);
	for (const auto& transition : current.Transitions) {
		if (transition.Parameter.empty() || mParameters.at(transition.Parameter) == transition.Equals) {
			if (transition.Target != mState) {
				const auto& next = mDescriptor.States.at(transition.Target);
				controller.setMixForAnimations(current.Animation, next.Animation, transition.MixTime);
				if (controller.setAnimation(next.Animation, next.Loop)) {
					mState = transition.Target;
				}
			}
			break;
		}
	}
	controller.update(dt);
}

bool SpineStateGraph::setParameter(const std::string& name, bool value) {
	const auto found = mParameters.find(name);
	if (found == mParameters.end()) {
		return false;
	}
	found->second = value;
	return true;
}
}
