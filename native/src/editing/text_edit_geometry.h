#pragma once
// TEXT-EDIT P1: caret geometry rules of a single-line text control, independent of the host measurer.
//
// Blink references (third_party/blink/renderer):
//   core/layout/inline/caret_rect.cc:41-48 ClampAndRound, :186-228 ComputeLocalCaretRectAtTextOffset (caret_left = prefix x - width / 2, clamped
//       into the line box / container and rounded to a device pixel), :80-100 ShouldAlignCaretRight
//   core/frame/local_frame_view.cc:5701-5704 BarCaretWidth() = max(1, WindowToViewportScalar(1)) (one device pixel minimum, 1 DIP scaled by DPR)
//   platform/fonts/shaping/shape_result.cc:717-806 OffsetForPosition / CaretOffsetForHitTest (the caret goes to the nearer side of the clicked
//       cluster, the exact middle goes to the left one)
//   core/scroll/scroll_into_view_util.cc:818-925 GetScrollOffsetToExpose with ScrollAlignment::ToEdgeIfNeeded (frame_selection.cc:1440-1475
//       RevealSelection, editor.cc:525-533)
//   core/layout/inline/line_utils.cc:35-44 CalculateLeadingSpace (floor of the half leading) for the caret rect's vertical position
#include <cstddef>
#include <functional>
#include <string_view>

namespace aether::editing {

// x (CSS px, from the start of the text, no alignment, no scroll, no letter-spacing correction beyond what the callback adds) of the boundary
// at UTF-16 offset `offset` of the text (offset 0 = 0, offset == length = the whole text width).
using boundary_x_fn = std::function<float(std::size_t offset)>;

// shape_result.cc:790-800 CaretOffsetForHitTest at line-relative x: grapheme cells instead of glyph clusters (see the not-ported list: ligature
// carets). O(log n) callbacks.
std::size_t caret_offset_for_hit_test(std::u16string_view value, float x, const boundary_x_fn& boundary_x);

enum class caret_text_align { start, left, center, right, end };

struct caret_line_input {
    float container_width = 0.f;     // inner editor / content box width (CSS px)
    float text_width = 0.f;          // width of the whole line (CSS px)
    float prefix_x = 0.f;            // boundary_x(offset)
    caret_text_align text_align = caret_text_align::start;
    float caret_width = 1.f;         // BarCaretWidth in CSS px
    float device_scale = 1.f;        // device pixels per CSS px (the rounding grid)
};
struct caret_line_result {
    float line_left = 0.f;           // where the line box starts inside the container (text-align, 0 when the text overflows)
    float caret_left = 0.f;          // caret rect left, relative to the container, on the device pixel grid
};
// caret_rect.cc:186-228 + :236-262.
caret_line_result compute_caret_in_line(const caret_line_input& in);

// local_frame_view.cc:5701-5704 in CSS px: one device pixel at least, 1 DIP x DPR (== 1 CSS px at any device_scale >= 1).
float bar_caret_width(float device_scale);

// ScrollAlignment::ToEdgeIfNeeded for one axis and a rect that is either fully visible (no scroll) or not (closest edge, scroll_into_view_util.cc
// :842-859,:889-904). `port_width` is the visible width the scrollport offers the caret. Result clamped to [0, max_scroll].
float reveal_scroll_offset(float rect_left, float rect_width, float scroll, float port_width, float max_scroll);

// Vertical caret rect: top = line top + floor((line height - (ascent + descent)) / 2) (CalculateLeadingSpace), height = ascent + descent
// (the text fragment height, caret_rect.cc:185-228), both snapped like PaintCaret's ToPixelSnappedRect.
struct caret_vertical { float top = 0.f; float height = 0.f; };
caret_vertical compute_caret_vertical(float line_top, float line_height, float ascent, float descent, float device_scale);

} // namespace aether::editing
