#include "spineDirectionalComponent.h"
#include "coreModule/ecs/componentCatalog.h"
#include "coreModule/ecs/components/transform.h"
#include "coreModule/ecs/object.h"
#include "renderModule/spine/spineDrawable.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "utilsModule/log/logger.h"
#include "utilsModule/serialization/typedDescriptor.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <stdexcept>
#include <unordered_map>

namespace IKIGAI::ECS {
namespace {
	using RENDER::SPINE::SkeletonDrawable;
	using RENDER::SPINE::SpineController;
	[[maybe_unused]] const bool registered = ComponentCatalog::enroll<SpineDirectionalComponent>();

	void require(bool ok, const std::string& message) {
		if (!ok) {
			throw std::runtime_error(message);
		}
	}
	struct Joint {
		std::string name {};
		std::string parent {};
		float x {};
		float y {};
		float angle {};
		float depth {};
		template <class C> static void serde(C& ctx, Joint& value) {
			serde::serde_struct(ctx, value)
				.field(&Joint::name, "name")
				.field(&Joint::parent, "parent")
				.field(&Joint::x, "x")
				.field(&Joint::y, "y")
				.field(&Joint::angle, "angle")
				.field(&Joint::depth, "depth");
		}
	};
	struct Image {
		std::string source {};
		std::string bone {};
		std::string region {};
		float x {};
		float y {};
		float rotation {};
		float depth {};
		template <class C> static void serde(C& ctx, Image& value) {
			serde::serde_struct(ctx, value)
				.field(&Image::source, "source")
				.field(&Image::bone, "bone")
				.field(&Image::region, "region")
				.field(&Image::x, "x")
				.field(&Image::y, "y")
				.field(&Image::rotation, "rotation")
				.field(&Image::depth, "depth");
		}
	};
	struct View {
		float yaw {};
		float elevation {};
		std::vector<Joint> bones {};
		std::vector<Image> parts {};
		template <class C> static void serde(C& ctx, View& value) {
			serde::serde_struct(ctx, value)
				.field(&View::yaw, "yaw")
				.field(&View::elevation, "elevation")
				.field(&View::bones, "bones")
				.field(&View::parts, "parts");
		}
	};
	struct Control {
		std::string bone {};
		std::string yaw {};
		std::string pitch {};
		template <class C> static void serde(C& ctx, Control& value) {
			serde::serde_struct(ctx, value).field(&Control::bone, "bone").field(&Control::yaw, "yaw").field(&Control::pitch, "pitch");
		}
	};
	struct DirectionalAtlas {
		int version {};
		float textureBlend = 1.f;
		std::map<std::string, float> slotTextureBlends {};
		float width {};
		float height {};
		std::vector<View> views {};
		std::vector<Control> controls {};
		template <class C> static void serde(C& ctx, DirectionalAtlas& value) {
			serde::serde_struct(ctx, value)
				.field(&DirectionalAtlas::version, "version")
				.field(&DirectionalAtlas::textureBlend, "textureBlend", serde::attribute::default_ { 1.f })
				.field(&DirectionalAtlas::slotTextureBlends, "slotTextureBlends", serde::attribute::default_ { std::map<std::string, float> {} })
				.field(&DirectionalAtlas::width, "width")
				.field(&DirectionalAtlas::height, "height")
				.field(&DirectionalAtlas::views, "views")
				.field(&DirectionalAtlas::controls, "controls");
		}
	};
	struct Sample {
		size_t index = 0;
		float weight = 0.f;
	};
	struct ViewMix {
		std::array<Sample, 4> samples {};
		int count = 0;
		size_t dominant = 0;
		void add(size_t index, float weight) {
			if (weight <= 0.f) {
				return;
			}
			if (!count || weight > samples[dominant].weight) {
				dominant = count;
			}
			samples[count++] = { index, weight };
		}
	};
	using Rings = std::map<float, std::map<float, size_t>>;
	float wrap(float angle) {
		return angle - 360.f * std::floor(angle / 360.f);
	}
	ViewMix interpolate(const Rings& rings, float yaw, float elevation) {
		ViewMix result;
		const float angle = wrap(yaw);
		auto sampleRing = [&](const auto& ring, float weight) {
			if (ring.size() == 1) {
				result.add(ring.begin()->second, weight);
				return;
			}
			auto right = ring.upper_bound(angle);
			if (right == ring.end()) {
				right = ring.begin();
			}
			auto left = std::prev(right == ring.begin() ? ring.end() : right);
			const float span = wrap(right->first - left->first);
			const float t = std::clamp(wrap(angle - left->first) / span, 0.f, 1.f);
			result.add(left->second, weight * (1.f - t));
			result.add(right->second, weight * t);
		};
		auto high = rings.upper_bound(elevation);
		if (high == rings.begin() || high == rings.end()) {
			sampleRing((high == rings.end() ? std::prev(high) : high)->second, 1.f);
		}
		else {
			auto low = std::prev(high);
			// Widely separated elevations can have very different silhouettes.
			// Limit their overlap to the middle third of the interval.
			float t = std::clamp(3.f * (elevation - low->first) / (high->first - low->first) - 1.f, 0.f, 1.f);
			t = t * t * (3.f - 2.f * t);
			sampleRing(low->second, 1.f - t);
			sampleRing(high->second, t);
		}
		return result;
	}
	constexpr float radians = std::numbers::pi_v<float> / 180.f;
	float jointAngle(const DirectionalAtlas& atlas, const ViewMix& mix, size_t joint) {
		const float base = atlas.views[mix.samples[0].index].bones[joint].angle;
		float angle = base;
		for (int i = 1; i < mix.count; ++i) {
			auto sample = mix.samples[i];
			angle += sample.weight * std::remainder(atlas.views[sample.index].bones[joint].angle - base, 360.f);
		}
		return angle;
	}
	struct Binding {
		int parent = -1;
		int yawControl = -1;
		int pitchControl = -1;
		float yaw = 0.f;
		float elevation = 0.f;
		float depth = 0.f;
		size_t view = 0;
		ViewMix mix {};
		bool smooth = false;
		float angle = 0.f;
	};
	struct Variant {
		std::unique_ptr<spine::RegionAttachment> attachment {};
		float depth = 0.f;
	};
	using Quad = std::array<MATH::Vector2f, 4>;
	MATH::Vector2f rotatePoint(float x, float y, float cosine, float sine) {
		return { cosine * x - sine * y, sine * x + cosine * y };
	}
	Quad cameraQuad(spine::RegionAttachment& image, float angle) {
		const float cosine = std::cos(angle * radians);
		const float sine = std::sin(angle * radians);
		const auto& offset = image.getOffset();
		Quad result {};
		for (size_t i = 0; i < result.size(); ++i) {
			result[i] = rotatePoint(offset[2 * i], offset[2 * i + 1], cosine, sine);
		}
		return result;
	}
	struct Part {
		size_t joint = 0;
		std::vector<Variant> variants {};
		std::vector<Quad> cameraQuads {};
	};
	void fitDominantImage(spine::RegionAttachment& image, const Part& part, const Binding& joint, float amount) {
		auto& dominant = *part.variants[joint.view].attachment;
		if (image.getRegion() != dominant.getRegion()) {
			image.setRegion(dominant.getRegion());
			image.setPath(dominant.getPath());
			image.getUVs() = dominant.getUVs();
		}
		// Interpolate trim corners in camera space, then return to the posed
		// joint's local space. Switching the UVs keeps the same quad and pivot.
		Quad corners {};
		for (int i = 0; i < joint.mix.count; ++i) {
			const auto sample = joint.mix.samples[i];
			const auto& quad = part.cameraQuads[sample.index];
			for (size_t k = 0; k < corners.size(); ++k) {
				corners[k].x += sample.weight * quad[k].x;
				corners[k].y += sample.weight * quad[k].y;
			}
		}
		const float cosine = std::cos(-joint.angle * radians);
		const float sine = std::sin(-joint.angle * radians);
		image.setRotation(-joint.angle);
		auto& offsets = image.getOffset();
		for (size_t i = 0; i < corners.size(); ++i) {
			const auto& original = part.cameraQuads[joint.view][i];
			const auto point = rotatePoint(std::lerp(corners[i].x, original.x, amount), std::lerp(corners[i].y, original.y, amount), cosine, sine);
			offsets[2 * i] = point.x;
			offsets[2 * i + 1] = point.y;
		}
	}

	size_t nearest(const Rings& rings, float yaw, float elevation) {
		size_t best = 0;
		float distance = std::numeric_limits<float>::infinity();
		yaw = wrap(yaw);
		for (const auto& [height, ring] : rings) {
			const float dy = elevation - height;
			if (dy * dy > distance) {
				continue;
			}
			auto right = ring.lower_bound(yaw);
			if (right == ring.end()) {
				right = ring.begin();
			}
			auto left = std::prev(right == ring.begin() ? ring.end() : right);
			for (auto it : { left, right }) {
				const float dx = std::remainder(yaw - it->first, 360.f);
				const float squared = dx * dx + dy * dy;
				if (squared < distance || (squared == distance && it->second < best)) {
					distance = squared;
					best = it->second;
				}
			}
		}
		return best;
	}
}

struct SpineProjection {
	// Keep SkeletonData and atlas regions alive until the render copy has been destroyed.
	std::shared_ptr<SpineController> owner {};
	spine::SkeletonData* data = nullptr;
	DirectionalAtlas atlas {};
	Rings rings {};
	std::vector<Binding> bindings {};
	std::vector<int> jointByBone {};
	std::vector<Part> parts {};
	std::vector<std::unique_ptr<spine::RegionAttachment>> sharpSlots {};
	std::vector<SpineSlotBlend> slotBlends {};
	std::unordered_map<spine::Attachment*, size_t> partByAttachment {};
	std::vector<float> depths {};
	std::vector<size_t> positions {};
	std::vector<spine::Slot*> ordered {};
	std::unique_ptr<SkeletonDrawable> drawable {};

	void load(const std::string& path, std::vector<SpineDirection>& directions);
	void pose(SpineDirectionalComponent& component, spine::Skeleton& source, spine::Skeleton& target);
	void slots(spine::Skeleton& source, spine::Skeleton& target);
};

void SpineProjection::load(const std::string& path, std::vector<SpineDirection>& directions) {
	auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getFile(path);
	require(bool(file), "cannot open directional atlas");
	atlas = DATA::readDescriptor<DirectionalAtlas>(nlohmann::json::parse(file->readStr()));
	require(atlas.version == 1 && atlas.width > 0 && atlas.height > 0 && !atlas.views.empty(), "invalid directional atlas");
	const auto& base = atlas.views.front();
	require(!base.bones.empty() && !base.parts.empty(), "missing joints or parts");
	auto boneIndex = [&](const std::string& name) {
		auto* bone = data->findBone(name.c_str());
		require(bone != nullptr, "unknown bone " + name);
		return static_cast<int>(bone->getIndex());
	};
	jointByBone.assign(data->getBones().size(), -1);
	bindings.resize(base.bones.size());
	for (size_t j = 0; j < base.bones.size(); ++j) {
		const auto& joint = base.bones[j];
		const int index = boneIndex(joint.name);
		const int parent = boneIndex(joint.parent);
		require(jointByBone[index] < 0 && data->getBones()[index]->getParent() == data->getBones()[parent],
			"duplicate or mismatched joint " + joint.name);
		jointByBone[index] = static_cast<int>(j);
		directions.push_back({ joint.name });
	}
	for (size_t j = 0; j < bindings.size(); ++j) {
		bindings[j].parent = jointByBone[boneIndex(base.bones[j].parent)];
	}
	for (const auto& control : atlas.controls) {
		const int joint = jointByBone[boneIndex(control.bone)];
		require(joint >= 0, "unknown controlled joint " + control.bone);
		auto& binding = bindings[joint];
		require(binding.yawControl < 0 && binding.pitchControl < 0, "duplicate controller for " + control.bone);
		binding.yawControl = control.yaw.empty() ? -1 : boneIndex(control.yaw);
		binding.pitchControl = control.pitch.empty() ? -1 : boneIndex(control.pitch);
	}
	std::unordered_map<std::string, std::unordered_map<std::string, size_t>> sources;
	parts.resize(base.parts.size());
	for (size_t i = 0; i < parts.size(); ++i) {
		const auto& image = base.parts[i];
		require(!image.source.empty() && sources[image.source].emplace(image.bone, i).second, "duplicate or empty source on bone " + image.bone);
		const int joint = jointByBone[boneIndex(image.bone)];
		require(joint >= 0, "unknown part joint " + image.bone);
		parts[i].joint = static_cast<size_t>(joint);
	}
	for (const auto& view : atlas.views) {
		require(view.bones.size() == bindings.size() && view.parts.size() == parts.size(), "incomplete view");
		require(std::isfinite(view.yaw) && std::abs(view.elevation) <= 90.f, "invalid view angle");
		rings[view.elevation].try_emplace(wrap(view.yaw), static_cast<size_t>(&view - atlas.views.data()));
		for (size_t j = 0; j < bindings.size(); ++j) {
			const auto& bone = view.bones[j];
			require(bone.name == base.bones[j].name && bone.parent == base.bones[j].parent && std::isfinite(bone.x) && std::isfinite(bone.y)
					&& std::isfinite(bone.angle) && std::isfinite(bone.depth),
				"invalid projection " + bone.name);
		}
		for (size_t i = 0; i < parts.size(); ++i) {
			const auto& image = view.parts[i];
			require(image.source == base.parts[i].source && image.bone == base.parts[i].bone && std::isfinite(image.x) && std::isfinite(image.y)
					&& std::isfinite(image.rotation) && std::isfinite(image.depth),
				"invalid part " + image.source);
			auto* region = owner->_atlas->findRegion(image.region.c_str());
			require(region != nullptr, "missing atlas region " + image.region);
			auto attachment = std::unique_ptr<spine::RegionAttachment>(new (__FILE__, __LINE__) spine::RegionAttachment(image.source.c_str()));
			attachment->setPath(image.region.c_str());
			attachment->setRegion(region);
			attachment->setWidth(atlas.width);
			attachment->setHeight(atlas.height);
			attachment->setX(image.x);
			attachment->setY(image.y);
			attachment->setRotation(image.rotation);
			attachment->updateRegion();
			parts[i].cameraQuads.push_back(cameraQuad(*attachment, view.bones[parts[i].joint].angle));
			parts[i].variants.push_back({ std::move(attachment), image.depth });
		}
	}
	// Resolve original image paths in every authored skin once. Unknown equipment passes through.
	require(atlas.textureBlend >= 0.f && atlas.textureBlend <= 1.f, "textureBlend outside [0, 1]");
	slotBlends.resize(data->getSlots().size(), { atlas.textureBlend, atlas.textureBlend, false });
	for (size_t i = 0; i < data->getSkins().size(); ++i) {
		auto entries = data->getSkins()[i]->getAttachments();
		while (entries.hasNext()) {
			auto& entry = entries.next();
			if (!entry._attachment->getRTTI().isExactly(spine::RegionAttachment::rtti)) {
				continue;
			}
			auto* original = static_cast<spine::RegionAttachment*>(entry._attachment);
			auto match = sources.find(original->getPath().buffer());
			if (match == sources.end()) {
				continue;
			}
			auto& bone = data->getSlots()[entry._slotIndex]->getBoneData();
			const auto binding = match->second.find(bone.getName().buffer());
			require(binding != match->second.end(), "wrong slot bone for " + match->first);
			partByAttachment.emplace(original, binding->second);
			slotBlends[entry._slotIndex].mapped = true;
		}
	}
	require(!partByAttachment.empty(), "no original Spine image paths match the directional atlas");
	depths.resize(data->getSlots().size());
	for (const auto& [name, amount] : atlas.slotTextureBlends) {
		auto* slot = data->findSlot(name.c_str());
		require(slot && slotBlends[slot->getIndex()].mapped, "unknown projected slot " + name);
		require(amount >= 0.f && amount <= 1.f, "texture blend outside [0, 1] for " + name);
		slotBlends[slot->getIndex()] = { amount, amount, true };
	}
	sharpSlots.resize(depths.size());
	for (size_t i = 0; i < sharpSlots.size(); ++i) {
		if (slotBlends[i].mapped) {
			sharpSlots[i].reset(new (__FILE__, __LINE__) spine::RegionAttachment(data->getSlots()[i]->getName()));
		}
	}
	positions.reserve(depths.size());
	ordered.reserve(depths.size());
	drawable = std::make_unique<SkeletonDrawable>(data);
	drawable->projections.resize(depths.size());
}

// The parent's view places the joint. The child's view orients the part at that
// joint. Subtract the reference projection so ordinary Spine keys remain deltas.
void SpineProjection::pose(SpineDirectionalComponent& component, spine::Skeleton& source, spine::Skeleton& target) {
	target.setPosition(source.getX(), source.getY());
	target.setScaleX(source.getScaleX());
	target.setScaleY(spine::Bone::isYDown() ? -source.getScaleY() : source.getScaleY());
	target.getColor().set(source.getColor());
	const auto& reference = atlas.views.front().bones;
	const auto camera = component.smoothViews ? interpolate(rings, component.viewYaw(), component.viewElevation()) : ViewMix {};
	auto controlAngle = [&](int index) {
		if (index < 0) {
			return 0.f;
		}
		auto* bone = source.getBones()[index];
		return bone->getRotation() - bone->getData().getRotation();
	};
	for (size_t i = 0; i < jointByBone.size(); ++i) {
		auto& input = *source.getBones()[i];
		auto& output = *target.getBones()[i];
		output.setActive(input.isActive());
		output.setInherit(input.getInherit());
		float x = input.getAX();
		float y = input.getAY();
		float rotation = input.getAppliedRotation();
		const int j = jointByBone[i];
		if (j >= 0) {
			auto& state = bindings[j];
			auto& local = component.directions()[j];
			const int parent = state.parent;
			const float yaw = (parent < 0 ? component.viewYaw() : bindings[parent].yaw) + local.yaw + controlAngle(state.yawControl);
			const float elevation
				= (parent < 0 ? component.viewElevation() : bindings[parent].elevation) + local.elevation + controlAngle(state.pitchControl);
			if (!state.mix.count || state.yaw != yaw || state.elevation != elevation || state.smooth != component.smoothViews) {
				state.yaw = yaw;
				state.elevation = elevation;
				state.smooth = component.smoothViews;
				if (parent >= 0 && bindings[parent].yaw == yaw && bindings[parent].elevation == elevation) {
					state.mix = bindings[parent].mix;
				}
				else if (state.smooth) {
					state.mix = interpolate(rings, yaw, elevation);
				}
				else {
					state.mix = {};
					state.mix.add(nearest(rings, yaw, elevation), 1.f);
				}
				state.view = state.mix.samples[state.mix.dominant].index;
				state.angle = jointAngle(atlas, state.mix, j);
			}
			const auto& view = atlas.views[state.view];
			local.selectedYaw = view.yaw;
			local.selectedElevation = view.elevation;
			// A top-level joint turns about its pivot. Only the camera moves that
			// pivot. For children, interpolate offsets in a common parent frame.
			const auto& anchors = parent >= 0 ? bindings[parent].mix : (component.smoothViews ? camera : state.mix);
			float dx = 0.f, dy = 0.f;
			state.depth = parent >= 0 ? bindings[parent].depth : 0.f;
			for (int i = 0; i < anchors.count; ++i) {
				auto sample = anchors.samples[i];
				const auto& bones = atlas.views[sample.index].bones;
				const auto& joint = bones[j];
				const float delta = parent >= 0 ? (bones[parent].angle - bindings[parent].angle) * radians : 0.f;
				if (delta == 0.f) {
					dx += sample.weight * joint.x;
					dy += sample.weight * joint.y;
				}
				else {
					const float c = std::cos(delta), s = std::sin(delta);
					dx += sample.weight * (c * joint.x - s * joint.y);
					dy += sample.weight * (s * joint.x + c * joint.y);
				}
				state.depth += sample.weight * (joint.depth - (parent >= 0 ? bones[parent].depth : 0.f));
			}
			x += dx - reference[j].x;
			y += dy - reference[j].y;
			rotation += local.rotation + state.angle - reference[j].angle;
			if (parent >= 0) {
				rotation -= bindings[parent].angle - reference[parent].angle;
			}
		}
		output.updateWorldTransform(x, y, rotation, input.getAScaleX(), input.getAScaleY(), input.getAShearX(), input.getAShearY());
	}
}

void SpineProjection::slots(spine::Skeleton& source, spine::Skeleton& target) {
	positions.clear();
	ordered.clear();
	bool setupOrder = true;
	for (size_t i = 0; i < depths.size(); ++i) {
		auto& input = *source.getDrawOrder()[i];
		const auto index = input.getData().getIndex();
		auto* output = target.getSlots()[index];
		target.getDrawOrder()[i] = output;
		setupOrder = setupOrder && static_cast<size_t>(index) == i;
		output->getColor().set(input.getColor());
		auto* attachment = input.getAttachment();
		auto& blend = drawable->projections[index];
		blend = {};
		if (auto it = partByAttachment.find(attachment); it != partByAttachment.end()) {
			auto& part = parts[it->second];
			const auto& joint = bindings[part.joint];
			auto& variant = part.variants[joint.view];
			auto* imageToDraw = variant.attachment.get();
			const float amount = std::clamp(slotBlends[index].amount, 0.f, 1.f);
			if (amount < 1.f && joint.mix.count > 1) {
				imageToDraw = sharpSlots[index].get();
				fitDominantImage(*imageToDraw, part, joint, amount);
			}
			imageToDraw->getColor().set(static_cast<spine::RegionAttachment*>(attachment)->getColor());
			attachment = imageToDraw;
			depths[index] = joint.depth;
			blend.angle = joint.angle;
			for (int k = 0; k < joint.mix.count; ++k) {
				auto sample = joint.mix.samples[k];
				auto& image = part.variants[sample.index];
				const bool dominant = sample.index == joint.view;
				if (amount > 0.f || dominant) {
					const float weight = sample.weight * amount + (dominant ? 1.f - amount : 0.f);
					blend.images[blend.count++] = { dominant ? imageToDraw : image.attachment.get(), weight };
				}
				depths[index] += sample.weight * (image.depth - atlas.views[sample.index].bones[part.joint].depth);
			}
			positions.push_back(i);
			ordered.push_back(output);
		}
		output->setAttachment(attachment);
		output->setSequenceIndex(input.getSequenceIndex());
		output->getDeform() = input.getDeform();
	}
	// Preserve explicitly reordered timelines and leave unmapped slots in place.
	if (setupOrder) {
		std::sort(ordered.begin(), ordered.end(), [&](spine::Slot* a, spine::Slot* b) {
			const int left = a->getData().getIndex();
			const int right = b->getData().getIndex();
			return depths[left] == depths[right] ? left < right : depths[left] < depths[right];
		});
		for (size_t i = 0; i < ordered.size(); ++i) {
			target.getDrawOrder()[positions[i]] = ordered[i];
		}
	}
}

SpineDirectionalComponent::SpineDirectionalComponent(UTILS::Ref<ECS::Object> owner)
	: SpineDirectionalComponent(owner, Descriptor {}) { }
SpineDirectionalComponent::SpineDirectionalComponent(UTILS::Ref<ECS::Object> owner, const Descriptor& descriptor)
	: ComponentBase(owner)
	, followCamera(descriptor.FollowCamera)
	, smoothViews(descriptor.SmoothViews)
	, yaw(descriptor.Yaw)
	, elevation(descriptor.Elevation)
	, mSettings(descriptor) {
	__NAME__ = "SpineDirectionalComponent";
	mSettings.Type = GetType<SpineDirectionalComponent>();
}
SpineDirectionalComponent::Descriptor SpineDirectionalComponent::getDescriptor() const {
	auto descriptor = mSettings;
	descriptor.Yaw = yaw;
	descriptor.Elevation = elevation;
	descriptor.FollowCamera = followCamera;
	descriptor.SmoothViews = smoothViews;
	return descriptor;
}
std::span<SpineDirection> SpineDirectionalComponent::directions() {
	return mDirections;
}
std::span<SpineSlotBlend> SpineDirectionalComponent::slotTextureBlends() {
	return mProjection && mProjection->drawable ? std::span<SpineSlotBlend>(mProjection->slotBlends) : std::span<SpineSlotBlend> {};
}
float SpineDirectionalComponent::viewYaw() const {
	return std::remainder(yaw + (followCamera ? mCameraYaw : 0.f), 360.f);
}
float SpineDirectionalComponent::viewElevation() const {
	return std::clamp(elevation + (followCamera ? mCameraElevation : 0.f), -90.f, 90.f);
}
MATH::Matrix4f SpineDirectionalComponent::prepareView(const MATH::Matrix4f& view, bool orthographic, bool worldSpace, const MATH::Matrix4f& model) {
	if (!followCamera || !enabled) {
		return model;
	}
	constexpr float degrees = 180.f / std::numbers::pi_v<float>;
	auto camera = MATH::Matrix4f::Inverse(view);
	const auto transform = obj->getTransform();
	const auto position = transform->getWorldPosition();
	const MATH::Vector3f back { camera(0, 2), camera(1, 2), camera(2, 2) };
	const MATH::Vector3f eye { camera(0, 3), camera(1, 3), camera(2, 3) };
	// A screen position is in pixels. Only the camera orientation has meaning there.
	auto direction = worldSpace && !orthographic ? eye - position : back;
	if (MATH::Vector3f::Dot(direction, direction) < 1e-10f) {
		direction = back;
	}
	const auto forward = transform->getWorldForward();
	const float heading = worldSpace ? std::atan2(forward.x, forward.z) : std::numbers::pi_v<float>;
	const float horizontal = std::hypot(direction.x, direction.z);
	if (horizontal > 1e-5f) {
		mCameraYaw = degrees * (std::atan2(direction.x, direction.z) - heading);
	}
	mCameraElevation = degrees * std::atan2(direction.y, horizontal);
	if (!worldSpace) {
		return model;
	}
	// Face the camera without changing the actor transform used to measure its heading.
	auto billboard = model;
	const auto scale = transform->getWorldScale();
	for (int row = 0; row < 3; ++row) {
		billboard(row, 0) = camera(row, 0) * scale.x;
		billboard(row, 1) = camera(row, 1) * scale.y;
	}
	return billboard;
}
bool SpineDirectionalComponent::bind(const std::shared_ptr<SpineController>& controller) {
	if (!controller || !controller->_drawable || !controller->_atlas || !controller->_skeletonData) {
		return false;
	}
	if (!mProjection || mProjection->owner != controller || mProjection->data != controller->_skeletonData) {
		mProjection = std::make_shared<SpineProjection>();
		mProjection->owner = controller;
		mProjection->data = controller->_skeletonData;
		mDirections.clear();
		try {
			mProjection->load(mSettings.Manifest, mDirections);
		} catch (const std::exception& error) {
			mDirections.clear();
			LOG_ERROR << "Spine directional atlas " << mSettings.Manifest << ": " << error.what();
		}
	}
	return bool(mProjection->drawable);
}
SkeletonDrawable* SpineDirectionalComponent::project(const std::shared_ptr<SpineController>& controller) {
	if (!enabled || !bind(controller)) {
		return controller ? controller->_drawable : nullptr;
	}
	auto& source = *controller->_drawable->getSkeleton();
	auto& drawable = *mProjection->drawable;
	auto& target = *drawable.getSkeleton();
	drawable.setUsePremultipliedAlpha(controller->_drawable->getUsePremultipliedAlpha());
	mProjection->pose(*this, source, target);
	mProjection->slots(source, target);
	return &drawable;
}
}
