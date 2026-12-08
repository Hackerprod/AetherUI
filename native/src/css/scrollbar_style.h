#pragma once
#include <cstdint>

// SCROLL-GUTTER (ABI 0.47): the computed scrollbar sidecar of one element. Not inherited, no ABI exposure.
// Blink: core/style/computed_style.cc:2514-2531 HasCustomScrollbarStyle, core/layout/layout_custom_scrollbar_part.cc:100-197.
// Thickness fields are INTEGER device pixels already scaled by the document dpi_scale and truncated like
// MinimumValueForLength(...).ToInt() (-1 = auto/unset, percentages resolve to 0 because the container is 0).
struct scrollbar_style_s {
    int32_t width_kind = 0;   // scrollbar-width: 0 auto, 1 thin, 2 none
    int32_t gutter = 0;       // scrollbar-gutter: bit0 stable, bit1 both-edges
    int32_t color_set = 0;    // scrollbar-color != auto (a "standard style": disables ::-webkit-scrollbar)
    // The fields below are only populated for scroll containers (cascade epilogue); the B0 reject lists ignore them.
    int32_t webkit = 0;       // a plain ::-webkit-scrollbar rule matches (qualified forms alone never activate it)
    int32_t v_none = 0, h_none = 0;                 // display:none
    int32_t v_width = -1, v_min = -1, v_max = -1;   // vertical bar: width, min-width, max-width
    int32_t h_height = -1, h_min = -1, h_max = -1;  // horizontal bar: height, min-height, max-height
    float dpi = 1.f;          // document dpi_scale (only when a scroll container; native thickness = round(auto_px * dpi))
    friend bool operator==(const scrollbar_style_s& a, const scrollbar_style_s& b) noexcept {
        return a.width_kind == b.width_kind && a.gutter == b.gutter && a.color_set == b.color_set &&
            a.webkit == b.webkit && a.v_none == b.v_none && a.h_none == b.h_none &&
            a.v_width == b.v_width && a.v_min == b.v_min && a.v_max == b.v_max &&
            a.h_height == b.h_height && a.h_min == b.h_min && a.h_max == b.h_max && a.dpi == b.dpi;
    }
    friend bool operator!=(const scrollbar_style_s& a, const scrollbar_style_s& b) noexcept { return !(a == b); }
    // True when every B0-relevant (standard property) field is initial.
    bool standard_default() const noexcept { return width_kind == 0 && gutter == 0 && color_set == 0; }
};
