#pragma once
#include "forces.h"
#include <set>
#include <vector>
namespace IKIGAI::PHYSICS_COMMON {
enum class TriggerPhase { Enter, Stay, Exit };
struct TriggerEvent {
	Id a = 0;
	Id b = 0;
	TriggerPhase phase = TriggerPhase::Enter;
};
using TriggerPairs = std::set<std::pair<Id, Id>>;
// Only publish after a successful tick. Contacts can be rebuilt many times by joints.
struct TriggerState {
	TriggerPairs active {};
	TriggerPairs current {};
	TriggerPairs touched {};
	std::vector<TriggerEvent> events {};
};
template <class Emit> void publishTriggers(TriggerState& state, Emit emit) {
	for (auto [a, b] : state.touched) {
		if (!state.active.contains({ a, b })) {
			emit(a, b, TriggerPhase::Enter);
		}
		if (!state.current.contains({ a, b }) && !state.active.contains({ a, b })) {
			emit(a, b, TriggerPhase::Exit);
		}
	}
	for (auto [a, b] : state.active) {
		emit(a, b, state.current.contains({ a, b }) ? TriggerPhase::Stay : TriggerPhase::Exit);
	}
	state.active.swap(state.current);
	state.current.clear();
	state.touched.clear();
}
}
