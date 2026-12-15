#pragma once
#include "mathModule/math.h"
#include <functional>
#include <optional>
#include <serdepp/attribute/default.hpp>
#include <serdepp/serde.hpp>
#include <span>
#include <vector>

namespace IKIGAI::GUI {
enum class FlexDirection { Row, Column };
enum class FlexAlign { Start, Center, End, Stretch };
enum class FlexJustify { Start, Center, End, SpaceBetween, SpaceAround, SpaceEvenly };

enum class GridUnit { Fixed, Auto, Fraction };
struct GridTrack {
	GridUnit Unit = GridUnit::Fraction;
	float Value = 1;
	template <class Context> static auto serde(Context& context, GridTrack& value) {
		serde::serde_struct(context, value).field(&GridTrack::Unit, "Unit").field(&GridTrack::Value, "Value", serde::attribute::default_ { 1.f });
	}
};
struct GridStyle {
	std::vector<GridTrack> Columns {};
	float MinColumnWidth = 120;
	float MinRowHeight = 0;
	void validate() const;
	template <class Context> static auto serde(Context& context, GridStyle& value) {
		using serde::attribute::default_;
		serde::serde_struct(context, value)
			.field(&GridStyle::Columns, "Columns", default_ { std::vector<GridTrack> {} })
			.field(&GridStyle::MinColumnWidth, "MinColumnWidth", default_ { 120.f })
			.field(&GridStyle::MinRowHeight, "MinRowHeight", default_ { 0.f });
	}
};

struct FlexStyle {
	FlexDirection Direction = FlexDirection::Row;
	FlexAlign Align = FlexAlign::Start;
	FlexJustify Justify = FlexJustify::Start;
	bool Wrap = false;
	float Gap = 0;
	float LineGap = 0;
	MATH::Vector4f Padding { 0, 0, 0, 0 }; // left, top, right, bottom
	std::optional<GridStyle> Grid {};

	void validate() const;
	template <class Context> static auto serde(Context& context, FlexStyle& value) {
		using serde::attribute::default_;
		serde::serde_struct(context, value)
			.field(&FlexStyle::Direction, "Direction", default_ { FlexDirection::Row })
			.field(&FlexStyle::Align, "Align", default_ { FlexAlign::Start })
			.field(&FlexStyle::Justify, "Justify", default_ { FlexJustify::Start })
			.field(&FlexStyle::Wrap, "Wrap", default_ { false })
			.field(&FlexStyle::Gap, "Gap", default_ { 0.f })
			.field(&FlexStyle::LineGap, "LineGap", default_ { 0.f })
			.field(&FlexStyle::Padding, "Padding", default_ { MATH::Vector4f(0, 0, 0, 0) })
			.field(&FlexStyle::Grid, "Grid");
	}
};

struct FlexSizing {
	MATH::Vector2f Size { -1, -1 };
	MATH::Vector2f Min { 0, 0 };
	MATH::Vector2f Max { -1, -1 };
	float Basis = -1;
	float Grow = 0;
	float Shrink = 1;
	int ColumnSpan = 1;
	int RowSpan = 1;
	void validate() const;
	template <class Context> static auto serde(Context& context, FlexSizing& value) {
		using serde::attribute::default_;
		serde::serde_struct(context, value)
			.field(&FlexSizing::Size, "Size", default_ { MATH::Vector2f(-1, -1) })
			.field(&FlexSizing::Min, "Min", default_ { MATH::Vector2f(0, 0) })
			.field(&FlexSizing::Max, "Max", default_ { MATH::Vector2f(-1, -1) })
			.field(&FlexSizing::Basis, "Basis", default_ { -1.f })
			.field(&FlexSizing::Grow, "Grow", default_ { 0.f })
			.field(&FlexSizing::Shrink, "Shrink", default_ { 1.f })
			.field(&FlexSizing::ColumnSpan, "ColumnSpan", default_ { 1 })
			.field(&FlexSizing::RowSpan, "RowSpan", default_ { 1 });
	}
};

struct FlexItem {
	MATH::Vector2f intrinsic {};
	FlexSizing sizing {};
};
struct FlexBox {
	MATH::Vector2f position {};
	MATH::Vector2f size {};
};
struct FlexResult {
	MATH::Vector2f size {};
	MATH::Vector2f content {};
	std::vector<FlexBox> boxes {};
};
// A negative container height sizes to content. Text and nested layouts reflow at their allocated width.
using MeasureHeight = std::function<float(size_t index, float width)>;
FlexResult solveFlex(MATH::Vector2f available, const FlexStyle& style, std::span<const FlexItem> items, const MeasureHeight& measureHeight = {});
}
