#pragma once
// SCROLL-GUTTER (ABI 0.47): classic, layout-taking scrollbars (opt-in through aether_layout_set_scrollbar_model).
// Algorithm: Blink core/layout/block_node.cc:553-641 (relayout loop with axis freeze), core/paint/
// paint_layer_scrollable_area.cc:1401-1412 / 1755-1869 (overflow test, bar existence), core/layout/layout_box.cc:1473-1565
// (reserve sides), core/layout/layout_custom_scrollbar_part.cc:100-197 and core/scroll/scrollbar_theme_fluent.cc:61-65
// (thickness).
#include "layout_types.h"

struct scrollbar_reserve_s {
    aether_thicknessf inset{};   // CSS-order edges between the border and the padding
    uint8_t bars = 0;            // bit0 vertical track, bit1 horizontal track, bit2 vertical track on the left
    bool operator==(const scrollbar_reserve_s& o) const noexcept {
        return inset.left == o.inset.left && inset.right == o.inset.right && inset.top == o.inset.top &&
            inset.bottom == o.inset.bottom && bars == o.bars;
    }
};

struct scrollbar_plan_s {
    bool possible = false;           // some bar can exist for this box
    bool auto_x = false, auto_y = false;       // used overflow auto: bar only on overflow
    bool scroll_x = false, scroll_y = false;   // used overflow scroll: always present
    float thick_v = 0.f, thick_h = 0.f;        // integer device px
    bool left = false;               // vertical bar on the left (direction:rtl)
    scrollbar_reserve_s static_reserve;        // overflow:scroll, scrollbar-gutter
};

// CSS Overflow 3 s3.1: a visible/clip axis next to a scroll container computes to auto/hidden.
void layout_normalize_used_overflow(BoxStyleSnapshot& style);
// `style` must already carry the used overflow. Zero plan unless the model is classic and the box can have bars.
scrollbar_plan_s layout_scrollbar_plan(const aether_layout_engine_s* engine, const BoxStyleSnapshot& style);
// Adds the bar of one axis (never removes one: Blink AddScrollbarFreeze, length_utils.cc:1978).
void layout_scrollbar_add_bar(const scrollbar_plan_s& plan, scrollbar_reserve_s& reserve, bool vertical);
// Blink HasVerticalOverflow/HasHorizontalOverflow: round(scroll extent) > round(client extent) (paint_layer_scrollable_area.cc:1401).
bool layout_scrollbar_axis_overflows(const aether_layout_box_s& box, bool horizontal);
// Horizontal (left + right) bar width an intrinsic measurement of `element` sees; 0 outside the classic model.
float layout_scrollbar_horizontal_reserve(const aether_layout_engine_s* engine,
    aether_layout_result_s* result, aether_node_s* element, const BoxStyleSnapshot& style);
// The reserve an intrinsic measurement of `element` sees: the bars that exist now (this layout's map), else the static ones.
aether_thicknessf layout_scrollbar_intrinsic_reserve(const aether_layout_engine_s* engine,
    aether_layout_result_s* result, aether_node_s* element, const BoxStyleSnapshot& style);
