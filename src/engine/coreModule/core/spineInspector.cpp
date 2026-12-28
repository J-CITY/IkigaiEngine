#include "spineInspector.h"
#if USE_IMGUI
#include "coreModule/ecs/components/cameraComponent.h"
#include "coreModule/ecs/components/spineDirectionalComponent.h"
#include "coreModule/ecs/components/transform.h"
#include "coreModule/gui/components/spriteComponent.h"
#include "guiModule/guiGeometry.h"
#include "imgui.h"
#if USE_CHEATS
#include "renderModule/backends/interface/textureInterface.h"
#include <unordered_set>
#endif
#include "sceneModule/scene.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace IKIGAI::UI {
namespace {
	constexpr ImU32 cyan = IM_COL32(66, 231, 248, 255);
	constexpr ImU32 gold = IM_COL32(255, 192, 79, 255);
	constexpr ImU32 ink = IM_COL32(9, 19, 31, 235);
	struct Pose {
		spine::Skeleton* skeleton = nullptr;
		MATH::Matrix4f matrix = MATH::Matrix4f::Identity;
		bool world = false;
		RENDER::SPINE::SkeletonDrawable* drawable = nullptr;
		std::optional<ImVec2> screen(float x, float y) const {
			auto p = matrix * MATH::Vector4f(x, -y, 0, 1);
			const auto* vp = ImGui::GetMainViewport();
			if (world) {
				if (p.w <= 0.00001f) {
					return {};
				}
				return ImVec2(vp->Pos.x + (1.f + p.x / p.w) * vp->Size.x * .5f, vp->Pos.y + (1.f - p.y / p.w) * vp->Size.y * .5f);
			}
			const auto dpi = ImGui::GetIO().DisplayFramebufferScale;
			return ImVec2(vp->Pos.x + p.x / std::max(.01f, dpi.x), vp->Pos.y + p.y / std::max(.01f, dpi.y));
		}
	};
	Pose currentPose(SCENE_SYSTEM::Scene& scene, ECS::Object& actor) {
		auto component = actor.getComponent<ECS::SpineComponent>();
		if (!component || !component->spine || !component->spine->_drawable) {
			return {};
		}
		auto camera = scene.findMainCamera();
		const bool world = component->mIs3D;
		if (world && !camera) {
			return {};
		}
		auto matrix = actor.getTransform()->getWorldMatrix();
		if (!world) {
			matrix = GUI::canvasGeometry(actor).correction * matrix;
		}
		auto* drawable = component->spine->_drawable;
		if (auto directional = actor.getComponent<ECS::SpineDirectionalComponent>();
			directional && directional->enabled && directional->bind(component->spine)) {
			if (camera) {
				matrix = directional->prepareView(
					camera->getCamera().getViewMatrix(), camera->getProjectionMode() == RENDER::Camera::ProjectionMode::ORTHOGRAPHIC, world, matrix);
			}
			drawable = directional->project(component->spine);
		}
		if (world) {
			matrix = camera->getCamera().getProjectionMatrix() * camera->getCamera().getViewMatrix() * matrix;
		}
		return { drawable->getSkeleton(), matrix, world, drawable };
	}
	struct Active {
		spine::Slot* slot = nullptr;
		spine::AtlasRegion* region = nullptr;
		const RENDER::SPINE::ProjectionBlend* blend = nullptr;
		int sample = 0;
	};
	std::vector<Active> activeImages(const Pose& pose) {
		auto& skeleton = *pose.skeleton;
		std::vector<Active> result;
		auto& order = skeleton.getDrawOrder();
		if (skeleton.getColor().a <= 0.f) {
			return result;
		}
		for (size_t i = 0; i < order.size(); ++i) {
			auto* slot = order[i];
			auto* attachment = slot->getAttachment();
			if (!attachment || !slot->getBone().isActive() || slot->getColor().a <= 0.f) {
				continue;
			}
			spine::TextureRegion* region = nullptr;
			if (attachment->getRTTI().isExactly(spine::RegionAttachment::rtti)) {
				auto* image = static_cast<spine::RegionAttachment*>(attachment);
				if (image->getColor().a > 0.f) {
					region = image->getRegion();
				}
			}
			else if (attachment->getRTTI().isExactly(spine::MeshAttachment::rtti)) {
				auto* mesh = static_cast<spine::MeshAttachment*>(attachment);
				if (mesh->getColor().a > 0.f) {
					region = mesh->getRegion();
				}
			}
			if (region) {
				auto index = slot->getData().getIndex();
				const auto& projections = pose.drawable->projections;
				if (index < projections.size() && projections[index].count > 1) {
					const auto& blend = projections[index];
					for (int j = 0; j < blend.count; ++j) {
						result.push_back({ slot, static_cast<spine::AtlasRegion*>(blend.images[j].attachment->getRegion()), &blend, j });
					}
					continue;
				}
				result.push_back({ slot, static_cast<spine::AtlasRegion*>(region) });
			}
		}
		return result;
	}
	void overlay(const Pose& pose, bool bones, bool names, bool bounds, const std::vector<Active>& active) {
		auto* draw = ImGui::GetBackgroundDrawList();
		if (bounds) {
			for (const auto& part : active) {
				auto* attachment = part.slot->getAttachment();
				if (!attachment->getRTTI().isExactly(spine::RegionAttachment::rtti)) {
					continue;
				}
				float vertices[8] {};
				if (part.blend) {
					part.blend->corners(*part.slot, part.sample, vertices);
				}
				else {
					static_cast<spine::RegionAttachment*>(attachment)->computeWorldVertices(*part.slot, vertices, 0, 2);
				}
				for (int i = 0; i < 4; ++i) {
					int next = (i + 1) % 4;
					auto a = pose.screen(vertices[2 * i], vertices[2 * i + 1]);
					auto b = pose.screen(vertices[2 * next], vertices[2 * next + 1]);
					if (a && b) {
						draw->AddLine(*a, *b, IM_COL32(255, 148, 123, 200), 1.2f);
					}
				}
			}
		}
		if (!bones && !names) {
			return;
		}
		auto& joints = pose.skeleton->getBones();
		for (size_t i = 0; i < joints.size(); ++i) {
			auto* bone = joints[i];
			if (!bone->isActive()) {
				continue;
			}
			auto point = pose.screen(bone->getWorldX(), bone->getWorldY());
			if (!point) {
				continue;
			}
			if (bones) {
				auto line = [&](const std::optional<ImVec2>& end) {
					if (!end) {
						return;
					}
					draw->AddLine(*point, *end, ink, 5.f);
					draw->AddLine(*point, *end, cyan, 2.f);
				};
				if (auto* parent = bone->getParent()) {
					line(pose.screen(parent->getWorldX(), parent->getWorldY()));
				}
				if (bone->getChildren().size() == 0 && bone->getData().getLength() > 0.f) {
					float x = 0.f;
					float y = 0.f;
					bone->localToWorld(bone->getData().getLength(), 0, x, y);
					line(pose.screen(x, y));
				}
				draw->AddCircleFilled(*point, 5.f, ink);
				draw->AddCircleFilled(*point, 3.f, gold);
			}
			if (names) {
				auto* label = bone->getData().getName().buffer();
				auto size = ImGui::CalcTextSize(label);
				draw->AddRectFilled({ point->x + 5, point->y - size.y - 4 }, { point->x + size.x + 11, point->y }, ink, 3);
				draw->AddText({ point->x + 8, point->y - size.y - 2 }, IM_COL32_WHITE, label);
			}
		}
	}
#if USE_CHEATS
	bool isVisibleActor(const std::shared_ptr<ECS::Object>& actor) {
		return actor && actor->isAlive() && actor->getIsActive() && actor->getIsVisible() && actor->getComponent<ECS::SpineComponent>();
	}
	void atlasPanel(spine::Atlas& atlas, const std::vector<Active>& active, int& pageIndex) {
		auto& pages = atlas.getPages();
		if (!pages.size()) {
			return;
		}
		pageIndex = std::clamp(pageIndex, 0, static_cast<int>(pages.size()) - 1);
		if (ImGui::BeginCombo("Page", pages[pageIndex]->name.buffer())) {
			for (size_t i = 0; i < pages.size(); ++i) {
				if (ImGui::Selectable(pages[i]->name.buffer(), i == static_cast<size_t>(pageIndex))) {
					pageIndex = static_cast<int>(i);
				}
			}
			ImGui::EndCombo();
		}
		auto* page = pages[pageIndex];
		auto texture = RENDER::SPINE::SpineTextureLoader::getTexture(static_cast<RENDER::TextureInterface*>(page->texture));
		if (!texture || page->width <= 0 || page->height <= 0 || !texture->getImguiId()) {
			ImGui::TextUnformatted("Atlas texture unavailable");
			return;
		}
		const auto id = reinterpret_cast<ImTextureID>(texture->getImguiId());
		const float width = std::max(1.f, ImGui::GetContentRegionAvail().x);
		const float height = width * page->height / page->width;
		auto origin = ImGui::GetCursorScreenPos();
		ImGui::Image(id, { width, height }, { 0, 1 }, { 1, 0 });
		bool hovered = ImGui::IsItemHovered();
		auto* draw = ImGui::GetWindowDrawList();
		draw->AddRectFilled(origin, { origin.x + width, origin.y + height }, ImGui::GetColorU32(ImGuiCol_ChildBg, .64f));
		std::unordered_set<spine::Slot*> slots;
		std::unordered_set<spine::AtlasRegion*> regions;
		const Active* hit = nullptr;
		for (const auto& item : active) {
			auto& r = *item.region;
			if (r.page != page) {
				continue;
			}
			slots.insert(item.slot);
			if (!regions.insert(&r).second) {
				continue;
			}
			ImVec2 a { origin.x + width * r.u, origin.y + height * r.v };
			ImVec2 b { origin.x + width * r.u2, origin.y + height * r.v2 };
			bool hot = hovered && ImGui::IsMouseHoveringRect(a, b);
			draw->AddImage(id, a, b, { r.u, 1 - r.v }, { r.u2, 1 - r.v2 });
			draw->AddRect(a, b, hot ? gold : cyan, 1, 0, hot ? 2.5f : 1.2f);
			if (hot) {
				hit = &item;
			}
		}
		ImGui::Text("%d slots / %d regions  |  %d x %d", static_cast<int>(slots.size()), static_cast<int>(regions.size()), page->width, page->height);
		if (hit) {
			auto& r = *hit->region;
			ImGui::BeginTooltip();
			ImGui::TextUnformatted(r.name.buffer());
			for (const auto& item : active) {
				if (item.region == &r) {
					ImGui::Text(
						"%s  %.1f%%", item.slot->getData().getName().buffer(), item.blend ? 100.f * item.blend->images[item.sample].weight : 100.f);
				}
			}
			const float w = std::max(1.f, (r.u2 - r.u) * page->width);
			const float h = std::max(1.f, (r.v2 - r.v) * page->height);
			const float scale = 190.f / std::max(w, h);
			ImGui::Image(id, { w * scale, h * scale }, { r.u, 1 - r.v }, { r.u2, 1 - r.v2 });
			ImGui::EndTooltip();
		}
	}
#endif
}
void drawSpineBones(SCENE_SYSTEM::Scene& scene, ECS::Object& actor, bool names, bool bounds) {
	auto pose = currentPose(scene, actor);
	if (pose.skeleton) {
		overlay(pose, true, names, bounds, activeImages(pose));
	}
}
#if USE_CHEATS
bool SpineInspector::available(SCENE_SYSTEM::Scene& scene) {
	return std::ranges::any_of(scene.getObjects(), isVisibleActor);
}
void SpineInspector::draw(SCENE_SYSTEM::Scene& scene) {
	if (!open) {
		return;
	}
	std::vector<std::shared_ptr<ECS::Object>> actors;
	for (auto& actor : scene.getObjects()) {
		if (isVisibleActor(actor)) {
			actors.push_back(actor);
		}
	}
	auto actor = mActor.lock();
	if (std::find(actors.begin(), actors.end(), actor) == actors.end()) {
		actor = actors.empty() ? nullptr : actors.front();
		mActor = actor;
		mPage = 0;
	}
	const auto* vp = ImGui::GetMainViewport();
	const float width = std::min(390.f, vp->Size.x * .34f);
	ImGui::SetNextWindowPos({ vp->Pos.x + vp->Size.x - width - 10, vp->Pos.y + 110 }, ImGuiCond_Appearing);
	ImGui::SetNextWindowSize({ width, std::max(190.f, vp->Size.y - 126) }, ImGuiCond_Appearing);
	const bool visible = ImGui::Begin("Spine inspector", &open, ImGuiWindowFlags_NoSavedSettings);
	if (!actor) {
		if (visible) {
			ImGui::TextUnformatted("No visible Spine actors");
		}
		ImGui::End();
		return;
	}
	if (visible && ImGui::BeginCombo("Actor", actor->getName().c_str())) {
		for (auto& candidate : actors) {
			ImGui::PushID(candidate.get());
			if (ImGui::Selectable(candidate->getName().c_str(), candidate == actor)) {
				mActor = actor = candidate;
				mPage = 0;
			}
			ImGui::PopID();
		}
		ImGui::EndCombo();
	}
	auto pose = currentPose(scene, *actor);
	if (!pose.skeleton) {
		ImGui::End();
		return;
	}
	auto images = activeImages(pose);
	auto controller = actor->getComponent<ECS::SpineComponent>()->spine;
	if (visible) {
		auto* track = controller->_drawable->getState()->getCurrent(0);
		if (track) {
			ImGui::Text(
				"%s   %.2f / %.2f s", track->getAnimation()->getName().buffer(), track->getAnimationTime(), track->getAnimation()->getDuration());
		}
		ImGui::Text("Skin %s   %d bones   %d / %d slots", controller->currentSkin.c_str(), static_cast<int>(pose.skeleton->getBones().size()),
			static_cast<int>(std::count_if(images.begin(), images.end(), [](const Active& image) { return image.sample == 0; })),
			static_cast<int>(pose.skeleton->getSlots().size()));
		if (auto dir = actor->getComponent<ECS::SpineDirectionalComponent>(); dir && dir->enabled) {
			ImGui::Text("Yaw %.1f   Elevation %.1f", dir->viewYaw(), dir->viewElevation());
			ImGui::Checkbox("Smooth views", &dir->smoothViews);
		}
		ImGui::Checkbox("Bones", &mBones);
		ImGui::SameLine();
		ImGui::Checkbox("Names", &mNames);
		ImGui::Checkbox("Bounds", &mBounds);
		ImGui::SameLine();
		ImGui::Checkbox("Atlas", &mAtlas);
		if (mAtlas && controller->_atlas) {
			atlasPanel(*controller->_atlas, images, mPage);
		}
		ImGui::Checkbox("Draw order and regions", &mSlots);
		if (mSlots) {
			for (size_t i = 0; i < images.size(); ++i) {
				ImGui::Text("%02d  %s  %s", static_cast<int>(i), images[i].slot->getData().getName().buffer(), images[i].region->name.buffer());
			}
		}
	}
	overlay(pose, mBones, mNames, mBounds, images);
	ImGui::End();
}
#endif
}
#endif
