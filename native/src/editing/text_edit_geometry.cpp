#include "text_edit_geometry.h"

#include "text_segmentation.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace aether::editing {
namespace {

float round_half_up(float v) { return std::floor(v + 0.5f); }

// caret_rect.cc:41-48 (values in device pixels).
float clamp_and_round(float value, float min, float max) {
    const float min_ceil = std::ceil(min);
    const float max_floor = std::floor(max);
    if (min_ceil >= max_floor) return max_floor;
    return round_half_up(std::clamp(value, min_ceil, max_floor));
}

} // namespace

std::size_t caret_offset_for_hit_test(std::u16string_view value, float x, const boundary_x_fn& boundary_x) {
    const std::size_t length = value.size();
    if (length == 0 || !(x > 0.f)) return 0;   // OffsetForPosition: target_x <= 0 keeps character index 0
    // The grapheme boundaries of the value (state machines only, no measurer call).
    std::vector<std::size_t> boundaries{0};
    while (boundaries.back() < length) {
        std::size_t next = std::min(next_grapheme_boundary_of(value, boundaries.back()), length);
        if (next <= boundaries.back()) next = boundaries.back() + 1;
        boundaries.push_back(next);
    }
    const float total = boundary_x(length);
    if (x >= total) return length;   // past every run: left_character_index = characters_so_far = all characters
    // Largest boundary index i with boundary_x(boundaries[i]) <= x.
    std::size_t lo = 0, hi = boundaries.size() - 1;   // boundaries[hi] == length, x < total
    while (hi - lo > 1) {
        const std::size_t mid = lo + (hi - lo) / 2;
        if (boundary_x(boundaries[mid]) <= x) lo = mid; else hi = mid;
    }
    const float origin_x = boundary_x(boundaries[lo]);
    const float advance = boundary_x(boundaries[lo + 1]) - origin_x;
    // shape_result.cc:798-799: x - origin <= advance / 2 ? left : right
    return (x - origin_x <= advance / 2.f) ? boundaries[lo] : boundaries[lo + 1];
}

float bar_caret_width(float device_scale) {
    if (!(device_scale > 0.f)) device_scale = 1.f;
    // BarCaretWidth() is max(1, DPR) physical pixels = max(1 / DPR, 1) CSS px.
    return std::max(1.f / device_scale, 1.f);
}

caret_line_result compute_caret_in_line(const caret_line_input& in) {
    caret_line_result out;
    const float scale = in.device_scale > 0.f ? in.device_scale : 1.f;
    const bool overflow = in.text_width > in.container_width;
    // The line box starts at the inline start when the text overflows (CSS Align: unsafe alignment is not applied to overflowing lines).
    if (!overflow) {
        switch (in.text_align) {
        case caret_text_align::center: out.line_left = (in.container_width - in.text_width) / 2.f; break;
        case caret_text_align::right:
        case caret_text_align::end: out.line_left = in.container_width - in.text_width; break;
        default: break;
        }
    }
    const float line_right = out.line_left + in.text_width;
    // :213-217 caret_left = x - caret_width / 2 (the bar is centred on the boundary).
    float caret_left = out.line_left + in.prefix_x - in.caret_width / 2.f;
    const bool align_right = in.text_align == caret_text_align::right || in.text_align == caret_text_align::end;   // ShouldAlignCaretRight, LTR
    float lo, hi;
    if (align_right) {
        lo = std::min(0.f, out.line_left);
        hi = line_right - in.caret_width;
    } else {
        lo = out.line_left;
        // caret_rect.cc:258-262 limits the caret to max(fragment width, line box right) - caret width. Chrome 159 measures the end-of-text caret of
        // a value wider than the box at floor(text width) (scrollLeft = floor(prefix) - clientWidth for 36 typed characters, work/TEXT-EDIT/p1),
        // i.e. the line box offers one caret width past the text: the line right used here is text + caret width. The source of that extra
        // caret space was not located in the checkout; the number is measured, not derived (documented deviation).
        hi = std::max(in.container_width, line_right + in.caret_width) - in.caret_width;
    }
    out.caret_left = clamp_and_round(caret_left * scale, lo * scale, hi * scale) / scale;
    return out;
}

float reveal_scroll_offset(float rect_left, float rect_width, float scroll, float port_width, float max_scroll) {
    const float rect_right = rect_left + rect_width;
    float x = scroll;
    const bool visible = rect_left >= scroll && rect_right <= scroll + port_width;
    if (!visible) {
        // kClosestEdge: right when the rect is right of the port and smaller than it, else left (scroll_into_view_util.cc:847-904).
        if (rect_right > scroll + port_width && rect_width < port_width) x = rect_right - port_width;
        else x = rect_left;
    }
    return std::clamp(x, 0.f, std::max(0.f, max_scroll));
}

caret_vertical compute_caret_vertical(float line_top, float line_height, float ascent, float descent, float device_scale) {
    const float scale = device_scale > 0.f ? device_scale : 1.f;
    const float fragment = ascent + descent;
    const float leading = std::floor((line_height - fragment) / 2.f);
    const float top = line_top + leading;
    caret_vertical out;
    const float snapped_top = round_half_up(top * scale) / scale;
    const float snapped_bottom = round_half_up((top + fragment) * scale) / scale;
    out.top = snapped_top;
    out.height = std::max(snapped_bottom - snapped_top, 1.f / scale);
    return out;
}

} // namespace aether::editing
