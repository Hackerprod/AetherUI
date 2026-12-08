#pragma once

#include <cstdint>
#include <vector>

// TABLES T2: engine-independent port of Blink's table column algorithm (LayoutNG):
//   third_party/blink/renderer/core/layout/table/table_layout_algorithm_types.cc  (cell / column constraints, Encompass)
//   third_party/blink/renderer/core/layout/table/table_layout_utils.cc            (distribution, colspan, grid min/max, fixed)
//   third_party/blink/renderer/core/layout/table/table_layout_algorithm.cc        (undistributable space, column locations)
// All inline sizes are Blink LayoutUnit values (int32 raw, 1/64 px): the arithmetic (truncating MulDiv, "the rounding deficit goes
// to the last column") is the same integer arithmetic, so column widths land on the same 1/64 grid as Chrome.
namespace table_lu {
using unit = int32_t;
constexpr int kShift = 6;
constexpr unit kOne = 1 << kShift;
// LayoutUnit(float): truncation toward zero (layout_unit.h, saturated_cast(value * 64)).
inline unit from_float(float v) { return static_cast<unit>(v * static_cast<float>(kOne)); }
// LayoutUnit::FromFloatCeil, used for intrinsic widths so that a column never wraps its own content by a rounding step.
unit from_float_ceil(float v);
inline float to_float(unit v) { return static_cast<float>(v) / static_cast<float>(kOne); }
}

// Blink TableTypes::CellInlineConstraint (table_layout_algorithm_types.h:30).
struct table_cell_constraint_s {
    table_lu::unit min = 0;
    table_lu::unit max = 0;
    bool has_percent = false;
    float percent = 0.f;                      // 100% is 100.0f
    table_lu::unit percent_border_padding = 0;
    bool is_constrained = false;              // the cell has a specified (px) inline size
};
// A cell that spans several columns (TableTypes::ColspanCell).
struct table_colspan_cell_s {
    table_cell_constraint_s constraint;
    uint32_t start_column = 0;
    uint32_t span = 1;
};
// Blink TableTypes::Column (table_layout_algorithm_types.h:60). min/max are optional until a cell encompasses them.
struct table_column_s {
    bool has_min = false, has_max = false;
    table_lu::unit min = 0, max = 0;
    bool has_percent = false;
    float percent = 0.f;
    table_lu::unit percent_border_padding = 0;
    bool is_constrained = false;
    bool is_collapsed = false;
    bool is_table_fixed = false;
    bool is_mergeable = false;
    bool is_fixed() const { return is_constrained && !has_percent && has_max; }
};

// TableTypes::CellInlineConstraint::Encompass: merges the constraint of another cell that starts in the same column.
void table_cell_encompass(table_cell_constraint_s& self, const table_cell_constraint_s& other);

// Cell constraint inputs of one grid: `cells[c]` is the constraint of the cell(s) that START in column c and span one column
// (has_value == false when no such cell exists), `colspan_cells` are the others.
struct table_cell_slot_s { bool present = false; table_cell_constraint_s constraint; };

// table_layout_utils.cc:84 ApplyCellConstraintsToColumnConstraints (with no <col>/<colgroup> input): builds the columns from
// the encompassed single-column cells, distributes the colspan cells and clamps the percentages.
std::vector<table_column_s> table_build_columns(const std::vector<table_cell_slot_s>& cells,
                                                std::vector<table_colspan_cell_s> colspan_cells,
                                                table_lu::unit inline_border_spacing, bool is_fixed_layout);

// table_layout_utils.cc:466 DistributeInlineSizeToComputedInlineSizeAuto (CSS Tables 3 width distribution, five guesses).
// `columns` is the full list; the result has one entry per column (mergeable columns get 0).
std::vector<table_lu::unit> table_distribute_auto(table_lu::unit target, const std::vector<table_column_s>& columns,
                                                  bool treat_target_size_as_constrained);
// table_layout_utils.cc:779 SynchronizeAssignableTableInlineSizeAndColumnsFixed.
std::vector<table_lu::unit> table_distribute_fixed(table_lu::unit target, const std::vector<table_column_s>& columns);
// table_layout_utils.cc:1790 SynchronizeAssignableTableInlineSizeAndColumns.
std::vector<table_lu::unit> table_synchronize_columns(table_lu::unit assignable, bool is_fixed_layout,
                                                      const std::vector<table_column_s>& columns);

struct table_min_max_s { table_lu::unit min = 0, max = 0; };
// table_layout_algorithm.cc:203 ComputeUndistributableTableSpace: table border+padding + (non-mergeable columns + 1) spacings.
table_lu::unit table_undistributable_space(const std::vector<table_column_s>& columns, table_lu::unit inline_table_border_padding,
                                           table_lu::unit inline_border_spacing);
// table_layout_utils.cc:1746 ComputeGridInlineMinMax (GRIDMIN / GRIDMAX, undistributable space included).
table_min_max_s table_grid_min_max(const std::vector<table_column_s>& columns, table_lu::unit undistributable_space,
                                   bool is_fixed_layout, bool allow_column_percentages, bool width_is_max_content = false);

struct table_column_location_s { table_lu::unit offset = 0, size = 0; bool is_collapsed = false; };
// table_layout_algorithm.cc:306 ComputeLocationsFromColumns (shrink_collapsed = false).
std::vector<table_column_location_s> table_column_locations(const std::vector<table_column_s>& columns,
                                                            const std::vector<table_lu::unit>& sizes,
                                                            table_lu::unit inline_border_spacing);

// ---- block axis -------------------------------------------------------------------------------------------------------
// table_layout_utils.cc:1130 DistributeExcessBlockSizeToRows restricted to the rowspan case (is_rowspan_distribution = true,
// indefinite percentage resolution): the rows [start, start + count) grow so that they (plus the inner spacings) reach `desired`.
struct table_row_block_s { table_lu::unit size = 0; bool is_constrained = false; bool has_rowspan_start = false; };
void table_distribute_rowspan(std::vector<table_row_block_s>& rows, size_t start, size_t count, table_lu::unit desired,
                              table_lu::unit block_border_spacing);

// ---- the phase-1 contract kept for the unit test of the width distribution -----------------------------------------------
struct aether_table_column_contribution_s {
    float min_content = 0.f;
    float max_content = 0.f;
};

// Distributes `available_width` to unspanned, unconstrained, percentage-free automatic columns with the Blink algorithm above
// (this is NOT a separate legacy path: it builds the same table_column_s list and calls table_distribute_auto).
std::vector<float> aether_resolve_auto_table_columns(
    const std::vector<aether_table_column_contribution_s>& columns,
    float available_width);
