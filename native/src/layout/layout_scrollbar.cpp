#include "layout_scrollbar.h"
#include "layout_internal.h"
#include <algorithm>
#include <cmath>

namespace {
// Commit 2 switches these on (scrollbar-width / scrollbar-gutter). Kept in one place on purpose.
constexpr bool k_standard_scrollbar_properties = false;

int32_t clamp_round(double value) {
    if (!(value > 0.0)) return 0;
    return static_cast<int32_t>(std::min(std::floor(value + 0.5), 4096.0));
}
// layout_custom_scrollbar_part.cc:121-134 ComputeWidth / ComputeHeight (integers, container 0, auto = theme thickness).
int32_t custom_thickness(int32_t size, int32_t minimum, int32_t maximum, int32_t theme) {
    const int32_t width = size < 0 ? theme : size;
    const int32_t lower = minimum < 0 ? 0 : minimum;
    const int32_t upper = maximum < 0 ? width : maximum;
    return std::max(lower, std::min(upper, width));
}
}

void layout_normalize_used_overflow(BoxStyleSnapshot& style) {
    const auto scrolls = [](int32_t overflow) { return overflow != AETHER_OVERFLOW_VISIBLE && overflow != AETHER_OVERFLOW_CLIP; };
    const bool x = scrolls(style.overflow_x), y = scrolls(style.overflow_y);
    if (x == y) return;
    // StyleAdjuster: the non-scrolling axis computes visible -> auto, clip -> hidden.
    if (!x) style.overflow_x = style.overflow_x == AETHER_OVERFLOW_CLIP ? AETHER_OVERFLOW_HIDDEN : AETHER_OVERFLOW_AUTO;
    if (!y) style.overflow_y = style.overflow_y == AETHER_OVERFLOW_CLIP ? AETHER_OVERFLOW_HIDDEN : AETHER_OVERFLOW_AUTO;
}

scrollbar_plan_s layout_scrollbar_plan(const aether_layout_engine_s* engine, const BoxStyleSnapshot& style) {
    scrollbar_plan_s plan;
    if (!engine || !engine->scrollbar_classic) return plan;
    if (style.display == AETHER_DISPLAY_NONE || style.display == AETHER_DISPLAY_TABLE) return plan; // Chrome: display:table never gets bars
    const auto scrolls = [](int32_t overflow) { return overflow == AETHER_OVERFLOW_AUTO || overflow == AETHER_OVERFLOW_SCROLL; };
    const bool sx = style.overflow_x == AETHER_OVERFLOW_SCROLL, sy = style.overflow_y == AETHER_OVERFLOW_SCROLL;
    plan.scroll_x = sx; plan.scroll_y = sy;
    plan.auto_x = style.overflow_x == AETHER_OVERFLOW_AUTO;
    plan.auto_y = style.overflow_y == AETHER_OVERFLOW_AUTO;
    const auto sb = style.scrollbar();
    const bool gutter = k_standard_scrollbar_properties && (sb.gutter & 1) &&
        style.overflow_y != AETHER_OVERFLOW_VISIBLE && style.overflow_y != AETHER_OVERFLOW_CLIP;
    if (!(scrolls(style.overflow_x) || scrolls(style.overflow_y) || gutter)) return plan;
    // Thickness. paint_layer_scrollable_area.cc:1766 scrollbar-width:none = no bars; a non-default standard property
    // disables the webkit pseudo (computed_style.cc:2514-2531 UsesStandardScrollbarStyle).
    const double auto_px = engine->scrollbar_auto_px;
    const double dpi = sb.dpi > 0.f ? sb.dpi : 1.f;
    const int32_t native = clamp_round(auto_px * dpi);                  // scrollbar_theme_fluent.cc:61-65
    const int32_t thin = clamp_round(auto_px * (2.0 / 3.0) * dpi);      // scrollbar_theme_aura.cc:62-63 (2/3)
    int32_t v = native, h = native;
    const bool standard = k_standard_scrollbar_properties && (sb.width_kind != 0 || sb.color_set != 0);
    if (k_standard_scrollbar_properties && sb.width_kind == 2) v = h = 0;
    else if (k_standard_scrollbar_properties && sb.width_kind == 1) v = h = thin;
    else if (sb.webkit && !standard) {
        v = sb.v_none ? 0 : custom_thickness(sb.v_width, sb.v_min, sb.v_max, native);
        h = sb.h_none ? 0 : custom_thickness(sb.h_height, sb.h_min, sb.h_max, native);
    }
    plan.thick_v = static_cast<float>(v);
    plan.thick_h = static_cast<float>(h);
    plan.left = style.direction_rtl();
    plan.possible = true;
    // Static reservation: overflow:scroll is always on, scrollbar-gutter:stable reserves the vertical bar.
    auto& reserve = plan.static_reserve;
    if (sy && v > 0) layout_scrollbar_add_bar(plan, reserve, true);
    if (sx && h > 0) layout_scrollbar_add_bar(plan, reserve, false);
    if (gutter && v > 0) {
        if (!(reserve.bars & 1)) layout_scrollbar_add_bar(plan, reserve, true);
        if (sb.gutter & 2) { // both-edges: the mirrored side as well (layout_box.cc:1511-1550)
            if (plan.left) reserve.inset.right = plan.thick_v; else reserve.inset.left = plan.thick_v;
        }
    }
    return plan;
}

void layout_scrollbar_add_bar(const scrollbar_plan_s& plan, scrollbar_reserve_s& reserve, bool vertical) {
    if (vertical) {
        if (reserve.bars & 1) return;
        reserve.bars |= 1;
        if (plan.left) { reserve.bars |= 4; reserve.inset.left = std::max(reserve.inset.left, plan.thick_v); }
        else reserve.inset.right = std::max(reserve.inset.right, plan.thick_v);
    } else {
        if (reserve.bars & 2) return;
        reserve.bars |= 2;
        reserve.inset.bottom = plan.thick_h;
    }
}

bool layout_scrollbar_axis_overflows(const aether_layout_box_s& box, bool horizontal) {
    const auto client = box.client_box();
    // "visible area" guard (paint_layer_scrollable_area.cc:1858-1868): an empty scrollport never grows a bar.
    if (!(client.width > 0.f) || !(client.height > 0.f)) return false;
    const float overflow = horizontal ? box.scroll.scrollable_overflow_x : box.scroll.scrollable_overflow_y;
    if (!(overflow > 0.f)) return false;
    // Engine overflow is measured against the content box; Blink compares the padding-box-relative extents.
    const auto& content = box.content_box;
    const float client_extent = horizontal ? client.width : client.height;
    const float base = horizontal ? content.width : content.height;
    const float padding = client_extent - base;
    const auto round_half_up = [](double value) { return std::floor(value + 0.5); };
    return round_half_up(double(base) + overflow + padding) > round_half_up(double(client_extent));
}

float layout_scrollbar_horizontal_reserve(const aether_layout_engine_s* engine,
    aether_layout_result_s* result, aether_node_s* element, const BoxStyleSnapshot& style) {
    const auto reserve = layout_scrollbar_intrinsic_reserve(engine, result, element, style);
    return reserve.left + reserve.right;
}

aether_thicknessf layout_scrollbar_intrinsic_reserve(const aether_layout_engine_s* engine,
    aether_layout_result_s* result, aether_node_s* element, const BoxStyleSnapshot& style) {
    if (!engine || !engine->scrollbar_classic || !element) return {};
    if (result) {
        const auto found = result->scrollbar_reserve_map.find(element);
        if (found != result->scrollbar_reserve_map.end()) return found->second;
    }
    BoxStyleSnapshot used = style;
    layout_normalize_used_overflow(used);
    return layout_scrollbar_plan(engine, used).static_reserve.inset;
}
