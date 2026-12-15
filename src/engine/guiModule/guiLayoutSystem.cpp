#include "guiLayoutSystem.h"

#include "coreModule/gui/components/flexItemComponent.h"
#include "coreModule/gui/components/flexLayoutComponent.h"
#include "coreModule/gui/components/guiStyleComponent.h"
#include "coreModule/gui/components/spriteComponent.h"
#include "coreModule/gui/components/vectorComponents.h"
#include "guiGeometry.h"
#include "resourceModule/fontManager.h"
#include "resourceModule/serviceManager.h"
#include "sceneModule/sceneManager.h"
#include "windowModule/inputManager/inputManager.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace IKIGAI::ECS {
namespace {
	MATH::Vector2f layoutElementSize(const Object& object) {
		if (auto flex = object.getComponent<FlexLayoutComponent>(); flex && flex->arranged) {
			return flex->viewportSize;
		}
		if (const auto layout = object.getComponent<LayoutComponent>()) {
			if (layout->mContentSize.x > 0.0f || layout->mContentSize.y > 0.0f) {
				return layout->mContentSize;
			}
		}
		const auto& size = object.getTransform()->getTransform().getLocalSize();
		if (size.x > 0.0f || size.y > 0.0f) {
			return size;
		}
		if (const auto interaction = object.getComponent<InteractionComponent>()) {
			return { interaction->mWidth, interaction->mHeight };
		}
		if (const auto scroll = object.getComponent<ScrollComponent>()) {
			return { scroll->mWidth, scroll->mHeight };
		}
		if (const auto shape = object.getComponent<VectorShapeComponent>()) {
			return shape->Size;
		}
		return { 0.0f, 0.0f };
	}

	int objectDepth(const Object& object) {
		int depth = 0;
		for (auto parent = object.getParent(); parent; parent = parent->getParent()) {
			++depth;
		}
		return depth;
	}

	std::size_t hashCombine(std::size_t seed, std::size_t value) {
		return seed ^ (value + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2));
	}

	std::size_t layoutSignature(Object& object, const LayoutComponent& layout) {
		std::size_t signature = std::hash<int> {}(static_cast<int>(layout.mType));
		signature = hashCombine(signature, std::hash<int> {}(static_cast<int>(layout.mAlignment)));
		signature = hashCombine(signature, std::hash<float> {}(layout.mHorizontalOffset));
		signature = hashCombine(signature, std::hash<float> {}(layout.mVerticalOffset));

		const auto children = object.getChildren();
		signature = hashCombine(signature, children.size());
		for (const auto& child : children) {
			if (!child || !child->getIsVisible()) {
				continue;
			}
			const auto childSize = layoutElementSize(*child);
			signature = hashCombine(signature, std::hash<float> {}(childSize.x));
			signature = hashCombine(signature, std::hash<float> {}(childSize.y));
		}
		return signature;
	}

	float crossOffset(LayoutComponent::Alignment alignment, float band, float element) {
		switch (alignment) {
		case LayoutComponent::Alignment::CENTER:
			return (band - element) * 0.5f;
		case LayoutComponent::Alignment::END:
			return band - element;
		case LayoutComponent::Alignment::START:
		default:
			return 0.0f;
		}
	}

	MATH::Vector2f measureLayout(Object& object, LayoutComponent& layout) {
		float mainExtent = 0.0f;
		float crossExtent = 0.0f;
		int visibleChildren = 0;

		for (const auto& child : object.getChildren()) {
			if (!child || !child->getIsVisible()) {
				continue;
			}
			const auto childSize = layoutElementSize(*child);
			if (layout.mType == LayoutComponent::Type::HORIZONTAL) {
				mainExtent += childSize.x;
				crossExtent = std::max(crossExtent, childSize.y);
			}
			else {
				mainExtent += childSize.y;
				crossExtent = std::max(crossExtent, childSize.x);
			}
			++visibleChildren;
		}

		if (visibleChildren > 1) {
			const float gap = layout.mType == LayoutComponent::Type::HORIZONTAL ? layout.mHorizontalOffset : layout.mVerticalOffset;
			mainExtent += gap * static_cast<float>(visibleChildren - 1);
		}

		if (layout.mType == LayoutComponent::Type::HORIZONTAL) {
			return { mainExtent, crossExtent };
		}
		return { crossExtent, mainExtent };
	}

	void positionLayout(Object& object, LayoutComponent& layout, const MATH::Vector2f& contentSize) {
		float cursorMain = 0.0f;
		const float gap = layout.mType == LayoutComponent::Type::HORIZONTAL ? layout.mHorizontalOffset : layout.mVerticalOffset;
		const float crossShift = layout.mType == LayoutComponent::Type::HORIZONTAL ? layout.mVerticalOffset : layout.mHorizontalOffset;
		const float crossBand = layout.mType == LayoutComponent::Type::HORIZONTAL ? contentSize.y : contentSize.x;
		bool first = true;

		for (const auto& child : object.getChildren()) {
			if (!child || !child->getIsVisible()) {
				continue;
			}
			if (!first) {
				cursorMain += gap;
			}
			first = false;

			const auto childSize = layoutElementSize(*child);
			const float crossPos
				= crossOffset(layout.mAlignment, crossBand, layout.mType == LayoutComponent::Type::HORIZONTAL ? childSize.y : childSize.x)
				+ crossShift;

			MATH::Vector3f localPos {};
			if (layout.mType == LayoutComponent::Type::HORIZONTAL) {
				localPos = { cursorMain, crossPos, 0.0f };
				cursorMain += childSize.x;
			}
			else {
				localPos = { crossPos, cursorMain, 0.0f };
				cursorMain += childSize.y;
			}
			auto& transform = child->getTransform()->getTransform();
			if (transform.getLocalPosition() != localPos) {
				transform.setLocalPosition(localPos);
			}
		}
	}

	MATH::Vector2f textSize(FlexLayoutComponent& layout, const Object& object, const SdfTextComponent& text, float width) {
		if (!RESOURCES::ServiceManager::Check<RESOURCES::FontLoader>()) {
			return layoutElementSize(object);
		}
		try {
			auto font = RESOURCES::ServiceManager::Get<RESOURCES::FontLoader>().loadResource(text.Font);
			if (!font) {
				return {};
			}
			auto& cached = layout.textMetrics[object.getID()];
			VECTOR::TextOptions options;
			options.size = GuiStyleComponent::textSize(object, text.Size);
			const auto signature = hashCombine(text.configurationHash(), std::hash<float> {}(options.size));
			options.letterSpacing = text.LetterSpacing;
			options.lineSpacing = text.LineSpacing;
			if (cached.signature != signature || cached.revision != font->revision()) {
				options.wrapWidth = text.WrapWidth;
				const auto size = VECTOR::measureText(*font, text.displayText(), options);
				cached = { signature, font->revision(), { size.x, size.y } };
			}
			if (width < 0 || width == cached.natural.x) {
				return cached.natural;
			}
			if (cached.width != width) {
				options.wrapWidth = width;
				cached.height = width > 0 ? VECTOR::measureText(*font, text.displayText(), options).y : 0;
				cached.width = width;
			}
			return { width, cached.height };
		} catch (const std::exception&) {
			// VectorRenderer reports invalid font assets and keeps the last valid mesh.
			return layoutElementSize(object);
		}
	}

	void arrangeFlex(FlexLayoutComponent& layout, MATH::Vector2f available) {
		if (layout.arranged && layout.viewportSize == available) {
			return;
		}
		const auto& insets = layout.settings().Insets;
		const float innerWidth = std::max(0.f, available.x - insets.x - insets.z);
		auto style = layout.styleFor(innerWidth);
		layout.grid = style.Grid.has_value();
		if (auto themed = layout.obj->getComponent<GuiStyleComponent>()) {
			if (const auto* rule = themed->rule()) {
				style.Padding = rule->Padding.value_or(style.Padding);
				style.Gap = rule->Gap.value_or(style.Gap);
			}
		}
		style.Padding += insets;
		std::vector<const Object*> children;
		std::vector<GUI::FlexItem> items;
		for (const auto& child : layout.obj->getChildren()) {
			if (!child || !child->getIsVisible()) {
				continue;
			}
			GUI::FlexItem item {};
			if (auto spec = child->getComponent<FlexItemComponent>()) {
				item.sizing = spec->sizing();
			}
			if (auto nested = child->getComponent<FlexLayoutComponent>()) {
				const auto& size = nested->settings().Size;
				if (item.sizing.Size.x < 0) {
					item.sizing.Size.x = size.x;
				}
				if (item.sizing.Size.y < 0) {
					item.sizing.Size.y = size.y;
				}
				item.intrinsic.x = layout.grid ? 0.f : std::max(0.f, available.x - style.Padding.x - style.Padding.z);
			}
			else if (auto text = child->getComponent<SdfTextComponent>()) {
				item.intrinsic = textSize(layout, *child, *text, -1);
			}
			else if (auto shape = child->getComponent<VectorShapeComponent>()) {
				item.intrinsic = shape->Size;
			}
			else if (auto clip = child->getComponent<ClipComponent>()) {
				item.intrinsic = { clip->mWidth, clip->mHeight };
			}
			else {
				item.intrinsic = layoutElementSize(*child);
			}
			children.push_back(child.get());
			items.push_back(item);
		}
		auto solved = GUI::solveFlex(available, style, items, [&](size_t index, float width) {
			const auto& child = *children[index];
			if (auto nested = child.getComponent<FlexLayoutComponent>()) {
				// A second pass may stretch the child. Reuse its unconstrained height at this width.
				if (nested->measuredWidth != width) {
					arrangeFlex(*nested, { width, -1 });
					nested->measuredWidth = width;
					nested->measuredHeight = nested->viewportSize.y;
				}
				return nested->measuredHeight;
			}
			if (auto text = child.getComponent<SdfTextComponent>()) {
				return textSize(layout, child, *text, width).y;
			}
			return items[index].intrinsic.y;
		});
		layout.viewportSize = solved.size;
		layout.contentSize = solved.content;
		layout.boxes.clear();
		for (size_t i = 0; i < children.size(); ++i) {
			layout.boxes.emplace(children[i]->getID(), solved.boxes[i]);
			if (auto nested = children[i]->getComponent<FlexLayoutComponent>()) {
				arrangeFlex(*nested, solved.boxes[i].size);
			}
		}
		std::erase_if(layout.textMetrics, [&](const auto& entry) { return !layout.boxes.contains(entry.first); });
		layout.arranged = true;
	}

	void updateFlex(World& world) {
		auto& layouts = world.getComponentManager()->getComponentsArray<FlexLayoutComponent>();
		struct Root {
			FlexLayoutComponent* layout = nullptr;
			int depth = 0;
		};
		std::vector<Root> roots;
		for (auto& layout : layouts) {
			layout.arranged = false;
			layout.measuredWidth = -1;
			const auto& object = layout.getObject();
			const auto parent = object.getParent();
			if (object.getIsVisible() && (!parent || !parent->getComponent<FlexLayoutComponent>())) {
				roots.push_back({ &layout, objectDepth(object) });
			}
		}
		if (roots.empty()) {
			return;
		}
		// A scroll viewport between two flex trees gets its size from the outer tree.
		std::sort(roots.begin(), roots.end(), [](const Root& a, const Root& b) { return a.depth < b.depth; });
		MATH::Vector2f pixels {};
		if (RESOURCES::ServiceManager::Check<INPUT_SYSTEM::InputManager>()) {
			const auto size = RESOURCES::ServiceManager::Get<INPUT_SYSTEM::InputManager>().getGamePixelSize();
			pixels = { float(size.x), float(size.y) };
		}
		for (const auto& root : roots) {
			auto& layout = *root.layout;
			const auto& object = layout.getObject();
			const auto parent = object.getParent();
			const auto canvas = GUI::canvasGeometry(object);
			auto available = pixels / canvas.dpi;
			if (parent) {
				if (auto clip = parent->getComponent<ClipComponent>()) {
					available = GUI::layoutSize(*parent).value_or(MATH::Vector2f(clip->mWidth, clip->mHeight));
				}
			}
			const auto& config = layout.settings();
			auto size = config.Size;
			if (size.x < 0) {
				size.x = available.x;
			}
			if (size.y < 0 && config.FillHeight) {
				size.y = available.y;
			}
			arrangeFlex(layout, size);
		}
	}
}

GuiLayoutSystem::GuiLayoutSystem() {
	mName = "GuiLayoutSystem";
	setPhases({ SystemPhase::Update });
	mPriority = 5;
	mExclusiveBatch = true;
	auto cm = RESOURCES::ServiceManager::Get<ECS::World>().getComponentManager();
	mReads.insert(cm->getComponentType<LayoutComponent>());
	mWrites.insert(cm->getComponentType<LayoutComponent>());
	mWrites.insert(cm->getComponentType<FlexLayoutComponent>());
	mReads.insert(cm->getComponentType<FlexItemComponent>());
}

void GuiLayoutSystem::onUpdate(World& world, CommandBuffer& cb, std::chrono::duration<double> dt) {
	(void)cb;
	(void)dt;
	updateFlex(world);

	struct Entry {
		LayoutComponent* layout = nullptr;
		Object* object = nullptr;
		int depth = 0;
	};

	std::vector<Entry> entries;
	for (auto& layout : world.getComponentManager()->getComponentsArray<LayoutComponent>()) {
		auto& object = const_cast<Object&>(layout.getObject());
		if (!object.getIsVisible() || object.getComponent<FlexLayoutComponent>()) {
			continue;
		}
		entries.push_back({ &layout, &object, objectDepth(object) });
	}

	if (entries.empty()) {
		return;
	}

	std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.depth > b.depth; });
	for (auto& entry : entries) {
		const auto signature = layoutSignature(*entry.object, *entry.layout);
		if (!entry.layout->mDirty && signature == entry.layout->mLastSignature) {
			continue;
		}
		entry.layout->mContentSize = measureLayout(*entry.object, *entry.layout);
		entry.layout->mLastSignature = signature;
		entry.layout->mDirty = false;
	}

	std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.depth < b.depth; });
	for (auto& entry : entries) {
		const auto signature = layoutSignature(*entry.object, *entry.layout);
		if (signature != entry.layout->mLastSignature) {
			entry.layout->mContentSize = measureLayout(*entry.object, *entry.layout);
			entry.layout->mLastSignature = signature;
		}
		positionLayout(*entry.object, *entry.layout, entry.layout->mContentSize);
	}
}
}
