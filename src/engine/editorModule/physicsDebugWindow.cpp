#include "physicsDebugWindow.h"

#ifdef USE_EDITOR
#include "cheatModule/cheatRender.h"
#include "sceneModule/scene.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <imgui.h>

#if USE_PHYSICS_2D
#include "physics2dModule/physics2d.h"
#endif
#if USE_PHYSICS_3D
#include "coreModule/ecs/componentReference.inl"
#include "coreModule/ecs/components/arenaCombatComponent.h"
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/characterCameraComponent.h"
#include "coreModule/ecs/components/characterMotorComponent.h"
#include "coreModule/ecs/components/climbingComponent.h"
#include "coreModule/ecs/components/ragdollComponent.h"
#include "coreModule/ecs/components/skeletalAnimationComponent.h"
#include "coreModule/ecs/components/skeletalComponent.h"
#include "coreModule/ecs/components/skeletalDynamicsComponent.h"
#include "coreModule/ecs/components/skeletalStateGraphComponent.h"
#include "coreModule/ecs/components/traversalComponent.h"
#include "physicsModule/physicWorld.h"
#include "skeletalModule/characterAnimation.h"
#include "skeletalModule/motionMatchingPlayer.h"
#endif

namespace IKIGAI::EDITOR {
namespace {
#if USE_PHYSICS_3D
	void poseSearch(const SKELETON::MOTION::Player& player) {
		using namespace SKELETON::MOTION;
		if (!ImGui::TreeNode("Pose search | Top 3")) {
			return;
		}
		auto& decision = player.decision();
		ImGui::Text("%zu clips   %zu rows scored   %zu pruned", player.clipCount(), decision.tested, decision.pruned);
		ImGui::Text("%zu outside speed range   %s", decision.skippedClips, decision.switched ? "Changed" : "Continuing");
		static float view = 36.f;
		ImGui::SliderFloat("View angle", &view, -180.f, 180.f, "%.0f deg");
		const float angle = view * MATH::PI / 180.f;
		constexpr ImU32 colors[] = { IM_COL32(68, 206, 188, 255), IM_COL32(255, 180, 71, 255), IM_COL32(146, 157, 254, 255) };
		ImGui::TextColored({ .27f, .81f, .74f, 1 }, "Pose");
		ImGui::SameLine();
		ImGui::TextColored({ 1, .7f, .28f, 1 }, "Velocity");
		ImGui::SameLine();
		ImGui::TextColored({ .57f, .62f, 1, 1 }, "Trajectory");
		float scale = .00001f;
		for (auto& entry : decision.best) {
			auto& p = entry.contributions;
			scale = std::max(scale, p.feet + p.velocity + p.trajectory);
		}
		unsigned rank = 0;
		for (auto& entry : decision.best) {
			if (!std::isfinite(entry.match.cost)) {
				break;
			}
			const auto row = entry.match.candidate;
			const auto& p = entry.contributions;
			ImGui::Separator();
			ImGui::TextWrapped("%u   %s", ++rank, player.name(row.clip).c_str());
			const auto start = ImGui::GetCursorScreenPos();
			auto* draw = ImGui::GetWindowDrawList();
			const float width = std::max(100.f, ImGui::GetContentRegionAvail().x);
			ImGui::Dummy({ width, 100 });
			if (!ImGui::IsItemVisible()) {
				continue;
			}
			const auto bones = player.previewJoints(row);
			auto project = [&](const auto& pos) {
				return ImVec2(start.x + 52 + 42 * (pos.x * std::cos(angle) + pos.z * std::sin(angle)), start.y + 91 - 42 * pos.y);
			};
			draw->AddRectFilled(start, { start.x + 100, start.y + 99 }, ImGui::GetColorU32(ImGuiCol_ChildBg), ImGui::GetStyle().FrameRounding);
			draw->PushClipRect(start, { start.x + 100, start.y + 99 }, true);
			for (size_t i = 0; i + 1 < bones.size(); i += 2) {
				draw->AddLine(project(bones[i]), project(bones[i + 1]), rank == 1 ? colors[0] : IM_COL32(190, 201, 217, 255), 1.65f);
			}
			draw->PopClipRect();
			char text[160];
			std::snprintf(text, sizeof(text), "Frame %u   Cost %.3f\nContacts %s %s\n%.2f  /  %.2f  /  %.2f", row.frame, entry.match.cost,
				row.contacts & 1 ? "L" : "-", row.contacts & 2 ? "R" : "-", p.feet, p.velocity, p.trajectory);
			draw->AddText({ start.x + 108, start.y + 6 }, ImGui::GetColorU32(ImGuiCol_Text), text);
			float x = start.x + 108;
			const float weights[] = { p.feet, p.velocity, p.trajectory };
			for (int k = 0; k < 3; ++k) {
				const float end = x + std::max(0.f, width - 112) * weights[k] / scale;
				if (end > x) {
					draw->AddRectFilled({ x, start.y + 74 }, { end, start.y + 86 }, colors[k]);
				}
				x = end;
			}
		}
		ImGui::TreePop();
	}

	void drawPhysics3D(
		SCENE_SYSTEM::Scene& scene, SCENE_SYSTEM::PhysicsDebugState<PHYSICS::PhysicWorld> state, [[maybe_unused]] CHEATS::CheatRender* cheats) {
		using namespace PHYSICS;
		auto& [world, paused, singleStep] = state;
		if (world.bodies().empty() && world.softBodies().empty() && world.fluids().empty() && world.forces.fields().empty()) {
			return;
		}
		const char* title = "3D Physics";
#if USE_AI
		for (const auto& object : scene.getObjects()) {
			auto player = object->getComponent<ECS::ArenaCombatComponent>();
			if (!player || player->guard() || !object->getIsActive()) {
				continue;
			}
			const auto* viewport = ImGui::GetMainViewport();
			const auto origin = viewport->WorkPos;
			const float width = viewport->WorkSize.x;
			ImGui::SetNextWindowPos({ origin.x + width - 12, origin.y + 58 }, ImGuiCond_Always, { 1.f, 0.f });
			ImGui::SetNextWindowBgAlpha(.86f);
			constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs
				| ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing;
			if (ImGui::Begin("##ArenaStatus", nullptr, flags)) {
				const auto color = player->inside && !player->pacifist ? ImVec4 { 1, .42f, .31f, 1 } : ImVec4 { .5f, .92f, .71f, 1 };
				ImGui::TextColored(color, "%s   %d / %d HP",
					player->pacifist	 ? "Ceasefire"
						: player->inside ? "Red zone"
										 : "Safe",
					player->health, player->settings.Health);
				ImGui::TextDisabled("%s  %s", player->relaxed ? "Relaxed" : "Neutral", player->crouched ? "Crouch" : "Stand");
				if (player->inside) {
					if (player->fighting) {
						using Action = ECS::ArenaAction;
						auto label = [](Action action) {
							switch (action) {
							case Action::Jab:
								return "Jab";
							case Action::Cross:
								return "Cross";
							case Action::Heavy:
								return "Heavy punch";
							case Action::FrontKick:
								return "Front kick";
							case Action::StepKick:
								return "Step kick";
							case Action::Strike:
								return "Shove";
							default:
								return "Ready";
							}
						};
						ImGui::Text("Stamina %.0f   Hits %u", player->stamina, player->hits);
						ImGui::PushStyleColor(
							ImGuiCol_PlotHistogram, player->stamina >= 25.f ? ImVec4 { .29f, .81f, .62f, 1 } : ImVec4 { 1, .54f, .18f, 1 });
						ImGui::ProgressBar(player->stamina * .01f, ImVec2(190, 7), "");
						ImGui::PopStyleColor();
						const char* state = player->health == 0 ? "Knocked down"
							: player->stun > 0					? "Staggered"
							: player->blocking					? "Blocking"
							: player->attackTime > 0			? label(player->attacking)
							: player->combo == 1				? "Next: cross"
							: player->combo == 2				? "Next: heavy"
																: "Ready";
						ImGui::TextUnformatted(state);
						ImGui::Separator();
						for (const auto& candidate : scene.getObjects()) {
							auto guard = candidate->getComponent<ECS::ArenaCombatComponent>();
							if (!guard || !guard->guard() || !candidate->getIsActive()) {
								continue;
							}
							const char* opponent = guard->health == 0 ? "Down"
								: guard->stun > 0					  ? "Hit"
								: guard->blocking					  ? "Block"
								: guard->attackTime > 0				  ? label(guard->attacking)
																	  : "";
							ImGui::Text("%s  %d  %s", candidate->getName().c_str(), guard->health, opponent);
						}
						ImGui::Separator();
						ImGui::TextDisabled("F Punch   G Kick   Q Aim");
						ImGui::TextDisabled("Shift+F/G      RMB Block");
						if (player->worldEnabled) {
							ImGui::TextDisabled("Alt Dodge    X Grapple");
							if (player->activity.counter > 0) {
								ImGui::TextColored({ 1, .8f, .32f, 1 }, "Counter!  F");
							}
							if (player->activity.lethal) {
								ImGui::TextDisabled("F8  Lethal mode");
							}
						}
					}
					else {
						ImGui::TextUnformatted("Q  Aim    F  Strike");
					}
				}
			}
			ImGui::End();
			title = "3D Physics | Animation library###ArenaPhysics";
			ImGui::SetNextWindowCollapsed(true, ImGuiCond_FirstUseEver);
			ImGui::SetNextWindowPos({ origin.x + 12, origin.y + 58 }, ImGuiCond_FirstUseEver);
			break;
		}
#endif
		ImGui::SetNextWindowSize(ImVec2(480, 400), ImGuiCond_FirstUseEver);
		if (!ImGui::Begin(title)) {
			ImGui::End();
			return;
		}
		ImGui::Checkbox("Paused", &paused);
		ImGui::SameLine();
		if (ImGui::Button("Step")) {
			singleStep = true;
		}
		ImGui::SameLine();
		if (ImGui::Button("Reset")) {
			world.clear();
		}
		ImGui::Text("Bodies: %zu  Soft/cloth: %zu  Fluids: %zu  Fields: %zu", world.bodies().size(), world.softBodies().size(), world.fluids().size(),
			world.forces.fields().size());
#if USE_AI
#if USE_CHEATS
		if (cheats) {
			cheats->drawCategory("Arena");
		}
#endif
		for (const auto& object : scene.getObjects()) {
			auto arena = object->getComponent<ECS::ArenaCombatComponent>();
			if (!arena || arena->guard() || !object->getIsActive()) {
				continue;
			}
			ImGui::PushID(arena.get());
			ImGui::SeparatorText("UE Motion Matching | Red zone");
			const auto color = arena->inside && !arena->pacifist ? ImVec4 { 1, .35f, .27f, 1 } : ImVec4 { .5f, .92f, .71f, 1 };
			ImGui::TextColored(color, "%s    HP %d / %d    Hits %u",
				arena->pacifist		? "Ceasefire"
					: arena->inside ? "Under attack"
									: "Safe",
				arena->health, arena->settings.Health, arena->hits);
			if (arena->worldEnabled) {
				ImGui::Checkbox("Lethal knockouts (F8)", &arena->activity.lethal);
				if (std::ranges::any_of(arena->settings.Clips, [](const auto& clip) { return clip.Layer == ECS::ArenaLayer::Agree; })) {
					const auto& look = arena->attention;
					ImGui::Text("Gaze %.0f / %.0f deg    Aim %.0f%%    Breath %.0f%%", look.yaw, look.pitch, look.aimWeight * 100.f,
						look.breathWeight * 100.f);
					if (ImGui::Button("Agree (U)")) {
						arena->express(ECS::ArenaLayer::Agree);
					}
					ImGui::SameLine();
					if (ImGui::Button("Disagree (I)")) {
						arena->express(ECS::ArenaLayer::Disagree);
					}
					ImGui::SameLine();
					if (ImGui::Button("Beckon (O)")) {
						arena->express(ECS::ArenaLayer::Beckon);
					}
					if (look.expression >= 0) {
						ImGui::TextWrapped("%s", arena->settings.Clips.at(look.expression).Name.c_str());
					}
				}
				ImGui::TextWrapped("E use   Shift+E left hand   Alt evade   X grapple / finish   Shift+X tackle   Shift+C slide   Z shrug");
			}
			ImGui::Checkbox("Relaxed (V)", &arena->relaxed);
			ImGui::SameLine();
			ImGui::Text("C: crouch   F: strike   Hold Q: aim");
			if (arena->fighting) {
				ImGui::Text("Stamina %.0f    Blocks %u", arena->stamina, arena->blocks);
				ImGui::TextWrapped("F / LMB: punches   G: kick   Shift: heavy   RMB: block   T: shove");
			}
			ImGui::TextWrapped("E / Shift+E: catch / climb   B / Shift+B: arms / legs first");
			for (const auto& other : scene.getObjects()) {
				auto guard = other->getComponent<ECS::ArenaCombatComponent>();
				if (!guard || !guard->guard()) {
					continue;
				}
				auto motor = other->getComponent<ECS::CharacterMotorComponent>();
				const bool away = motor && (motor->motor.capsule.feet - guard->home).magnitude() > .3f;
				const auto* state = guard->activity.rising			 ? "Rising"
					: guard->activity.physical						 ? "Ragdoll"
					: guard->activity.phase == ECS::ArenaPhase::Step ? "Dodging"
					: guard->stun > 0								 ? "Recovering"
					: guard->blocking								 ? "Blocking"
					: guard->attackTime > 0							 ? "Attacking"
					: guard->inside									 ? "Engaged"
					: away											 ? "Returning"
																	 : "At post";
				ImGui::Text("%s   %s    HP %d    Hits %u", other->getName().c_str(), state, guard->health, guard->hits);
				ImGui::TextDisabled(
					"Evades %u   Counters %u   Wall hits %u", guard->activity.evasions, guard->activity.counters, guard->activity.wallHits);
			}
			if (ImGui::TreeNode("Animation library")) {
				static ImGuiTextFilter filter;
				filter.Draw("Search");
				ImGui::Text("%zu clips   Select to preview", arena->settings.Clips.size());
				if (arena->playing >= 0 && arena->action == ECS::ArenaAction::None && ImGui::Button("Stop preview")) {
					arena->play(ECS::ArenaAction::None, 0);
				}
				if (ImGui::BeginChild("Actions", ImVec2(0, 180), true, ImGuiWindowFlags_HorizontalScrollbar)) {
					for (size_t i = 0; i < arena->settings.Clips.size(); ++i) {
						auto& entry = arena->settings.Clips[i];
						if (filter.PassFilter(entry.Name.c_str()) && ImGui::Selectable(entry.Name.c_str(), int(i) == arena->playing)) {
							arena->preview(i);
						}
					}
				}
				ImGui::EndChild();
				ImGui::TreePop();
			}
			ImGui::PopID();
		}
#endif
		static bool showMotion = false;
		ImGui::Checkbox("Character motion", &showMotion);
		if (showMotion) {
			ImGui::TextDisabled("Green: capsule   Blue: visual   Orange: blocked target   Yellow: ledge   Cyan: prediction");
			constexpr std::array owners { "Motor", "Traversal", "Root motion", "Ragdoll", "Climbing" };
			constexpr std::array results { "Applied", "Blocked", "Interrupted", "Reset" };
			for (const auto& object : scene.getObjects()) {
				if (auto rag = object->getComponent<ECS::RagdollComponent>(); rag && rag->settings.Active.FrequencyHz > 0 && object->getIsActive()) {
					ImGui::PushID(rag.get());
					ImGui::SeparatorText("Active ragdoll");
					if (rag->state() == ECS::RagdollState::Active) {
						ImGui::Text("Mass centre error %.1f / %.1f cm", 100 * rag->trackingError(), 100 * rag->settings.Active.FallDistance);
						if (auto skeletal = object->getComponent<ECS::SkeletalComponent>()) {
							if (auto* instance = dynamic_cast<SKELETON::RagdollInstance*>(skeletal->finalPlayable(nullptr))) {
								const auto& def = instance->definition();
								const auto& report = instance->balance().report();
								const auto name = [&](int bone) { return bone >= 0 ? def.skeleton->joints()[bone].name.c_str() : "-"; };
								constexpr std::array phases { "Standing", "Catch", "Gather", "Settle" };
								ImGui::Text("%s  %s  %.0f%%   Steps %u   Blocked %u", phases[static_cast<size_t>(report.phase)],
									name(report.swingBone), report.progress * 100, report.steps, report.blocked);
								ImGui::Text("Outside support %.1f cm   Last step %.1f cm", report.excess * 100, report.stepLength * 100);
								ImGui::Text("Impact: %s   %.1f N s (decaying)", name(report.hitBone), report.hitImpulse);
								if (ImGui::TreeNode("Segment impulses")) {
									for (size_t index = 0; index < instance->bodies().size(); ++index) {
										const auto& segment = def.segments[index];
										if (auto* body = world.body(instance->bodies()[index])) {
											ImGui::PushID(static_cast<int>(index));
											ImGui::Text("%-15s %3.0f%%", name(segment.bone), instance->balance().reaction(index) * 100.f);
											ImGui::SameLine();
											const float kick = segment.body.mass * 4.f;
											if (ImGui::SmallButton("-X")) {
												rag->applyImpulse(index, { -kick, 0, 0 }, body->getPosition());
											}
											ImGui::SameLine();
											if (ImGui::SmallButton("+X")) {
												rag->applyImpulse(index, { kick, 0, 0 }, body->getPosition());
											}
											ImGui::PopID();
										}
									}
									ImGui::TreePop();
								}
							}
						}
						if (ImGui::Button("Nudge (H)")) {
							rag->push({ 250, 0, 0 });
						}
						ImGui::SameLine();
						if (ImGui::Button("Shove (J)")) {
							rag->push({ 720, 0, 0 });
						}
						ImGui::SameLine();
						if (ImGui::Button("Fall (G)")) {
							rag->activate();
						}
					}
					else if (rag->state() == ECS::RagdollState::Simulated) {
						if (ImGui::Button("Get up (G)")) {
							rag->tryGetUp();
						}
					}
					else {
						ImGui::TextDisabled("Waiting for animation");
					}
					ImGui::PopID();
				}
				if (auto body = object->getComponent<ECS::SkeletalDynamicsComponent>(); body && body->solver() && object->getIsActive()) {
					auto& solver = *body->solver();
					const auto& result = solver.result();
					ImGui::PushID(&solver);
					if (ImGui::TreeNode("Skeletal dynamics")) {
						ImGui::Text("Supports %zu   imbalance %.1f cm   tilt %.1f deg", result.supportCount, result.imbalanceMeters * 100,
							result.leanDegrees);
						ImGui::Text(
							"Pelvis %.1f / %.1f / %.1f cm", result.shiftMeters.x * 100, result.shiftMeters.y * 100, result.shiftMeters.z * 100);
						if (ImGui::Button("Push -X")) {
							solver.impulse({ -90, 0, 0 });
						}
						ImGui::SameLine();
						if (ImGui::Button("Push +X")) {
							solver.impulse({ 90, 0, 0 });
						}
						ImGui::SameLine();
						if (ImGui::Button("Reset pose dynamics")) {
							solver.reset();
						}
						auto skeleton = object->getComponent<ECS::SkeletalComponent>();
						auto animator = object->getComponent<ECS::SkeletalAnimationComponent>();
						if (skeleton && skeleton->getSkeleton() && animator && animator->getPlayable()) {
							const auto& rig = *skeleton->getSkeleton();
							size_t index = 0;
							for (const auto& limb : result.limbs) {
								if (limb.tip < 0 || limb.tip >= rig.getNumJolts()) {
									break;
								}
								ImGui::PushID(limb.tip);
								ImGui::Text("%s  %.1f%%  residual %.1f cm  %s", rig.joints()[limb.tip].name.c_str(), limb.lengthRatio * 100,
									limb.errorMeters * 100, limb.supporting ? "support" : "");
								if (ImGui::Button("Pin")) {
									solver.pin(index, SKELETON::IK::BodyPin { limb.position, {}, 1.f, limb.supporting });
								}
								ImGui::SameLine();
								if (ImGui::Button("Stretch")) {
									const auto* pose = animator->getPlayable()->getPose();
									if (pose && pose->numKeyframes == rig.joints().size()) {
										const auto positions = SKELETON::CHARACTER::positions(rig, *pose);
										const int middle = rig.joints()[limb.tip].parentIndex;
										const int base = rig.joints()[middle].parentIndex;
										const auto delta = positions[limb.tip] - positions[base];
										float length = (positions[middle] - positions[base]).magnitude()
											+ (positions[limb.tip] - positions[middle]).magnitude();
										if (delta.magnitude() > .0001f) {
											solver.pin(index,
												SKELETON::IK::BodyPin {
												positions[base] + delta * (1.65f * length / delta.magnitude()), positions[middle] });
										}
									}
								}
								ImGui::SameLine();
								if (ImGui::Button("Release")) {
									solver.pin(index, std::nullopt);
								}
								ImGui::PopID();
								++index;
							}
						}
						ImGui::TreePop();
					}
					ImGui::PopID();
				}
				if (auto graph = object->getComponent<ECS::SkeletalStateGraphComponent>(); graph && object->getIsActive() && graph->motionPlayer()) {
					const auto& player = *graph->motionPlayer();
					if (!player.active()) {
						ImGui::TextDisabled("Motion Matching suspended");
					}
					else {
						ImGui::Text("Motion Matching  %s  %.2f s  x%.2f", player.name(player.currentClip()).c_str(), player.seconds(), player.rate());
						ImGui::PushID(&player);
						poseSearch(player);
						ImGui::PopID();
						const auto& decision = player.decision();
						if (std::isfinite(decision.continuation)) {
							ImGui::Text("Continue %.2f", decision.continuation);
						}
						for (const auto& entry : decision.best) {
							if (!std::isfinite(entry.match.cost)) {
								break;
							}
							const auto& row = entry.match.candidate;
							const auto& parts = entry.contributions;
							ImGui::Text("%s [%u] %.2f  pose %.2f  velocity %.2f  path %.2f", player.name(row.clip).c_str(), row.frame,
								entry.match.cost, parts.feet, parts.velocity, parts.trajectory);
						}
					}
				}
				auto motor = object->getComponent<ECS::CharacterMotorComponent>();
				if (!object->getIsActive() || !motor || !motor->initialized) {
					continue;
				}
				const auto& step = motor->motionStep;
				ImGui::Text("%s   %s / %s   %.3f s   %.1f cm   %.1f deg", object->getName().c_str(), owners.at(static_cast<size_t>(step.owner)),
					results.at(static_cast<size_t>(step.result)), step.clockSeconds, step.appliedDelta.magnitude() * 100.f, motor->heading);
				if (auto climbing = object->getComponent<ECS::ClimbingComponent>()) {
					for (size_t i = 0; i < climbing->hands.size(); ++i) {
						const auto& hand = climbing->hands[i];
						if (hand.phase != ECS::ClimbingComponent::Phase::Free) {
							ImGui::Text("%s hand   weight %.2f   reach left %.1f cm", i ? "Right" : "Left", hand.weight, 100.f * hand.reachRemaining);
						}
					}
				}
			}
		}
		for (const auto& [id, body] : world.bodies()) {
			if (auto* car = world.vehicle(id)) {
				ImGui::Text("Vehicle %llu  %s  %.1f km/h", static_cast<unsigned long long>(id),
					car->profile == VehicleProfile::Casual ? "Casual" : "Simulation", 3.6f * std::sqrt(body.getVelocity().squareMagnitude()));
				constexpr std::array labels { "FL", "FR", "RL", "RR" };
				for (size_t i = 0; i < labels.size(); ++i) {
					const auto& wheel = car->state.wheels[i];
					ImGui::Text("%s  compression %.1f cm   load %.0f N", labels[i], 100 * (car->config.restLength - wheel.length), wheel.normalLoad);
				}
			}
		}
		// An orthographic preview makes the simulation inspectable with any renderer.
		static float scale = 80;
		ImGui::SliderFloat("Preview scale", &scale, 10, 250);
		auto size = ImGui::GetContentRegionAvail();
		size.x = std::max(size.x, 100.0f);
		size.y = std::max(size.y, 200.0f);
		auto origin = ImGui::GetCursorScreenPos();
		auto* draw = ImGui::GetWindowDrawList();
		ImGui::InvisibleButton("physics3d_canvas", size);
		draw->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
		auto project = [&](Vec3 p) {
			return ImVec2(origin.x + size.x * 0.3f + (p.x + p.z * 0.35f) * scale, origin.y + size.y * 0.8f - (p.y + p.z * 0.2f) * scale);
		};
		world.debugDraw({ [&](auto a, auto b, std::uint32_t) { draw->AddLine(project(a), project(b), IM_COL32(210, 150, 240, 255)); },
			[&](auto p, float r, std::uint32_t) { draw->AddCircle(project(p), std::max(1.0f, r * scale), IM_COL32(80, 170, 240, 255), 12); }, {} });
		if (showMotion) {
			for (const auto& object : scene.getObjects()) {
				if (auto dynamics = object->getComponent<ECS::SkeletalDynamicsComponent>(); dynamics && dynamics->solver() && object->getIsActive()) {
					const auto& result = dynamics->solver()->result();
					if (auto transform = object->getTransform()) {
						const auto& model = transform->getWorldMatrix();
						auto center = project(model * result.center);
						if (result.supportCount) {
							auto support = project(model * result.support);
							draw->AddLine(center, support, IM_COL32(255, 220, 100, 255), 2.f);
							draw->AddCircleFilled(support, 4.f, IM_COL32(100, 235, 165, 255));
						}
						draw->AddCircleFilled(center, 4.f, IM_COL32(255, 220, 100, 255));
						for (const auto& limb : result.limbs) {
							draw->AddCircleFilled(
								project(model * limb.position), 3.f, limb.supporting ? IM_COL32(100, 235, 165, 255) : IM_COL32(175, 160, 255, 255));
						}
					}
				}
				auto motor = object->getComponent<ECS::CharacterMotorComponent>();
				if (!object->getIsActive() || !motor || !motor->initialized || motor->motionStep.owner == ECS::CharacterMotionOwner::Ragdoll) {
					continue;
				}
				const auto feet = motor->motor.capsule.feet;
				const auto visualObject = scene.findObjectByID(ECS::Entity(ECS::Entity::ID(motor->settings.Visual.ObjectId)));
				if (visualObject) {
					auto graph = visualObject->getComponent<ECS::SkeletalStateGraphComponent>();
					if (graph && graph->motionPlayer() && graph->motionPlayer()->active()) {
						auto start = feet;
						for (const auto& point : graph->motionPlayer()->decision().future) {
							const auto end = feet + point.position;
							draw->AddLine(project(start), project(end), IM_COL32(80, 225, 255, 255), 2.f);
							draw->AddCircleFilled(project(end), 3.f, IM_COL32(80, 225, 255, 255));
							start = end;
						}
					}
				}
				auto visual = motor->rendered;
				if (auto traversal = object->getComponent<ECS::TraversalComponent>(); traversal && traversal->traversing) {
					visual = traversal->visualFeet;
					draw->AddCircleFilled(project(traversal->ledge), 4.f, IM_COL32(255, 220, 55, 255));
				}
				draw->AddLine(project(motor->previous), project(feet), IM_COL32(90, 230, 135, 255), 3.f);
				draw->AddCircle(project(feet), 6.f, IM_COL32(90, 230, 135, 255));
				draw->AddLine(project(feet), project(visual), IM_COL32(90, 160, 255, 255), 2.f);
				draw->AddCircleFilled(project(visual), 3.f, IM_COL32(90, 160, 255, 255));
				if (auto climbing = object->getComponent<ECS::ClimbingComponent>()) {
					for (const auto& marker : climbing->settings.Holds) {
						draw->AddCircle(project(marker), 4.f, IM_COL32(255, 220, 55, 255));
					}
					for (const auto& hand : climbing->hands) {
						if (hand.phase != ECS::ClimbingComponent::Phase::Free) {
							draw->AddCircleFilled(project(hand.target), 5.f * hand.weight, IM_COL32(100, 245, 215, 255));
						}
					}
				}
				if (motor->motionStep.result == ECS::CharacterMotionResult::Blocked) {
					draw->AddLine(project(feet), project(motor->previous + motor->motionStep.requestedDelta), IM_COL32(255, 125, 55, 255), 2.f);
				}
			}
		}
		draw->PopClipRect();
		ImGui::End();
	}
#endif

#if USE_PHYSICS_2D
	void drawPhysics2D(SCENE_SYSTEM::PhysicsDebugState<PHYSICS2D::World> state, bool clothPreview) {
		using namespace PHYSICS2D;
		auto& [world, paused, singleStep] = state;
		if (world.bodies().empty() && world.softBodies().empty() && world.fluids().empty()) {
			return;
		}
		if (clothPreview) {
			const auto* viewport = ImGui::GetMainViewport();
			ImGui::SetNextWindowPos({ viewport->Pos.x + 12, viewport->Pos.y + 119 }, ImGuiCond_Appearing);
			ImGui::SetNextWindowSize({ std::min(780.f, viewport->Size.x - 24.f), std::max(325.f, viewport->Size.y - 134.f) }, ImGuiCond_Appearing);
		}
		else {
			ImGui::SetNextWindowSize(ImVec2(850, 620), ImGuiCond_FirstUseEver);
		}
		if (!ImGui::Begin(clothPreview ? "Cloth simulation" : "2D Physics")) {
			ImGui::End();
			return;
		}
		ImGui::Checkbox("Pause", &paused);
		ImGui::SameLine();
		if (ImGui::Button("Step")) {
			paused = true;
			singleStep = true;
		}
		ImGui::SameLine();
		ImGui::Checkbox("Sleeping", &world.settings.sleeping);
		ImGui::Text("Bodies: %zu  Joints: %zu  Soft: %zu  Fluids: %zu", world.bodies().size(), world.joints().size(), world.softBodies().size(),
			world.fluids().size());
		static float physicsZoom = 55;
		static float clothZoom = 82;
		static ImVec2 physicsPan(0, 3);
		static ImVec2 clothPan(0, 2.25f);
		auto& zoom = clothPreview ? clothZoom : physicsZoom;
		auto& pan = clothPreview ? clothPan : physicsPan;
		static bool showGrid = true;
		ImGui::SliderFloat("Pixels/unit", &zoom, 10, 160);
		ImGui::Checkbox("Spatial grid", &showGrid);
		ImGui::TextUnformatted("Drag with right mouse to pan. Red lines are contact normals.");
		ImVec2 size = ImGui::GetContentRegionAvail();
		size.x = std::max(size.x, 100.0f);
		size.y = std::max(size.y, 200.0f);
		ImVec2 origin = ImGui::GetCursorScreenPos();
		ImGui::InvisibleButton("physics_canvas", size, ImGuiButtonFlags_MouseButtonRight);
		if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
			auto delta = ImGui::GetIO().MouseDelta;
			pan.x -= delta.x / zoom;
			pan.y += delta.y / zoom;
		}
		auto* draw = ImGui::GetWindowDrawList();
		draw->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
		draw->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), ImGui::GetColorU32(ImGuiCol_ChildBg));
		auto screen = [&](Vec2 p) { return ImVec2(origin.x + size.x / 2 + (p.x - pan.x) * zoom, origin.y + size.y / 2 - (p.y - pan.y) * zoom); };
		if (showGrid) {
			const auto gridColor = ImGui::GetColorU32(ImGuiCol_Border);
			float cell = world.settings.cellSize;
			float left = pan.x - size.x / (2 * zoom), right = pan.x + size.x / (2 * zoom), bottom = pan.y - size.y / (2 * zoom),
				  top = pan.y + size.y / (2 * zoom);
			for (float x = std::floor(left / cell) * cell; x <= right; x += cell) {
				draw->AddLine(screen({ x, bottom }), screen({ x, top }), gridColor);
			}
			for (float y = std::floor(bottom / cell) * cell; y <= top; y += cell) {
				draw->AddLine(screen({ left, y }), screen({ right, y }), gridColor);
			}
		}
		auto colour = [](std::uint32_t c) { return IM_COL32(c >> 24, (c >> 16) & 255, (c >> 8) & 255, c & 255); };
		world.debugDraw({ [&](Vec2 a, Vec2 b, std::uint32_t c) { draw->AddLine(screen(a), screen(b), colour(c), 1.5f); },
			[&](Vec2 p, float radius, std::uint32_t c) { draw->AddCircle(screen(p), radius * zoom, colour(c), 20, 1.5f); } });
		draw->PopClipRect();
		ImGui::End();
	}
#endif

}

void DrawArenaPrompt([[maybe_unused]] SCENE_SYSTEM::Scene& scene) {
#if USE_PHYSICS_3D && USE_AI
	auto camera = scene.findMainCamera();
	if (!camera) {
		return;
	}
	auto follow = camera->obj->getComponent<ECS::CharacterCameraComponent>();
	if (!follow) {
		return;
	}
	auto motor = ECS::Resolve<ECS::CharacterMotorComponent>(scene, follow->settings.Target);
	if (!motor || !motor->obj->getIsActive()) {
		return;
	}
	auto player = motor->obj->getComponent<ECS::ArenaCombatComponent>();
	if (!player || player->guard()) {
		return;
	}
	const auto* viewport = ImGui::GetMainViewport();
	const auto origin = viewport->WorkPos;
	const float width = viewport->WorkSize.x;
	constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs
		| ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing;
	if (player->worldEnabled) {
		auto& w = player->activity;
		using Phase = ECS::ArenaPhase;
		const char* prompt = nullptr;
		if (w.phase == Phase::Hang) {
			prompt = w.topClear ? "Space / E   Pull up     C   Drop" : "Top blocked     C   Drop";
		}
		else if (w.phase == Phase::LedgeCatch) {
			prompt = "Grabbing ledge";
		}
		else if (w.phase == Phase::Slide && w.slideCovered) {
			prompt = "Keep low     S   Back out";
		}
		else if (w.phase == Phase::Free && player->airTime > .03f) {
			prompt = "Hold E   Grab ledge";
		}
		else if (w.phase == Phase::Seated) {
			prompt = "E   Stand up";
		}
		else if (w.phase == Phase::Carry) {
			prompt = "Hold LMB   Aim     E   Drop";
		}
		else if (w.phase == Phase::Aiming) {
			prompt = "Release LMB   Throw     Ctrl   Short     RMB   Cancel";
		}
		else if (w.phase == Phase::Free && w.nearest >= 0) {
			prompt = player->settings.Stations[w.nearest].Prompt.c_str();
		}
		else if (!player->inside && w.phase == Phase::Free) {
			prompt = "E   Interact     Alt   Dodge     Shift + C   Slide     Space then hold E   Grab ledge";
		}
		if (prompt) {
			ImGui::SetNextWindowPos({ origin.x + width * .5f, origin.y + viewport->WorkSize.y - 26 }, ImGuiCond_Always, { .5f, 1.f });
			ImGui::SetNextWindowBgAlpha(.89f);
			if (ImGui::Begin("##ActionPrompt", nullptr, flags)) {
				ImGui::TextColored({ 1.f, .83f, .46f, 1.f }, "%s", prompt);
			}
			ImGui::End();
		}
	}

#endif
}
void DrawPhysicsDebug(SCENE_SYSTEM::Scene& scene, [[maybe_unused]] bool clothPreview, [[maybe_unused]] CHEATS::CheatRender* cheats) {
	auto* simulation = scene.simulation();
	if (!simulation) {
		return;
	}
#if USE_PHYSICS_3D
	if (auto state = simulation->physics3dDebug()) {
		drawPhysics3D(scene, *state, cheats);
	}
#endif
#if USE_PHYSICS_2D
	if (auto state = simulation->physics2dDebug()) {
		drawPhysics2D(*state, clothPreview);
	}
#endif
}
}
#endif
