#pragma once
#include <cstdint>

// TABLES S0: the computed table sidecar of one element. border-collapse / border-spacing are INHERITED; table-layout (T2) is NOT
// inherited (a mixed sidecar: every site that copies the parent's value resets table_layout). There is no ABI exposure.
// Blink: ComputedStyle::BorderCollapse / HorizontalBorderSpacing / VerticalBorderSpacing (inherited fields in
// core/style/computed_style_extra_fields.json5 "border_collapse", "border_horizontal_spacing", "border_vertical_spacing").
// border_spacing_* are computed device pixels (em/rem/vw/dpi already applied, like letter-spacing), never negative.
struct table_style_s {
    int32_t border_collapse = 0;   // border-collapse: 0 separate, 1 collapse
    float border_spacing_x = 0.f;  // border-spacing horizontal (first value)
    float border_spacing_y = 0.f;  // border-spacing vertical (second value, or the first when only one is given)
    // TABLES T2: table-layout: 0 auto, 1 fixed. NOT inherited. Blink: ComputedStyle::IsFixedTableLayout (TableLayout, non-inherited).
    int32_t table_layout = 0;
    friend bool operator==(const table_style_s& a, const table_style_s& b) noexcept {
        return a.border_collapse == b.border_collapse && a.border_spacing_x == b.border_spacing_x &&
            a.border_spacing_y == b.border_spacing_y && a.table_layout == b.table_layout;
    }
    friend bool operator!=(const table_style_s& a, const table_style_s& b) noexcept { return !(a == b); }
    bool initial() const noexcept { return border_collapse == 0 && border_spacing_x == 0.f && border_spacing_y == 0.f && table_layout == 0; }
};
