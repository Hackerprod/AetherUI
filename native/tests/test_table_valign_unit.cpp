// TABLES T3a: pure helpers of the cell vertical alignment (table_layout.h): the alignment map (block_layout_algorithm_utils.cc:30),
// the content shift (table_layout_utils.cc:1578 FinalizeTableCellLayout) and RowBaselineTabulator (:1683). LayoutUnit raw = 1/64 px.
#include "table_layout.h"
#include "../css/valign_style.h"
#include <cstdio>
using namespace table_lu;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
static unit px(float v) { return from_float(v); }
int main() {
    for (int k : {VALIGN_BASELINE, VALIGN_SUB, VALIGN_SUPER, VALIGN_TEXT_TOP, VALIGN_TEXT_BOTTOM, VALIGN_LENGTH, VALIGN_PERCENT})
        CHECK(table_cell_alignment(k) == table_cell_alignment_e::baseline);
    CHECK(table_cell_alignment(VALIGN_MIDDLE) == table_cell_alignment_e::safe_center);
    CHECK(table_cell_alignment(VALIGN_BOTTOM) == table_cell_alignment_e::safe_end);
    CHECK(table_cell_alignment(VALIGN_TOP) == table_cell_alignment_e::start);
    using A = table_cell_alignment_e;
    CHECK(table_cell_shift(A::start, px(44), 0, 0) == 0);
    CHECK(table_cell_shift(A::safe_center, px(44), 0, 0) == px(22));
    CHECK(table_cell_shift(A::safe_center, px(-5), 0, 0) == 0);            // safe: never moves up
    CHECK(table_cell_shift(A::safe_center, 65, 0, 0) == 32);               // raw 65 / 2 truncates
    CHECK(table_cell_shift(A::safe_end, px(44), 0, 0) == px(44));
    CHECK(table_cell_shift(A::safe_end, px(-5), 0, 0) == 0);
    CHECK(table_cell_shift(A::baseline, px(7), px(27.9f), px(16)) == px(27.9f) - px(16));
    {   // cc_baseline: ascents 16 and 27.9, descents 22-16 = 6 and 36-27.9; row 66 unchanged
        row_baseline_tabulator_s t;
        t.process(true, true, px(16), px(22), false, px(1));
        t.process(true, true, px(27.9f), px(36), false, px(1));
        CHECK(t.ascent == px(27.9f));
        CHECK(t.row_size(px(66)) == px(66));
        CHECK(t.baseline(px(66)) == px(27.9f));
    }
    {   // growth: ascent 18 / descent 48 (3 lines) plus 27.9 / 8.1 -> 27.9 + 48 = 75.9
        row_baseline_tabulator_s t;
        t.process(true, true, px(18), px(66), false, px(3));
        t.process(true, true, px(27.9f), px(36), false, px(1));
        CHECK(t.row_size(px(66)) == px(27.9f) + px(48));
    }
    {   // g1: a div-only baseline cell (content edge baseline 41 of 42) and a text cell (baseline 10 of 14): row 45
        row_baseline_tabulator_s t;
        t.process(true, true, px(41), px(42), false, px(1));
        t.process(true, true, px(10), px(14), false, px(1));
        CHECK(t.row_size(px(42)) == px(45));
        CHECK(t.baseline(px(45)) == px(41));
    }
    {   // a rowspan cell contributes the ascent only
        row_baseline_tabulator_s t;
        t.process(true, true, px(10), px(100), true, px(1));
        CHECK(t.ascent == px(10) && t.descent == 0);
        CHECK(t.row_size(px(30)) == px(30));
    }
    {   // no baseline cell: the fallback is the smallest padding+border end of the cells seen (any alignment, childless included)
        row_baseline_tabulator_s t;
        t.process(false, true, 0, px(30), false, px(5));
        t.process(false, false, 0, px(10), false, px(2));
        CHECK(t.row_size(px(30)) == px(30));
        CHECK(t.baseline(px(30)) == px(28));
    }
    {   // order dependence: the fallback stops collecting once a baseline cell has an ascent
        row_baseline_tabulator_s t;
        t.process(false, false, 0, px(10), false, px(9));
        t.process(true, true, px(8), px(10), false, px(1));
        t.process(false, false, 0, px(10), false, px(0));
        CHECK(t.fallback_descent == px(9) && t.baseline(px(10)) == px(8));
    }
    {   // a baseline cell without descendants is ignored for ascent/descent
        row_baseline_tabulator_s t;
        t.process(true, false, px(20), px(20), false, px(1));
        CHECK(!t.has_ascent && t.baseline(px(20)) == px(19));
    }
    {   // empty row: baseline is the top
        row_baseline_tabulator_s t;
        CHECK(t.baseline(px(10)) == 0 && t.row_size(px(10)) == px(10));
    }
    if (failures) return 1;
    std::puts("table-valign-unit OK");
    return 0;
}
