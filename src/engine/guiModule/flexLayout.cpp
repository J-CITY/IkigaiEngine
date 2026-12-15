#include "flexLayout.h"
#include "gridLayout.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace IKIGAI::GUI {
namespace {
	bool nonnegative(float value) {
		return std::isfinite(value) && value >= 0;
	}
	bool automaticOrPositive(float value) {
		return value == -1 || nonnegative(value);
	}
	float limited(float value, float minimum, float maximum) {
		return std::clamp(value, minimum, maximum < 0 ? std::numeric_limits<float>::max() : maximum);
	}

	struct Element {
		float main = 0;
		float cross = 0;
		float minimum = 0;
		float maximum = -1;
		float grow = 0;
		float shrink = 0;
		bool frozen = false;
	};

	// Freeze items that hit a bound and redistribute the remainder only among the others.
	void distribute(std::span<Element> line, float space) {
		float free = space;
		for (const auto& e : line) {
			free -= e.main;
		}
		const bool grow = free > 0;
		auto weight = [grow](const Element& e) { return grow ? e.grow : e.shrink; };
		while (std::abs(free) > .0001f) {
			double total = 0;
			for (const auto& e : line) {
				if (!e.frozen) {
					total += weight(e);
				}
			}
			if (total == 0) {
				break;
			}
			bool froze = false;
			const float remaining = free;
			for (auto& e : line) {
				if (e.frozen) {
					continue;
				}
				const float proposed = e.main + remaining * static_cast<float>(weight(e) / total);
				const float bounded = limited(proposed, e.minimum, e.maximum);
				if (bounded != proposed) {
					free -= bounded - e.main;
					e.main = bounded;
					e.frozen = true;
					froze = true;
				}
			}
			if (!froze) {
				for (auto& e : line) {
					if (!e.frozen) {
						e.main += free * static_cast<float>(weight(e) / total);
					}
				}
				break;
			}
		}
	}
}

void FlexStyle::validate() const {
	if (Grid) {
		Grid->validate();
	}
	if (Direction < FlexDirection::Row || Direction > FlexDirection::Column || Align < FlexAlign::Start || Align > FlexAlign::Stretch
		|| Justify < FlexJustify::Start || Justify > FlexJustify::SpaceEvenly || !nonnegative(Gap) || !nonnegative(LineGap) || !nonnegative(Padding.x)
		|| !nonnegative(Padding.y) || !nonnegative(Padding.z) || !nonnegative(Padding.w)) {
		throw std::invalid_argument("Invalid flex direction, alignment, gap or padding");
	}
}
void FlexSizing::validate() const {
	if (ColumnSpan < 1 || RowSpan < 1 || ColumnSpan > MaxGridTracks || RowSpan > MaxGridTracks) {
		throw std::invalid_argument("Grid span outside supported range");
	}
	if (!automaticOrPositive(Size.x) || !automaticOrPositive(Size.y) || !automaticOrPositive(Basis) || !nonnegative(Min.x) || !nonnegative(Min.y)
		|| !automaticOrPositive(Max.x) || !automaticOrPositive(Max.y) || (Max.x >= 0 && Max.x < Min.x) || (Max.y >= 0 && Max.y < Min.y)
		|| !nonnegative(Grow) || !nonnegative(Shrink)) {
		throw std::invalid_argument("Invalid flex dimensions or weights");
	}
}

FlexResult solveFlex(MATH::Vector2f available, const FlexStyle& style, std::span<const FlexItem> items, const MeasureHeight& measureHeight) {
	if (style.Grid) {
		return solveGrid(available, style, items, measureHeight);
	}
	using MATH::Vector2f;
	const bool row = style.Direction == FlexDirection::Row;
	auto axes = [row](float main, float cross) { return row ? Vector2f { main, cross } : Vector2f { cross, main }; };
	const auto padding = style.Padding;
	const float width = std::max(0.f, available.x - padding.x - padding.z);
	const float height = available.y < 0 ? -1 : std::max(0.f, available.y - padding.y - padding.w);
	const float mainLimit = row ? width : height;
	const float crossLimit = row ? height : width;
	const bool wrap = style.Wrap && mainLimit >= 0;
	std::vector<Element> elements;
	elements.reserve(items.size());
	for (size_t i = 0; i < items.size(); ++i) {
		const auto& item = items[i];
		const auto& s = item.sizing;
		float w = s.Size.x < 0 ? item.intrinsic.x : s.Size.x;
		float h = s.Size.y < 0 ? item.intrinsic.y : s.Size.y;
		if (!row) {
			if (s.Size.x < 0) {
				w = style.Align == FlexAlign::Stretch && !wrap ? width : std::min(width, w);
			}
			w = limited(w, s.Min.x, s.Max.x);
			if (measureHeight && s.Size.y < 0 && s.Basis < 0) {
				h = measureHeight(i, w);
			}
		}
		const float base = s.Basis < 0 ? (row ? w : h) : s.Basis;
		const float minimum = row ? s.Min.x : s.Min.y;
		const float maximum = row ? s.Max.x : s.Max.y;
		elements.push_back({ limited(base, minimum, maximum), row ? h : w, minimum, maximum, s.Grow, s.Shrink * base });
	}

	FlexResult result;
	result.boxes.resize(items.size());
	float crossCursor = 0;
	float maxMain = 0;
	for (size_t start = 0; start < items.size();) {
		size_t end = start + 1;
		float used = elements[start].main;
		while (end < items.size()) {
			const float next = used + style.Gap + elements[end].main;
			if (wrap && next > mainLimit) {
				break;
			}
			used = next;
			++end;
		}
		auto line = std::span(elements).subspan(start, end - start);
		const float count = static_cast<float>(line.size());
		const float gaps = style.Gap * (count - 1);
		if (mainLimit >= 0) {
			distribute(line, mainLimit - gaps);
		}

		used = gaps;
		float band = !wrap && crossLimit >= 0 ? crossLimit : 0;
		for (size_t i = start; i < end; ++i) {
			auto& e = elements[i];
			const auto& s = items[i].sizing;
			if (row) {
				if (measureHeight && s.Size.y < 0) {
					e.cross = measureHeight(i, e.main);
				}
				e.cross = limited(e.cross, s.Min.y, s.Max.y);
			}
			used += e.main;
			if (wrap || crossLimit < 0) {
				band = std::max(band, e.cross);
			}
		}
		const float spare = std::max(0.f, mainLimit - used);
		float cursor = 0;
		float gap = style.Gap;
		switch (style.Justify) {
		case FlexJustify::Center:
			cursor = spare * .5f;
			break;
		case FlexJustify::End:
			cursor = spare;
			break;
		case FlexJustify::SpaceBetween:
			if (count > 1) {
				gap += spare / (count - 1);
			}
			break;
		case FlexJustify::SpaceAround:
			gap += spare / count;
			cursor = spare / (2 * count);
			break;
		case FlexJustify::SpaceEvenly:
			cursor = spare / (count + 1);
			gap += cursor;
			break;
		case FlexJustify::Start:
			break;
		}
		for (size_t i = start; i < end; ++i) {
			auto& e = elements[i];
			const auto& s = items[i].sizing;
			if (style.Align == FlexAlign::Stretch && (row ? s.Size.y : s.Size.x) < 0) {
				e.cross = row ? limited(band, s.Min.y, s.Max.y) : limited(band, s.Min.x, s.Max.x);
			}
			const float extra = std::max(0.f, band - e.cross);
			const float shift = style.Align == FlexAlign::End ? extra : style.Align == FlexAlign::Center ? extra * .5f : 0;
			auto& box = result.boxes[i];
			box.position = axes(cursor, crossCursor + shift) + Vector2f { padding.x, padding.y };
			box.size = axes(e.main, e.cross);
			result.content.x = std::max(result.content.x, box.position.x + box.size.x);
			result.content.y = std::max(result.content.y, box.position.y + box.size.y);
			cursor += e.main + gap;
		}
		maxMain = std::max(maxMain, used);
		crossCursor += band;
		start = end;
		if (start < items.size()) {
			crossCursor += style.LineGap;
		}
	}
	const auto extent = axes(maxMain, crossCursor);
	result.content.x = std::max(result.content.x, extent.x + padding.x) + padding.z;
	result.content.y = std::max(result.content.y, extent.y + padding.y) + padding.w;
	result.size = { available.x, available.y < 0 ? result.content.y : available.y };
	return result;
}
}
