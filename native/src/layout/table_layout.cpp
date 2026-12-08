#include "table_layout.h"
#include "../css/valign_style.h"

#include <algorithm>
#include <cmath>
#include <limits>

// See table_layout.h for the Blink sources. `lu` arithmetic below is LayoutUnit (int32 raw, 1/64) arithmetic.
namespace {
using table_lu::unit;
using column_list = std::vector<table_column_s>;

constexpr size_t kNone = static_cast<size_t>(-1);
constexpr unit kTableMaxInlineSize = 1000000 * table_lu::kOne;   // TableTypes::kTableMaxInlineSize

// LayoutUnit::MulDiv (layout_unit.h:602): raw * raw / raw in 64 bits, truncated toward zero.
unit mul_div(unit value, unit multiplier, unit divisor) {
    if (divisor == 0) return 0;
    return static_cast<unit>(static_cast<int64_t>(value) * multiplier / divisor);
}
unit clamp_negative_to_zero(unit v) { return v < 0 ? 0 : v; }

// TableTypes::Column::ResolvePercentInlineSize (table_layout_algorithm_types.h:112).
unit resolve_percent(const table_column_s& column, unit target) {
    const unit from_percent = table_lu::from_float(column.percent * table_lu::to_float(target) / 100.f) + column.percent_border_padding;
    return std::max(column.has_min ? column.min : 0, from_percent);
}

// TableTypes::Column::Encompass (table_layout_algorithm_types.cc:260).
void encompass_cell(table_column_s& column, const table_cell_constraint_s& cell) {
    if (column.is_constrained && column.is_table_fixed) return;   // constrained columns of fixed tables win over cells
    if (!column.is_table_fixed) column.is_mergeable = false;
    if (column.has_min) {
        if (column.min < cell.min) column.min = cell.min;
        if (column.is_constrained) {
            if (cell.is_constrained) column.max = std::max(column.max, cell.max);
            else column.max = std::max(column.max, cell.min);
        } else {
            column.max = std::max(column.has_max ? column.max : 0, cell.max);
        }
        column.has_max = true;
    } else {
        column.has_min = true; column.min = cell.min;
        column.has_max = true; column.max = cell.max;
    }
    if (column.has_min && column.has_max) column.max = std::max(column.min, column.max);
    if (cell.has_percent && (!column.has_percent || cell.percent > column.percent)) {
        column.has_percent = true;
        column.percent = cell.percent;
        column.percent_border_padding = cell.percent_border_padding;
    }
    column.is_constrained |= cell.is_constrained;
}

// table_layout_utils.cc:65 EnsureDistributableColumnExists.
void ensure_distributable_column(column_list& columns, size_t start, size_t span) {
    const size_t effective = std::min(span, columns.size() - start);
    for (size_t i = 0; i < effective; ++i) {
        if (!columns[start + i].is_collapsed) { columns[start + i].is_mergeable = false; return; }
    }
    columns[start].is_mergeable = false;
}

void distribute_colspan_auto(const table_colspan_cell_s& cell, unit spacing, column_list& all);
void distribute_colspan_fixed(const table_colspan_cell_s& cell, unit spacing, column_list& all);
}

// TableTypes::CellInlineConstraint::Encompass (table_layout_algorithm_types.cc:235).
void table_cell_encompass(table_cell_constraint_s& self, const table_cell_constraint_s& other) {
    if (other.min > self.min) self.min = other.min;
    if (self.is_constrained == other.is_constrained) self.max = std::max(self.max, other.max);
    else if (self.is_constrained) self.max = std::max(self.max, other.min);
    else self.max = std::max(self.min, other.max);
    self.is_constrained = self.is_constrained || other.is_constrained;
    if (other.has_percent && (!self.has_percent || other.percent > self.percent)) {
        self.has_percent = true;
        self.percent = other.percent;
        self.percent_border_padding = other.percent_border_padding;
    }
}

unit table_lu::from_float_ceil(float v) {
    return static_cast<unit>(std::ceil(v * static_cast<float>(kOne)));
}

// ---- distribution of an inline size to the columns --------------------------------------------------------------------------
std::vector<table_lu::unit> table_distribute_auto(unit target, const column_list& columns, bool treat_target_size_as_constrained) {
    enum { kMinGuess, kPercentageGuess, kSpecifiedGuess, kMaxGuess, kAboveMax };
    unsigned percent_columns = 0, fixed_columns = 0, auto_columns = 0;
    int64_t guess[kAboveMax] = {0, 0, 0, 0};
    int64_t increase[kAboveMax] = {0, 0, 0, 0};
    float total_percent = 0.f;
    int64_t total_auto_max = 0, total_fixed_max = 0;
    for (const auto& column : columns) {
        if (column.is_mergeable) continue;
        const int64_t cmin = column.has_min ? column.min : 0, cmax = column.has_max ? column.max : 0;
        if (column.has_percent) {
            ++percent_columns;
            total_percent += column.percent;
            const int64_t pct = resolve_percent(column, target);
            guess[kMinGuess] += cmin; guess[kPercentageGuess] += pct; guess[kSpecifiedGuess] += pct; guess[kMaxGuess] += pct;
            increase[kPercentageGuess] += pct - cmin;
        } else if (column.is_constrained) {
            ++fixed_columns;
            total_fixed_max += cmax;
            guess[kMinGuess] += cmin; guess[kPercentageGuess] += cmin; guess[kSpecifiedGuess] += cmax; guess[kMaxGuess] += cmax;
            increase[kSpecifiedGuess] += cmax - cmin;
        } else {
            ++auto_columns;
            total_auto_max += cmax;
            guess[kMinGuess] += cmin; guess[kPercentageGuess] += cmin; guess[kSpecifiedGuess] += cmin; guess[kMaxGuess] += cmax;
            increase[kMaxGuess] += cmax - cmin;
        }
    }
    std::vector<unit> sizes(columns.size(), 0);
    // Distributing can never push a column below its min: the target is at least the sum of the minimums.
    if (target < guess[kMinGuess]) target = static_cast<unit>(guess[kMinGuess]);
    unsigned starting = kAboveMax;
    for (unsigned i = kMinGuess; i != kAboveMax; ++i)
        if (guess[i] >= target) { starting = i; break; }

    const auto cmin = [](const table_column_s& c) -> unit { return c.has_min ? c.min : 0; };
    const auto cmax = [](const table_column_s& c) -> unit { return c.has_max ? c.max : 0; };
    switch (starting) {
    case kMinGuess:
        for (size_t i = 0; i < columns.size(); ++i) if (!columns[i].is_mergeable) sizes[i] = cmin(columns[i]);
        break;
    case kPercentageGuess: {   // percent columns grow in proportion to (percentage size - min)
        const unit distributable = static_cast<unit>(target - guess[kMinGuess]);
        unit remaining = distributable;
        size_t last = kNone;
        for (size_t i = 0; i < columns.size(); ++i) {
            const auto& column = columns[i];
            if (column.is_mergeable) continue;
            if (column.has_percent) {
                last = i;
                const unit inc = resolve_percent(column, target) - cmin(column);
                const unit delta = increase[kPercentageGuess] > 0 ? mul_div(distributable, inc, static_cast<unit>(increase[kPercentageGuess]))
                                                                   : distributable / static_cast<int>(percent_columns);
                remaining -= delta;
                sizes[i] = cmin(column) + delta;
            } else sizes[i] = cmin(column);
        }
        if (remaining != 0 && last != kNone) sizes[last] += remaining;
    } break;
    case kSpecifiedGuess: {    // fixed columns grow, auto columns stay at min, percent columns at their percentage
        const unit distributable = static_cast<unit>(target - guess[kPercentageGuess]);
        unit remaining = distributable;
        size_t last = kNone;
        for (size_t i = 0; i < columns.size(); ++i) {
            const auto& column = columns[i];
            if (column.is_mergeable) continue;
            if (column.has_percent) sizes[i] = resolve_percent(column, target);
            else if (column.is_constrained) {
                last = i;
                const unit inc = cmax(column) - cmin(column);
                const unit delta = increase[kSpecifiedGuess] > 0 ? mul_div(distributable, inc, static_cast<unit>(increase[kSpecifiedGuess]))
                                                                  : distributable / static_cast<int>(fixed_columns);
                remaining -= delta;
                sizes[i] = cmin(column) + delta;
            } else sizes[i] = cmin(column);
        }
        if (remaining != 0 && last != kNone) sizes[last] += remaining;
    } break;
    case kMaxGuess: {          // auto columns grow in proportion to (max - min); fixed get max, percent get their percentage
        const unit distributable = static_cast<unit>(target - guess[kSpecifiedGuess]);
        // "exact match": table width auto -> every column gets exactly its max (no rounding line wraps).
        const bool exact = target == guess[kMaxGuess];
        unit remaining = exact ? 0 : distributable;
        size_t last = kNone;
        for (size_t i = 0; i < columns.size(); ++i) {
            const auto& column = columns[i];
            if (column.is_mergeable) continue;
            if (column.has_percent) sizes[i] = resolve_percent(column, target);
            else if (column.is_constrained || exact) sizes[i] = cmax(column);
            else {
                last = i;
                const unit inc = cmax(column) - cmin(column);
                const unit delta = increase[kMaxGuess] > 0 ? mul_div(distributable, inc, static_cast<unit>(increase[kMaxGuess]))
                                                            : distributable / static_cast<int>(auto_columns);
                remaining -= delta;
                sizes[i] = cmin(column) + delta;
            }
        }
        if (remaining != 0 && last != kNone) sizes[last] += remaining;
    } break;
    default: {                 // above max: table_layout_utils.cc:690-760
        const unit distributable = static_cast<unit>(target - guess[kMaxGuess]);
        if (auto_columns > 0) {   // auto columns grow in proportion to their max-content (NOT equally)
            unit remaining = distributable;
            size_t last = kNone;
            for (size_t i = 0; i < columns.size(); ++i) {
                const auto& column = columns[i];
                if (column.is_mergeable) continue;
                if (column.has_percent) sizes[i] = resolve_percent(column, target);
                else if (column.is_constrained) sizes[i] = cmax(column);
                else {
                    last = i;
                    const unit delta = total_auto_max > 0 ? mul_div(distributable, cmax(column), static_cast<unit>(total_auto_max))
                                                          : distributable / static_cast<int>(auto_columns);
                    remaining -= delta;
                    sizes[i] = cmax(column) + delta;
                }
            }
            if (remaining != 0 && last != kNone) sizes[last] += remaining;
        } else if (fixed_columns > 0 && treat_target_size_as_constrained) {
            unit remaining = distributable;
            size_t last = kNone;
            for (size_t i = 0; i < columns.size(); ++i) {
                const auto& column = columns[i];
                if (column.is_mergeable) continue;
                if (column.has_percent) sizes[i] = resolve_percent(column, target);
                else if (column.is_constrained) {
                    last = i;
                    const unit delta = total_fixed_max > 0 ? mul_div(distributable, cmax(column), static_cast<unit>(total_fixed_max))
                                                           : distributable / static_cast<int>(fixed_columns);
                    remaining -= delta;
                    sizes[i] = cmax(column) + delta;
                }
            }
            if (remaining != 0 && last != kNone) sizes[last] += remaining;
        } else if (percent_columns > 0) {
            unit remaining = distributable;
            size_t last = kNone;
            for (size_t i = 0; i < columns.size(); ++i) {
                const auto& column = columns[i];
                if (column.is_mergeable || !column.has_percent) continue;
                last = i;
                const unit pct = resolve_percent(column, target);
                const unit delta = total_percent != 0.f ? table_lu::from_float(table_lu::to_float(distributable) * column.percent / total_percent)
                                                        : distributable / static_cast<int>(percent_columns);
                remaining -= delta;
                sizes[i] = pct + delta;
            }
            if (remaining != 0 && last != kNone) sizes[last] += remaining;
        }
    }
    }
    return sizes;
}

std::vector<table_lu::unit> table_distribute_fixed(unit target, const column_list& columns) {
    unsigned all = 0, percent_count = 0, auto_count = 0, fixed_count = 0, zero_constrained = 0;
    const auto treat_as_fixed = [](const table_column_s& c) { return c.is_fixed() && c.max != 0; };
    const auto zero_inline = [](const table_column_s& c) { return c.is_constrained && c.max == 0; };
    int64_t total_percent_size = 0, total_fixed = 0, assigned = 0;
    std::vector<unit> sizes(columns.size(), 0);
    for (const auto& column : columns) {
        ++all;
        if (column.has_percent) { ++percent_count; total_percent_size += resolve_percent(column, target); }
        else if (treat_as_fixed(column)) { ++fixed_count; total_fixed += column.has_max ? column.max : 0; }
        else if (zero_inline(column)) ++zero_constrained;
        else { ++auto_count; }
    }
    size_t last = kNone;
    if (fixed_count > 0) {   // fixed columns
        float scale = 1.f;
        bool scale_available = true;
        const int64_t target_fixed = std::max<int64_t>(0, target - total_percent_size);
        const bool scale_up = total_fixed < target_fixed && auto_count == 0;
        const bool scale_down = total_fixed > target;
        if (scale_up || scale_down) {
            if (total_fixed != 0) scale = table_lu::to_float(static_cast<unit>(target_fixed)) / table_lu::to_float(static_cast<unit>(total_fixed));
            else scale_available = false;
        }
        for (size_t i = 0; i < columns.size(); ++i) {
            if (!treat_as_fixed(columns[i])) continue;
            last = i;
            sizes[i] = scale_available ? table_lu::from_float(scale * table_lu::to_float(columns[i].max))
                                       : table_lu::from_float(table_lu::to_float(target) / static_cast<float>(fixed_count));
            assigned += sizes[i];
        }
    }
    if (assigned >= target) return sizes;
    if (percent_count > 0) {  // percent columns
        float scale = 1.f;
        bool scale_available = true;
        const bool scale_up = total_percent_size < target - assigned && auto_count == 0;
        const bool scale_down = total_percent_size > target - assigned;
        if (scale_up || scale_down) {
            if (total_percent_size != 0) scale = table_lu::to_float(static_cast<unit>(target - assigned)) / table_lu::to_float(static_cast<unit>(total_percent_size));
            else scale_available = false;
        }
        for (size_t i = 0; i < columns.size(); ++i) {
            if (!columns[i].has_percent) continue;
            last = i;
            sizes[i] = scale_available ? table_lu::from_float(scale * table_lu::to_float(resolve_percent(columns[i], target)))
                                       : table_lu::from_float(table_lu::to_float(static_cast<unit>(target - assigned)) / static_cast<float>(percent_count));
            assigned += sizes[i];
        }
    }
    const unit distributing = static_cast<unit>(target - assigned);   // auto and zero-width columns
    const bool distribute_zero = zero_constrained == all;
    for (size_t i = 0; i < columns.size(); ++i) {
        const auto& column = columns[i];
        if (column.has_percent || treat_as_fixed(column)) continue;
        if (zero_inline(column) && !distribute_zero) continue;   // zero-width columns only grow if all columns are zero-width
        last = i;
        sizes[i] = table_lu::from_float(table_lu::to_float(distributing) / static_cast<float>(distribute_zero ? zero_constrained : auto_count));
        assigned += sizes[i];
    }
    if (last != kNone) sizes[last] += static_cast<unit>(target - assigned);
    return sizes;
}

std::vector<table_lu::unit> table_synchronize_columns(unit assignable, bool is_fixed_layout, const column_list& columns) {
    if (columns.empty()) return {};
    return is_fixed_layout ? table_distribute_fixed(assignable, columns) : table_distribute_auto(assignable, columns, true);
}

// ---- colspan cells -----------------------------------------------------------------------------------------------------------
namespace {
// table_layout_utils.cc:929 DistributeColspanCellToColumnsFixed.
void distribute_colspan_fixed(const table_colspan_cell_s& cell, unit spacing, column_list& all) {
    const size_t start = cell.start_column;
    const size_t span = std::min<size_t>(cell.span, all.size() - start);
    unit inner_spacing = 0;
    unsigned effective = 0;
    bool first = true;
    for (size_t i = 0; i < span; ++i) {
        if (all[start + i].is_mergeable) continue;
        ++effective;
        if (!first) inner_spacing += spacing; else first = false;
    }
    if (effective == 0) return;
    unit cell_min = 0, cell_max;
    if (cell.constraint.is_constrained) cell_min = clamp_negative_to_zero(cell.constraint.min - inner_spacing);
    cell_max = clamp_negative_to_zero(cell.constraint.max - inner_spacing);
    unit rounding_min = cell_min, rounding_max = cell_max;
    const unit new_min = table_lu::from_float(table_lu::to_float(cell_min) / static_cast<float>(effective));
    const unit new_max = table_lu::from_float(table_lu::to_float(cell_max) / static_cast<float>(effective));
    bool has_new_percent = cell.constraint.has_percent;
    const float new_percent = has_new_percent ? cell.constraint.percent / static_cast<float>(effective) : 0.f;
    table_column_s* last = nullptr;
    for (size_t i = 0; i < span; ++i) {
        auto& column = all[start + i];
        if (column.is_mergeable) continue;
        last = &column;
        rounding_min -= new_min; rounding_max -= new_max;
        if (!column.has_min) { column.is_constrained |= cell.constraint.is_constrained; column.has_min = true; column.min = new_min; }
        if (!column.has_max) { column.is_constrained |= cell.constraint.is_constrained; column.has_max = true; column.max = new_max; }
        if (!column.has_percent && !column.is_constrained && has_new_percent) { column.has_percent = true; column.percent = new_percent; }
    }
    if (last) { last->min += rounding_min; last->max += rounding_max; }
}

// table_layout_utils.cc:1010 DistributeColspanCellToColumnsAuto.
void distribute_colspan_auto(const table_colspan_cell_s& cell, unit spacing, column_list& all) {
    if (all.empty()) return;
    const size_t start = cell.start_column;
    const size_t span = std::min<size_t>(cell.span, all.size() - start);
    unit inner_spacing = 0;
    bool first = true;
    for (size_t i = 0; i < span; ++i)
        if (!all[start + i].is_mergeable) { if (!first) inner_spacing += spacing; else first = false; }
    const unit cell_min = clamp_negative_to_zero(cell.constraint.min - inner_spacing);
    const unit cell_max = clamp_negative_to_zero(cell.constraint.max - inner_spacing);
    column_list view(all.begin() + start, all.begin() + start + span);
    for (auto& column : view) { column.has_min = true; column.has_max = true; }   // "column.min = column.min.value_or(0)"
    if (cell.constraint.has_percent) {
        float columns_percent = 0.f;
        unsigned all_count = 0, percent_count = 0, nonpercent_count = 0;
        int64_t nonpercent_max = 0;
        for (auto& column : view) {
            if (column.is_mergeable) continue;
            ++all_count;
            if (column.has_percent) { ++percent_count; columns_percent += column.percent; }
            else { ++nonpercent_count; nonpercent_max += column.max; }
        }
        const float surplus = cell.constraint.percent - columns_percent;
        if (surplus > 0.f && all_count > percent_count) {
            for (auto& column : view) {
                if (column.has_percent || column.is_mergeable) continue;
                column.has_percent = true;
                column.percent = nonpercent_max != 0 ? surplus * static_cast<float>(column.max) / static_cast<float>(nonpercent_max)
                                                     : surplus / static_cast<float>(nonpercent_count);
            }
        }
    }
    // Minimum inline size gets distributed with the standard distribution algorithm.
    auto computed = table_distribute_auto(cell_min, view, true);
    for (size_t i = 0; i < view.size(); ++i) view[i].min = std::max(view[i].min, computed[i]);
    computed = table_distribute_auto(cell_max, view, cell.constraint.is_constrained);
    for (size_t i = 0; i < view.size(); ++i) view[i].max = std::max(std::max(view[i].min, view[i].max), computed[i]);
    for (size_t i = 0; i < span; ++i) all[start + i] = view[i];
}
}  // namespace

std::vector<table_column_s> table_build_columns(const std::vector<table_cell_slot_s>& cells, std::vector<table_colspan_cell_s> colspan_cells,
                                                unit spacing, bool is_fixed_layout) {
    std::vector<table_column_s> columns;
    table_column_s default_column;
    default_column.is_table_fixed = is_fixed_layout;
    default_column.is_mergeable = !is_fixed_layout;
    columns.assign(cells.size(), default_column);
    for (const auto& span : colspan_cells) {
        if (span.start_column < columns.size()) ensure_distributable_column(columns, span.start_column, span.span);
    }
    for (size_t i = 0; i < cells.size(); ++i)
        if (cells[i].present) encompass_cell(columns[i], cells[i].constraint);
    std::stable_sort(colspan_cells.begin(), colspan_cells.end(), [](const table_colspan_cell_s& a, const table_colspan_cell_s& b) {
        return a.span == b.span ? a.start_column < b.start_column : a.span < b.span;
    });
    for (const auto& span : colspan_cells) {
        if (span.start_column >= columns.size()) continue;
        if (is_fixed_layout) distribute_colspan_fixed(span, spacing, columns); else distribute_colspan_auto(span, spacing, columns);
    }
    // Column percentages are clamped to 100% in total (auto: sequentially; fixed: scaled).
    float total_percentage = 0.f;
    for (auto& column : columns) {
        if (column.has_percent) {
            if (!is_fixed_layout && column.percent + total_percentage > 100.f) column.percent = 100.f - total_percentage;
            total_percentage += column.percent;
        }
        if (!column.has_min) { column.has_min = true; column.min = 0; }
        if (!column.has_max) { column.has_max = true; column.max = 0; }
    }
    if (is_fixed_layout && total_percentage > 100.f)
        for (auto& column : columns) if (column.has_percent) column.percent = column.percent * 100.f / total_percentage;
    return columns;
}

unit table_undistributable_space(const column_list& columns, unit border_padding, unit spacing) {
    unsigned count = 2;
    bool first = true;
    for (const auto& column : columns) {
        if (column.is_mergeable) continue;
        if (first) first = false; else ++count;
    }
    return border_padding + static_cast<unit>(count) * spacing;
}

table_min_max_s table_grid_min_max(const column_list& columns, unit undistributable, bool is_fixed_layout, bool allow_percentages,
                                   bool width_is_max_content) {
    table_min_max_s mm;
    int64_t min_size = 0, max_size = 0;
    unit percent_max_estimate = 0;
    int64_t non_percent_max_sum = 0;
    float percent_sum = 0.f;
    for (const auto& column : columns) {
        if (column.has_min) {
            min_size += (is_fixed_layout && column.is_fixed()) ? column.max : column.min;
            if (column.has_percent && column.percent > 0.f) {
                if (column.max > 0) {
                    const unit estimate = table_lu::from_float(100.f / column.percent * table_lu::to_float(column.max - column.percent_border_padding));
                    percent_max_estimate = std::max(percent_max_estimate, estimate);
                }
            } else non_percent_max_sum += column.max;
        }
        if (column.has_max) max_size += column.max;
        if (column.has_percent) percent_sum += column.percent;
    }
    percent_sum = std::min(percent_sum, 100.f);
    if (percent_sum > 0.f && allow_percentages && !width_is_max_content) {
        unit from_percent_and_fixed = 0;
        if (non_percent_max_sum != 0)
            from_percent_and_fixed = percent_sum == 100.f ? kTableMaxInlineSize
                : table_lu::from_float(100.f / (100.f - percent_sum) * table_lu::to_float(static_cast<unit>(non_percent_max_sum)));
        max_size = std::max<int64_t>(max_size, from_percent_and_fixed);
        max_size = std::max<int64_t>(max_size, percent_max_estimate);
    }
    max_size = std::max(min_size, max_size);
    mm.min = static_cast<unit>(min_size + undistributable);
    mm.max = static_cast<unit>(max_size + undistributable);
    return mm;
}

std::vector<table_column_location_s> table_column_locations(const column_list& columns, const std::vector<unit>& sizes, unit spacing) {
    std::vector<table_column_location_s> locations(columns.size());
    bool first = true;
    unit offset = spacing;
    for (size_t i = 0; i < columns.size(); ++i) {
        auto& location = locations[i];
        if (columns[i].is_mergeable && sizes[i] == 0) {   // empty mergeable columns are treated as collapsed
            location.offset = offset; location.size = 0; location.is_collapsed = true;
        } else {
            if (first) first = false; else offset += spacing;
            location.offset = offset; location.size = sizes[i]; location.is_collapsed = false;
            offset += location.size;
        }
    }
    return locations;
}

// ---- rowspan ---------------------------------------------------------------------------------------------------------------
void table_distribute_rowspan(std::vector<table_row_block_s>& rows, size_t start, size_t count, unit desired, unit spacing) {
    if (count == 0) return;
    const size_t end = start + count;
    std::vector<size_t> originating, unconstrained_non_empty, empty, non_empty;
    int64_t total = 0, unconstrained_total = 0;
    for (size_t i = start; i < end; ++i) {
        const auto& row = rows[i];
        total += row.size;
        if (i != start && row.has_rowspan_start) originating.push_back(i);
        if (row.size == 0) empty.push_back(i);
        else {
            non_empty.push_back(i);
            if (!row.is_constrained) { unconstrained_non_empty.push_back(i); unconstrained_total += row.size; }
        }
    }
    const int64_t distributable64 = static_cast<int64_t>(desired) - static_cast<int64_t>(spacing) * static_cast<int64_t>(count - 1) - total;
    if (distributable64 <= 0) return;
    const unit distributable = static_cast<unit>(distributable64);
    if (!originating.empty()) {            // step 2: rows that originate a rowspan share equally
        unit remaining = distributable;
        for (size_t index : originating) {
            const unit delta = distributable / static_cast<int>(originating.size());
            rows[index].size += delta; remaining -= delta;
        }
        rows[originating.back()].size = std::max(0, rows[originating.back()].size + remaining);
        return;
    }
    if (!unconstrained_non_empty.empty()) {  // step 3: unconstrained non-empty rows grow in proportion to their size
        unit remaining = distributable;
        for (size_t index : unconstrained_non_empty) {
            const unit delta = mul_div(distributable, rows[index].size, static_cast<unit>(unconstrained_total));
            rows[index].size += delta; remaining -= delta;
        }
        rows[unconstrained_non_empty.back()].size += remaining;
        return;
    }
    if (!empty.empty() && empty.size() == count) {   // step 4: only empty rows -> everything to the last one
        rows[empty.back()].size += distributable;
        return;
    }
    if (!non_empty.empty()) {                 // step 5: grow non-empty rows in proportion to the current size
        unit remaining = distributable;
        for (size_t index : non_empty) {
            const unit delta = mul_div(distributable, rows[index].size, static_cast<unit>(total));
            rows[index].size += delta; remaining -= delta;
        }
        rows[non_empty.back()].size += remaining;
    }
}

// ---- T3a: table-cell vertical alignment ----------------------------------------------------------------------------------------
table_cell_alignment_e table_cell_alignment(int32_t valign_kind) {
    switch (valign_kind) {
    case VALIGN_TOP: return table_cell_alignment_e::start;
    case VALIGN_MIDDLE: return table_cell_alignment_e::safe_center;
    case VALIGN_BOTTOM: return table_cell_alignment_e::safe_end;
    default: return table_cell_alignment_e::baseline;
    }
}
table_lu::unit table_cell_shift(table_cell_alignment_e alignment, table_lu::unit free_space, table_lu::unit row_baseline,
                                table_lu::unit cell_baseline) {
    switch (alignment) {
    case table_cell_alignment_e::start: return 0;
    case table_cell_alignment_e::safe_center: return std::max<table_lu::unit>(0, free_space) / 2;
    case table_cell_alignment_e::safe_end: return std::max<table_lu::unit>(0, free_space);
    case table_cell_alignment_e::baseline: return row_baseline - cell_baseline;
    }
    return 0;
}
void row_baseline_tabulator_s::process(bool baseline_aligned, bool has_descendants, table_lu::unit baseline_value,
                                       table_lu::unit block_size, bool rowspanned, table_lu::unit border_padding_end) {
    if (baseline_aligned && has_descendants) {
        ascent = has_ascent ? std::max(ascent, baseline_value) : baseline_value;
        has_ascent = true;
        if (rowspanned) {
            if (!has_descent) { descent = 0; has_descent = true; }
        } else {
            descent = has_descent ? std::max(descent, block_size - baseline_value) : block_size - baseline_value;
            has_descent = true;
        }
    }
    if (!has_ascent) {
        fallback_descent = has_fallback ? std::min(fallback_descent, border_padding_end) : border_padding_end;
        has_fallback = true;
    }
}
table_lu::unit row_baseline_tabulator_s::row_size(table_lu::unit max_cell_block_size) const {
    return has_ascent ? std::max(max_cell_block_size, ascent + descent) : max_cell_block_size;
}
table_lu::unit row_baseline_tabulator_s::baseline(table_lu::unit row_block_size) const {
    if (has_ascent) return ascent;
    if (has_fallback) return std::max<table_lu::unit>(0, row_block_size - fallback_descent);
    return 0;
}

// ---- the unit-test entry point -------------------------------------------------------------------------------------------------
std::vector<float> aether_resolve_auto_table_columns(const std::vector<aether_table_column_contribution_s>& contributions,
                                                    float available_width)
{
    std::vector<table_column_s> columns(contributions.size());
    for (size_t i = 0; i < contributions.size(); ++i) {
        const float minimum = std::max(0.f, contributions[i].min_content);
        columns[i].has_min = columns[i].has_max = true;
        columns[i].min = table_lu::from_float_ceil(minimum);
        columns[i].max = std::max(columns[i].min, table_lu::from_float_ceil(std::max(minimum, contributions[i].max_content)));
    }
    const auto sizes = table_distribute_auto(table_lu::from_float(std::max(0.f, available_width)), columns, true);
    std::vector<float> widths;
    widths.reserve(sizes.size());
    for (const auto size : sizes) widths.push_back(table_lu::to_float(size));
    return widths;
}
