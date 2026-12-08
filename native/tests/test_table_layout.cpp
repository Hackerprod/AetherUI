#include "table_layout.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

static void require(bool value, const char* message) {
    if (!value) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}

static bool same(float actual, float expected) { return std::fabs(actual - expected) < .001f; }

int main() {
    const std::vector<aether_table_column_contribution_s> columns = {
        {40.f, 100.f}, {60.f, 140.f}, {20.f, 20.f}
    };
    const auto constrained = aether_resolve_auto_table_columns(columns, 100.f);
    require(constrained.size() == 3 && same(constrained[0], 40.f) && same(constrained[1], 60.f) && same(constrained[2], 20.f),
        "automatic table layout must not shrink below min-content contributions");

    const auto preferred = aether_resolve_auto_table_columns(columns, 260.f);
    require(same(preferred[0], 100.f) && same(preferred[1], 140.f) && same(preferred[2], 20.f),
        "automatic table layout must reach each column's max-content contribution before surplus distribution");

    // TABLES T2: the surplus above the max-content widths is NOT split equally. Blink distributes it to the auto columns in
    // proportion to their max-content (table_layout_utils.cc kAboveMax :690-760, delta = distributable * max / total_auto_max) and
    // the arithmetic is LayoutUnit (1/64): 320 - 260 = 60 -> 60*100/260 = 23.0625, 60*140/260 = 32.296875, the last auto column
    // takes the rounding remainder (20 + 4.640625). The former assertion {120, 160, 40} (equal 20-px shares) was an unmeasured
    // assumption: Chrome 159 gives max 10.9/73.2/34 in 600 px as 55.40625 / 371.84375 / 172.75 (= max * 600 / 118.1); the end-to-end
    // Chrome numbers are in aether.table-columns (tests/test_table_columns.cpp).
    const auto surplus = aether_resolve_auto_table_columns(columns, 320.f);
    require(same(surplus[0], 123.0625f) && same(surplus[1], 172.296875f) && same(surplus[2], 24.640625f),
        "automatic table layout must distribute post-preferred surplus proportionally to max-content (Blink kAboveMax)");
    require(same(surplus[0] + surplus[1] + surplus[2], 320.f), "the distributed columns fill the target exactly");

}
