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

// ---- T3a: table-cell vertical alignment (block axis) ---------------------------------------------------------------------------
// block_layout_algorithm_utils.cc:30 ComputeContentAlignment (table cell branch) / :176 ComputeContentAlignmentForTableCell.
enum class table_cell_alignment_e { start, baseline, safe_center, safe_end };
// `valign_kind` is a valign_kind_e (css/valign_style.h): top -> start, middle -> safe center, bottom -> safe end, everything else
// (baseline, sub, super, text-top, text-bottom, <length>, <percentage>) -> baseline.
table_cell_alignment_e table_cell_alignment(int32_t valign_kind);
// table_layout_utils.cc:1578 FinalizeTableCellLayout: how far the in-flow content of a cell moves down. `free_space` = allocated border
// box height - natural (intrinsic) border box height. Safe alignments clamp a negative free space to 0; the centre is the RAW
// LayoutUnit divided by two (truncating on the 1/64 grid). Baseline: row baseline - cell baseline (no clamping).
table_lu::unit table_cell_shift(table_cell_alignment_e alignment, table_lu::unit free_space, table_lu::unit row_baseline,
                                table_lu::unit cell_baseline);
// table_layout_utils.cc:1683 RowBaselineTabulator. `baseline_aligned` cells that have descendants feed the ascent/descent (a
// baseline cell always HAS a first baseline: its end content edge when there is no line box, FinalizeTableCellLayout :1618); every
// cell that arrives while no ascent exists yet feeds the fallback descent (any alignment, childless cells included).
struct row_baseline_tabulator_s {
    bool has_ascent = false, has_descent = false, has_fallback = false;
    table_lu::unit ascent = 0, descent = 0, fallback_descent = 0;
    // `baseline` is relative to the cell border box top; `block_size` is the NATURAL (measure pass) border box height;
    // `border_padding_end` = padding-bottom + border-bottom (scrollbar bar excluded, as Fragment.Padding()/Borders()).
    void process(bool baseline_aligned, bool has_descendants, table_lu::unit baseline, table_lu::unit block_size,
                 bool rowspanned, table_lu::unit border_padding_end);
    table_lu::unit row_size(table_lu::unit max_cell_block_size) const;       // ComputeRowBlockSize
    table_lu::unit baseline(table_lu::unit row_block_size) const;            // ComputeBaseline
};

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
