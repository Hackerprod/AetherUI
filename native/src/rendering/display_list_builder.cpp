#include "html_ltr/session.h"
/* ── DisplayListBuilder — faithful port from DisplayListBuilder.cs ── */
#include "display_list_types.h"
#include "../layout/layout_types.h"
#include "../layout/layout_internal.h"
#include "../layout/scrollbar_geometry.h"
#include "../layout/form_controls.h"
#include "../css/style_map_types.h"
#include "../css/frozen_style.h"
#include "../css/style_c_export.h"
#include "../layout/operation_pin.h"
#include "../dom/dom_types.h"
#include "../abi/aether_abi.h"
#include "../dom/dom_types.h"
#include "../css/border_radii.h"
#include "../css/linear_gradient.h"
#include "border_painter.h"
#include "background_image_geometry.h"
#include "transform_matrix.h"
#include "stacking.h"
#include <aether/aether_text_edit.h>
#include "../editing/text_edit.h"
#include "../editing/text_edit_geometry.h"
#include "../layout/text_spacing.h"
#include "../css/text_transform.h"

#include <functional>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <stdexcept>
#include <vector>

using aether::style::ComputedStyleReadView;
using aether::style::BackgroundLayerReadView;
using aether::style::GradientReadView;
using aether::style::ReadOnlyArrayView;
using aether::rendering::IndexedReadRange;
using aether::rendering::GradientKernelReadView;
using aether::layout::BoxStylePolicy;

/* ─────────────────────────── helpers ────────────────────────────── */

static bool rect_is_empty(aether_rectf r) {
    return r.width <= 0 || r.height <= 0;
}

static void emit_fill_rounded_rect(std::vector<aether_paint_command_t>& cmds,
                                   aether_rectf rect, aether_corner_radii radii, aether_color_rgba color);

static aether_color_rgba apply_opacity(aether_color_rgba color, float opacity) {
    color.a = std::clamp(color.a * std::clamp(opacity, 0.f, 1.f), 0.f, 1.f);
    return color;
}

/* ── gradient/shadow copy helpers ─────────────────────────────────── */

struct paint_command_guard_s {
    aether_paint_command_t& command;
    bool owns = true;
    ~paint_command_guard_s() { if (owns) aether_paint_command_free(&command); }
    void release() { owns = false; }
};
struct paint_gradient_guard_s {
    aether_linear_gradient& gradient;
    ~paint_gradient_guard_s() { aether_linear_gradient_free(&gradient); }
};
static char* checked_strdup(const char* text) {
    if (!text) return nullptr;
    auto* copy = aether::strdup(text);
    if (!copy) throw std::bad_alloc();
    return copy;
}

static aether_linear_gradient copy_gradient(const aether_linear_gradient& src) {
    aether_linear_gradient g = src;
    if (src.stop_count > 0 && src.stops) {
        g.stops = static_cast<aether_gradient_stop*>(std::malloc(sizeof(aether_gradient_stop) * src.stop_count));
        if (!g.stops) throw std::bad_alloc();
        std::memcpy(g.stops, src.stops, sizeof(aether_gradient_stop) * src.stop_count);
    }
    return g;
}

static bool resolve_gradient_for_paint(const aether_display_list_builder_s* builder,
                                       GradientReadView source,
                                       aether_rectf gradient_rect, float font_size,
                                       aether_linear_gradient* resolved) {
    aether_linear_gradient_resolution_context_s context{};
    context.gradient_rect = gradient_rect;
    context.font_size = font_size;
    context.root_font_size = builder->root_font_size;
    context.viewport_width = builder->viewport.width;
    context.viewport_height = builder->viewport.height;
    context.scale_quarters = 4; // Ciclo 16 (M11, Rev 4): las paradas planas ya son
                                // físicas (:991); la escala de sesión las duplicaría.
    return builder->opacity_events
        ? aether_linear_gradient_resolve_native_srgb(GradientKernelReadView(source), context, resolved)
        : aether_linear_gradient_resolve(GradientKernelReadView(source), context, resolved);
}

/* ── background-clip: text ─────────────────────────────────────────── */
// The background positioning area of the text gradient of `owner`, an inline
// element of `parent` that `item` (a fragment or an atomic box) is in. An inline
// element has no box of its own; its area is its fragments' lines laid end to
// end (box-decoration-break: slice), seen from this item's line.
static aether_rectf inline_text_gradient_area(const aether_layout_box_s* item, const aether_node_s* owner,
                                              const aether_layout_box_s* parent) {
    const auto extent = [](const aether_layout_box_s* box) { return box->kind == LAYOUT_BOX_TEXT ? box->content_box : box->margin_box; };
    aether_rectf area = extent(item);
    if (!parent) return area;
    const auto inside = [&](const aether_layout_box_s* box) {
        if (box->ellipsis_hidden) return false;
        for (const auto* node = box->element; node && node != parent->element; node = node->parent)
            if (node == owner) return true;
        return false;
    };
    float before = 0.f, total = 0.f, line_left = 0.f, line_right = 0.f, own_left = area.x;
    bool open = false, own_line = false;
    const auto close = [&] {
        if (own_line) { before = total; own_left = line_left; own_line = false; }
        if (open) total += line_right - line_left;
        open = false;
    };
    for (const auto* box : parent->children) {
        if (!inside(box)) continue;
        const auto rect = extent(box);
        if (open && rect.x < line_right - .5f) close();
        if (!open) { line_left = rect.x; line_right = rect.x; open = true; }
        line_right = std::max(line_right, rect.x + rect.width);
        if (box == item) own_line = true;
    }
    close();
    if (total > 0.f) { area.x = own_left - before; area.width = total; }
    return area;
}

// The text gradient that the text of `box` shows: its own, that of an inline
// element between it and `parent` (its layout parent), or the one `parent` hands
// down. The background is clipped to the text of the element and of its in-flow
// and floated descendants, so an absolute or fixed box starts without one.
static text_clip_s text_clip_for(const aether_display_list_builder_s* builder, const aether_layout_box_s* box,
                                 ComputedStyleReadView view, const aether_layout_box_s* parent, const text_clip_s& inherited) {
    const bool text = box->kind == LAYOUT_BOX_TEXT;
    if (!text) {
        // padding box: background-origin: padding-box
        if (view.scalars().has_text_gradient) return {box->element, view, box->padding_box};
        if (view.scalars().position == AETHER_POSITION_ABSOLUTE || view.scalars().position == AETHER_POSITION_FIXED) return {};
    }
    if (!parent) return inherited;
    const auto* node = box->element;
    if (text && node && node != parent->element && view.scalars().has_text_gradient)
        return {node, view, inline_text_gradient_area(box, node, parent)};
    if (node && node != parent->element) node = node->parent;
    for (; node && node != parent->element; node = node->parent) {
        const auto style = builder->style_pin->lookup().lookup_node(node);
        if (!style || style->scalars().display != AETHER_DISPLAY_INLINE) break;
        if (style->scalars().has_text_gradient) return {node, style, inline_text_gradient_area(box, node, parent)};
    }
    return inherited;
}

// A text command has one rect, for its glyphs and for its gradient line. Rewrites
// a gradient resolved for `area` as the same colours over `rect`: the stops move
// to the gradient line of `rect`, and where it cuts the ramp a stop takes the
// colour of the ramp there (premultiplied interpolation, as CSS). Never needs
// more stops than it has.
static void rebase_gradient(aether_linear_gradient& gradient, aether_rectf area, aether_rectf rect) {
    const double dx = gradient.direction_x, dy = gradient.direction_y;
    const auto line = [&](aether_rectf r) { return std::abs(r.width * dx) + std::abs(r.height * dy); };
    const double whole = line(area), own = line(rect);
    if (gradient.stop_count < 2 || !(whole > 0.) || !(own > 0.)) return;
    const double span = own / whole;
    const double start = ((double(rect.x) + rect.width / 2. - area.x - area.width / 2.) * dx +
                          (double(rect.y) + rect.height / 2. - area.y - area.height / 2.) * dy) / whole + .5 - span / 2.;
    const double end = start + span;
    if (std::abs(start) < 1e-6 && std::abs(end - 1.) < 1e-6) return;
    const std::vector<aether_gradient_stop> stops(gradient.stops, gradient.stops + gradient.stop_count);
    // The stop at `at`; on a hard transition, its side after (or before) it.
    const auto cut = [&](double at, bool after, float offset) {
        size_t next = 0;
        while (next < stops.size() && (after ? stops[next].offset <= at : stops[next].offset < at)) ++next;
        aether_gradient_stop out = stops[next == 0 ? 0 : next - 1];
        if (next > 0 && next < stops.size()) {
            const auto& a = stops[next - 1]; const auto& b = stops[next];
            const float t = float((at - a.offset) / (double(b.offset) - a.offset));
            const float alpha = a.color.a + (b.color.a - a.color.a) * t;
            const auto mix = [&](float u, float v) {
                const float value = u * a.color.a + (v * b.color.a - u * a.color.a) * t;
                return alpha > 0.f ? std::clamp(value / alpha, 0.f, 1.f) : 0.f;
            };
            out.color = {mix(a.color.r, b.color.r), mix(a.color.g, b.color.g), mix(a.color.b, b.color.b), alpha};
        }
        out.position = {}; out.has_position = AETHER_FALSE; out.offset = offset;
        return out;
    };
    int32_t count = 0;
    const bool cut_start = stops.front().offset <= start, cut_end = stops.back().offset >= end;
    if (cut_start) gradient.stops[count++] = cut(start, true, 0.f);
    for (const auto& stop : stops) {
        if (stop.offset <= start || stop.offset >= end) continue;
        gradient.stops[count] = stop;
        gradient.stops[count++].offset = float(std::clamp((stop.offset - start) / span, 0., 1.));
    }
    if (cut_end) gradient.stops[count++] = cut(end, false, 1.f);
    // Past either end of the ramp: one flat colour, as two equal stops.
    if (count == 1) { gradient.stops[1] = gradient.stops[0]; gradient.stops[0].offset = 0.f; gradient.stops[1].offset = 1.f; count = 2; }
    gradient.stop_count = count;
}

/* ── command emitters ─────────────────────────────────────────────── */

static void emit_fill_rounded_rect(std::vector<aether_paint_command_t>& cmds,
                                    aether_rectf rect, aether_corner_radii radii, aether_color_rgba color) {
    aether_paint_command_t cmd{};
    paint_command_guard_s guard{cmd};
    cmd.tag = AETHER_PAINT_FILL_ROUNDED_RECT;
    cmd.data.fill_rounded_rect = {rect, radii, color};
    cmds.push_back(cmd);
    guard.release();
}

static void emit_fill_rounded_rect_gradient(std::vector<aether_paint_command_t>& cmds,
                                             aether_rectf rect, aether_corner_radii radii,
                                             const aether_linear_gradient& gradient, float opacity,
                                             aether_rectf gradient_rect = {}) {
    aether_paint_command_t cmd{};
    paint_command_guard_s guard{cmd};
    cmd.tag = AETHER_PAINT_FILL_ROUNDED_RECT_GRADIENT;
    if (gradient_rect.width <= 0.f || gradient_rect.height <= 0.f) gradient_rect = rect;
    cmd.data.fill_rounded_rect_gradient = {rect, radii, gradient_rect, copy_gradient(gradient), opacity};
    cmds.push_back(cmd);
    guard.release();
}

static void emit_draw_background_image(std::vector<aether_paint_command_t>& cmds, aether_rectf rect,
                                       BackgroundLayerReadView layer_view, float opacity,
                                       aether_rectf source_rect = {}, aether_rectf destination_rect = {},
                                       aether_bool_t has_resolved_geometry = AETHER_FALSE) {
    aether_paint_command_t cmd{};
    paint_command_guard_s guard{cmd};
    cmd.tag = AETHER_PAINT_DRAW_BACKGROUND_IMAGE;
    const auto& layer = layer_view.scalars;
    cmd.data.draw_background_image.source = checked_strdup(layer_view.image_source.c_str());
    cmd.data.draw_background_image.paint_rect = rect;
    cmd.data.draw_background_image.position_x = layer.position_x;
    cmd.data.draw_background_image.position_y = layer.position_y;
    cmd.data.draw_background_image.size_kind = layer.size_kind;
    cmd.data.draw_background_image.size_x = layer.size_x;
    cmd.data.draw_background_image.size_y = layer.size_y;
    cmd.data.draw_background_image.repeat_x = layer.repeat_x;
    cmd.data.draw_background_image.repeat_y = layer.repeat_y;
    cmd.data.draw_background_image.opacity = opacity;
    cmd.data.draw_background_image.source_rect = source_rect;
    cmd.data.draw_background_image.destination_rect = destination_rect;
    cmd.data.draw_background_image.has_resolved_geometry = has_resolved_geometry;
    cmds.push_back(cmd);
    guard.release();
}

static void emit_apply_backdrop_filter(std::vector<aether_paint_command_t>& cmds,
                                       aether_rectf rect, aether_corner_radii radii,
                                       ReadOnlyArrayView<aether_backdrop_filter> filters) {
    if (filters.empty()) return;
    aether_paint_command_t cmd{};
    paint_command_guard_s guard{cmd};
    cmd.tag = AETHER_PAINT_APPLY_BACKDROP_FILTER;
    cmd.data.apply_backdrop_filter.rect = rect;
    cmd.data.apply_backdrop_filter.radii = radii;
    auto& output = cmd.data.apply_backdrop_filter.filters;
    output.items = static_cast<aether_backdrop_filter*>(std::malloc(sizeof(aether_backdrop_filter) * filters.size()));
    if (!output.items) throw std::bad_alloc();
    output.count = static_cast<int32_t>(filters.size());
    for (size_t index = 0; index < filters.size(); ++index) output.items[index] = filters[index];
    cmds.push_back(cmd);
    guard.release();
}

static void emit_draw_box_shadow(std::vector<aether_paint_command_t>& cmds,
                                  aether_rectf rect, aether_corner_radii radii, aether_shadow shadow) {
    aether_paint_command_t cmd{};
    paint_command_guard_s guard{cmd};
    cmd.tag = AETHER_PAINT_DRAW_BOX_SHADOW;
    cmd.data.draw_box_shadow = {rect, radii, shadow};
    cmds.push_back(cmd);
    guard.release();
}

static void emit_stroke_rounded_rect(std::vector<aether_paint_command_t>& cmds,
                                      aether_rectf rect, aether_corner_radii radii, float stroke_width, aether_color_rgba color) {
    aether_paint_command_t cmd{};
    paint_command_guard_s guard{cmd};
    cmd.tag = AETHER_PAINT_STROKE_ROUNDED_RECT;
    cmd.data.stroke_rounded_rect = {rect, radii, stroke_width, color};
    cmds.push_back(cmd);
    guard.release();
}

static void emit_draw_text(std::vector<aether_paint_command_t>& cmds,
                            const char* text, aether_rectf rect,
                            const char* font_family, float font_size, int32_t font_weight,
                            int32_t text_align, aether_color_rgba color, bool wrap, float letter_spacing = 0.f) {
    aether_paint_command_t cmd{};
    paint_command_guard_s guard{cmd};
    cmd.tag = AETHER_PAINT_DRAW_TEXT;
    cmd.data.draw_text.text = checked_strdup(text);
    cmd.data.draw_text.rect = rect;
    strncpy(cmd.data.draw_text.font_family, font_family, sizeof(cmd.data.draw_text.font_family) - 1);
    cmd.data.draw_text.font_size = font_size;
    cmd.data.draw_text.font_weight = font_weight;
    cmd.data.draw_text.text_align = text_align;
    cmd.data.draw_text.color = color;
    cmd.data.draw_text.wrap = wrap ? AETHER_TRUE : AETHER_FALSE;
    cmd.data.draw_text.letter_spacing = letter_spacing;
    cmds.push_back(cmd);
    guard.release();
}

static void emit_draw_text_gradient(std::vector<aether_paint_command_t>& cmds,
                                     const char* text, aether_rectf rect,
                                     const char* font_family, float font_size, int32_t font_weight,
                                     int32_t text_align, const aether_linear_gradient& gradient, float opacity,
                                     float letter_spacing = 0.f) {
    aether_paint_command_t cmd{};
    paint_command_guard_s guard{cmd};
    cmd.tag = AETHER_PAINT_DRAW_TEXT_GRADIENT;
    cmd.data.draw_text_gradient.text = checked_strdup(text);
    cmd.data.draw_text_gradient.rect = rect;
    strncpy(cmd.data.draw_text_gradient.font_family, font_family, sizeof(cmd.data.draw_text_gradient.font_family) - 1);
    cmd.data.draw_text_gradient.font_size = font_size;
    cmd.data.draw_text_gradient.font_weight = font_weight;
    cmd.data.draw_text_gradient.text_align = text_align;
    cmd.data.draw_text_gradient.gradient = copy_gradient(gradient);
    cmd.data.draw_text_gradient.opacity = opacity;
    cmd.data.draw_text_gradient.letter_spacing = letter_spacing;
    cmds.push_back(cmd);
    guard.release();
}

static void emit_draw_text_shadow(std::vector<aether_paint_command_t>& cmds,
                                  const char* text, aether_rectf rect,
                                  const char* font_family, float font_size, int32_t font_weight,
                                  int32_t text_align, aether_shadow shadow, bool wrap, float letter_spacing = 0.f) {
    aether_paint_command_t cmd{};
    paint_command_guard_s guard{cmd};
    cmd.tag = AETHER_PAINT_DRAW_TEXT_SHADOW;
    cmd.data.draw_text_shadow.text = checked_strdup(text);
    cmd.data.draw_text_shadow.rect = rect;
    strncpy(cmd.data.draw_text_shadow.font_family, font_family, sizeof(cmd.data.draw_text_shadow.font_family) - 1);
    cmd.data.draw_text_shadow.font_size = font_size;
    cmd.data.draw_text_shadow.font_weight = font_weight;
    cmd.data.draw_text_shadow.text_align = text_align;
    cmd.data.draw_text_shadow.shadow = shadow;
    cmd.data.draw_text_shadow.wrap = wrap ? AETHER_TRUE : AETHER_FALSE;
    cmd.data.draw_text_shadow.letter_spacing = letter_spacing;
    cmds.push_back(cmd);
    guard.release();
}

static void emit_text_shadows(std::vector<aether_paint_command_t>& cmds,
                              ComputedStyleReadView view,
                              const char* text, aether_rectf rect,
                              int32_t text_align, bool wrap,
                              float opacity) {
    const auto& style = view.scalars();
    const auto shadows = view.text_shadows();
    if (shadows.empty()) return;

    // Painter's order is back-to-front. The first CSS shadow is closest to
    // the glyph and therefore has to be emitted last among the shadows.
    for (size_t index = shadows.size(); index-- > 0;) {
        auto shadow = shadows[index];
        shadow.color = apply_opacity(shadow.color, opacity);
        emit_draw_text_shadow(cmds, text, rect, style.text_family(), style.font_size,
                              style.font_weight, text_align, shadow, wrap, style.letter_spacing);
    }
}

static void emit_push_clip(std::vector<aether_paint_command_t>& cmds, aether_rectf rect, aether_corner_radii radii) {
    aether_paint_command_t cmd{};
    paint_command_guard_s guard{cmd};
    cmd.tag = AETHER_PAINT_PUSH_CLIP;
    cmd.data.push_clip = {rect, radii};
    cmds.push_back(cmd);
    guard.release();
}

static void emit_pop_clip(std::vector<aether_paint_command_t>& cmds) {
    aether_paint_command_t cmd{};
    paint_command_guard_s guard{cmd};
    cmd.tag = AETHER_PAINT_POP_CLIP;
    cmds.push_back(cmd);
    guard.release();
}

static void emit_push_transform(std::vector<aether_paint_command_t>& cmds, aether_transform_matrix matrix) {
    aether_paint_command_t cmd{};
    paint_command_guard_s guard{cmd};
    cmd.tag = AETHER_PAINT_PUSH_TRANSFORM;
    cmd.data.push_transform = {matrix};
    cmds.push_back(cmd);
    guard.release();
}

static void emit_pop_transform(std::vector<aether_paint_command_t>& cmds) {
    aether_paint_command_t cmd{};
    paint_command_guard_s guard{cmd};
    cmd.tag = AETHER_PAINT_POP_TRANSFORM;
    cmds.push_back(cmd);
    guard.release();
}
static void emit_push_scroll_offset(std::vector<aether_paint_command_t>& cmds, int64_t id) { aether_paint_command_t c{}; c.tag=AETHER_PAINT_PUSH_SCROLL_OFFSET; c.data.push_scroll_offset={id}; cmds.push_back(c); }
static void emit_pop_scroll_offset(std::vector<aether_paint_command_t>& cmds) { aether_paint_command_t c{}; c.tag=AETHER_PAINT_POP_SCROLL_OFFSET; cmds.push_back(c); }
static void emit_draw_scrollbar_chrome(std::vector<aether_paint_command_t>& cmds, int64_t id) { aether_paint_command_t c{}; c.tag=AETHER_PAINT_DRAW_SCROLLBAR_CHROME; c.data.draw_scrollbar_chrome={id}; cmds.push_back(c); }
static void emit_begin_paint_chunk(std::vector<aether_paint_command_t>& cmds, int64_t id) { if (id <= 0) return; aether_paint_command_t c{}; c.tag=AETHER_PAINT_BEGIN_PAINT_CHUNK; c.data.paint_chunk={id}; cmds.push_back(c); }
static void emit_end_paint_chunk(std::vector<aether_paint_command_t>& cmds, int64_t id) { if (id <= 0) return; aether_paint_command_t c{}; c.tag=AETHER_PAINT_END_PAINT_CHUNK; c.data.paint_chunk={id}; cmds.push_back(c); }
static void emit_begin_opacity_group(std::vector<aether_paint_command_t>& cmds, uint64_t id, uint64_t parent, float opacity) { aether_paint_command_t c{}; c.tag=AETHER_PAINT_BEGIN_OPACITY_GROUP; c.data.opacity_group={id,parent,opacity}; cmds.push_back(c); }
static void emit_end_opacity_group(std::vector<aether_paint_command_t>& cmds, uint64_t id, uint64_t parent, float opacity) { aether_paint_command_t c{}; c.tag=AETHER_PAINT_END_OPACITY_GROUP; c.data.opacity_group={id,parent,opacity}; cmds.push_back(c); }
// Public opacity groups nest at most this deep (the preparation kernel's limit);
// deeper opacity is folded into the commands as without groups.
constexpr std::size_t max_public_opacity_depth = 8;

/* ══════════════════════════════════════════════════════════════════════
   DisplayListBuilder — walks LayoutBox tree, emits paint commands
   ══════════════════════════════════════════════════════════════════════ */

static ComputedStyleReadView style_for_box(const aether_display_list_builder_s* builder,
                                          const aether_layout_box_s* box) {
    return builder->style_pin->lookup().lookup_box(*box, BoxStylePolicy::effective_map);
}

template<class Callback>
static auto checked_paint_callback(aether_display_list_builder_s* builder, Callback&& callback) {
    const aether::layout::CallbackEpochGuard selected(builder->style_pin->selected_version());
    const aether::layout::CallbackEpochGuard base(builder->style_pin->base_version());
    const aether::layout::CallbackEpochGuard document(builder->style_pin->document_lifetime());
    auto result = callback();
    if (!selected.valid() || !base.valid() || !document.valid() || !builder->style_pin->structure_valid())
        throw std::runtime_error("DOM mutated during paint callback");
    return result;
}

static void paint_box(aether_display_list_builder_s* builder,
                      aether_layout_box_s* box,
                      aether_node_s* focused_element,
                      const paint_context_s& parent_ctx,
                      std::vector<aether_paint_command_t>& cmds);

static void paint_box_shadows(aether_display_list_builder_s* builder,
                               aether_layout_box_s* box,
                               std::vector<aether_paint_command_t>& cmds);

static void paint_background_and_border(aether_display_list_builder_s* builder, aether_layout_box_s* box,
                                         bool suppress_background, const paint_context_s& ctx,
                                         std::vector<aether_paint_command_t>& cmds);
static void paint_table_part_background(aether_display_list_builder_s* builder, aether_layout_box_s* box,
                                        const paint_context_s& ctx, std::vector<aether_paint_command_t>& cmds);
static void paint_table_collapsed_edges(aether_layout_box_s* box, const paint_context_s& ctx,
                                        std::vector<aether_paint_command_t>& cmds);

static bool box_has_scrollbar_chrome(const aether_display_list_builder_s* builder,
                                     aether_layout_box_s* box);

// Keep the private callback frame out of each recursive paint_box activation.
// Only the nonrecursive atomic-control branch needs this stack storage.
#if defined(_MSC_VER)
#define AETHER_PAINT_CONTROL_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define AETHER_PAINT_CONTROL_NOINLINE __attribute__((noinline))
#else
#define AETHER_PAINT_CONTROL_NOINLINE
#endif

static AETHER_PAINT_CONTROL_NOINLINE void paint_control(aether_display_list_builder_s* builder,
                           aether_layout_box_s* box,
                           aether_node_s* focused_element,
                           const paint_context_s& ctx,
                           std::vector<aether_paint_command_t>& cmds);

/* ── native checkbox / radio painter (UA-CB) ───────────────────────── */
/* Blink paints the theme part in UNZOOMED space (theme_painter_default.cc:926-941 ApplyZoomToRect), so every constant scales
   with the document device scale (box->checkable_scale, the style environment dpi_scale). Geometry: ui/native_theme/native_theme_base.cc:1082-1137 PaintCheckboxRadioCommon
   (largest centred square, <= 2 px: one border-coloured square, background inset kBorderWidth*0.2, 1 px border stroke inset 0.5,
   no border for a checked checkbox), :599-648 PaintCheckbox (accent rrect, white polyline (0.2w,cy) -> +(0.2w,0.2h) ->
   (w-0.2w, y+0.2h) of width 0.16h), :909-935 PaintRadio (dot inset 0.2), :115-129 radii (checkbox 2, radio size/2). The rect is
   snapped like paint/theme_painter.cc:62-72 SnapRectForPaint (origin and size rounded independently). Colours are Chrome 159
   pixel measurements (the ColorProvider ids are outside the sparse checkout); the author background/border/colour are not used. */
static aether_corner_radii uniform_corner_radii(float r) { return {r, r, r, r, r, r, r, r}; }

static void paint_native_checkable(aether_display_list_builder_s* builder, aether_layout_box_s* box,
                                   const paint_context_s& ctx, std::vector<aether_paint_command_t>& cmds)
{
    (void)builder;
    const float sc = box->checkable_scale;
    const auto snap = [](float v) { return std::floor(v + 0.5f); };
    const aether_rectf r{snap(box->border_box.x), snap(box->border_box.y), snap(box->border_box.width), snap(box->border_box.height)};
    const float s = std::min(r.width, r.height);
    if (!(s > 0.f)) return;
    const aether_rectf sq{r.x + (r.width - s) / 2.f, r.y + (r.height - s) / 2.f, s, s};
    const bool radio = box->checkable_kind == AETHER_CHECKABLE_RADIO;
    const bool checked = box->checkable_checked, disabled = box->checkable_disabled;
    const auto color = [&](float r8, float g8, float b8, float a) {
        return apply_opacity({r8 / 255.f, g8 / 255.f, b8 / 255.f, a}, ctx.effective_opacity);
    };
    // Enabled: exact. Disabled: translucent (Blink PaintLightenLayer, native_theme_base.cc:483-498) flattened to one colour per part,
    // refitted on the samples over #fff and #0a0a0a (work/UA-CB/scratch/m1.png, m2.png), within +-2 levels.
    const auto background = disabled ? color(245, 245, 245, .68f) : color(255, 255, 255, 1.f);
    const auto border = disabled ? color(190, 190, 190, .69f) : color(118, 118, 118, 1.f);          // #767676
    const auto accent = disabled ? color(196, 196, 196, .78f) : color(0, 117, 255, 1.f);            // #0075ff
    const auto mark = disabled ? color(255, 255, 255, .58f) : color(255, 255, 255, 1.f);
    if (s <= 2.f * sc) {
        emit_fill_rounded_rect(cmds, sq, {}, border);
        return;
    }
    const float radius = radio ? s / 2.f : 2.f * sc;
    const auto inset = [](aether_rectf rc, float d) { return aether_rectf{rc.x + d, rc.y + d, rc.width - 2.f * d, rc.height - 2.f * d}; };
    const auto radius_in = [&](float d) { return std::max(0.f, radius - d); };
    const bool fill_whole = checked && !radio;   // a checked checkbox has no border: the accent rrect covers the square
    if (!(fill_whole && disabled))                // the translucent disabled fill replaces, not overlays, the white underlay
        emit_fill_rounded_rect(cmds, inset(sq, 0.2f * sc), uniform_corner_radii(radius_in(0.2f * sc)), background);
    if (fill_whole) {
        emit_fill_rounded_rect(cmds, sq, uniform_corner_radii(radius), accent);
        // Check mark: two butt-capped segments of width 0.16s as rotated rects, plus a disc at the join shifted 0.2 css px along the
        // outer bisector (the validator measured the worst pixel against Chrome's miter join: 31% -> 15%).
        struct pt { float x, y; };
        const pt p0{sq.x + 0.2f * s, sq.y + s / 2.f}, p1{p0.x + 0.2f * s, p0.y + 0.2f * s}, p2{sq.x + s - 0.2f * s, sq.y + 0.2f * s};
        const float width = 0.16f * s;
        const auto segment = [&](pt a, pt b) {
            const float dx = b.x - a.x, dy = b.y - a.y, len = std::sqrt(dx * dx + dy * dy);
            if (!(len > 0.f)) return;
            const float cs = dx / len, sn = dy / len, cx = (a.x + b.x) / 2.f, cy = (a.y + b.y) / 2.f;
            emit_push_transform(cmds, {cs, sn, -sn, cs, cx - cx * cs + cy * sn, cy - cx * sn - cy * cs});
            emit_fill_rounded_rect(cmds, {cx - len / 2.f, cy - width / 2.f, len, width}, {}, mark);
            emit_pop_transform(cmds);
        };
        segment(p0, p1);
        segment(p1, p2);
        const auto unit = [](pt from, pt to) {
            const float dx = to.x - from.x, dy = to.y - from.y, len = std::sqrt(dx * dx + dy * dy);
            return pt{dx / len, dy / len};
        };
        const pt a = unit(p1, p0), b = unit(p1, p2);
        pt outward{-(a.x + b.x), -(a.y + b.y)};
        const float ol = std::sqrt(outward.x * outward.x + outward.y * outward.y);
        const float shift = 0.2f / 13.f * s;
        if (ol > 0.f) { outward.x = outward.x / ol * shift; outward.y = outward.y / ol * shift; }
        const float dr = width / 2.f;
        emit_fill_rounded_rect(cmds, {p1.x + outward.x - dr, p1.y + outward.y - dr, 2.f * dr, 2.f * dr}, uniform_corner_radii(dr), mark);
        return;
    }
    // Unchecked checkbox / any radio: 1 px border stroke inset 0.5 (checked radio: accent ring plus an accent dot inset 0.2s).
    const auto ring = checked ? (disabled ? border : accent) : border;
    emit_stroke_rounded_rect(cmds, inset(sq, 0.5f * sc), uniform_corner_radii(radius_in(0.5f * sc)), sc, ring);
    if (radio && checked)
        emit_fill_rounded_rect(cmds, inset(sq, 0.2f * s), uniform_corner_radii(radius_in(0.2f * s)), accent);
}

/* ── paint_children (stacking-aware emission) ─────────────────────── */

/* Emits a container's children. When no element child carries an explicit
   (non-auto) z-index the children paint in exact DOM order — byte-identical
   to the pre-z-index pipeline. Otherwise they are reordered by CSS paint
   class (negative -> in-flow -> auto -> positive), ascending z-index within
   the negative/positive classes, and DOM order everywhere else.
   Hit testing traverses the same local order in reverse. */
static void paint_children(aether_display_list_builder_s* builder,
                           aether_layout_box_s* box,
                           aether_node_s* focused_element,
                           const paint_context_s& ctx,
                           std::vector<aether_paint_command_t>& cmds)
{
    const auto items = layout_children_paint_order(box, builder->style_pin->lookup(), BoxStylePolicy::effective_map);
    if (items.empty()) {
        for (auto* child : box->children) {
            paint_box(builder, child, focused_element, ctx, cmds);
        }
        return;
    }
    for (const auto& item : items) {
        paint_box(builder, box->children[item.dom_index], focused_element, ctx, cmds);
    }
}

// What the ancestors of an isolated subtree hand down to it: only the text
// gradient, which its text needs to be seen at all.
static paint_context_s isolated_context(const aether_display_list_builder_s* builder, const aether_layout_box_s* box) {
    std::vector<const aether_layout_box_s*> chain;
    for (auto* node = box->element ? box->element->parent : nullptr; node; node = node->parent) {
        const auto* owner = builder->layout->find_primary_box(node);
        if (owner && owner->kind == LAYOUT_BOX_ELEMENT) chain.push_back(owner);
    }
    paint_context_s ctx;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        ctx.text_clip = text_clip_for(builder, *it, style_for_box(builder, *it), ctx.element_box, ctx.text_clip);
        ctx.element_box = *it;
    }
    return ctx;
}

/* ── paint_box (core recursive) ───────────────────────────────────── */

static void paint_box(aether_display_list_builder_s* builder,
                      aether_layout_box_s* box,
                      aether_node_s* focused_element,
                      const paint_context_s& parent_ctx,
                      std::vector<aether_paint_command_t>& cmds)
{
    if (box->ellipsis_hidden) return;   // P0-07: cut off by text-overflow, before any chunk/clip push
    const auto view = style_for_box(builder, box);
    const auto& style = view.scalars();
    if (style.display == AETHER_DISPLAY_NONE) return;
    const bool visible = builder->style_pin->lookup().presentation(*box, BoxStylePolicy::effective_map).visible;
    const bool empty_border_box = rect_is_empty(box->border_box);
    const bool has_paint_chunk = box->kind == LAYOUT_BOX_ELEMENT &&
        box->element && box->element->style_node_id > 0;
    if (has_paint_chunk) emit_begin_paint_chunk(cmds, box->element->style_node_id);

    // Build this box's paint context: the single source of truth for the paint
    // calls below and for what descendants inherit. Live CSS transitions.
    // Opacity overrides apply to any box whose element carries an active
    // transition (element, control, and text fragments all borrow their owning
    // element's opacity), while the transform override is restricted to element
    // boxes: text fragments never emit their own transform bracket. Without a
    // runtime set, this is a byte-identical no-op.
    paint_context_s ctx;
    float own_opacity = box->visual_sample_valid ? box->visual_opacity : style.opacity;
    if (!box->visual_sample_valid && box->element && builder->transition_runtime) {
        (void)aether_transition_runtime_opacity_override(
            builder->transition_runtime, box->element, &own_opacity);
    }
    // A text fragment borrows its element's style. When that element has a box,
    // it is the one painting this fragment and its opacity (group or inherited)
    // is already there: applying it again would square it. An inline element has
    // no box, so its fragments carry its opacity.
    if (box->kind == LAYOUT_BOX_TEXT && box->element && parent_ctx.element_box &&
        parent_ctx.element_box->element == box->element) own_opacity = 1.f;
    // CSS opacity applies to the element's whole subtree (it creates a stacking
    // context in Chrome): multiply this box's own opacity (with any live
    // transition override) by the accumulated opacity of its ancestors.
    const bool native = builder->opacity_events != nullptr;
    if(native && (style.position==AETHER_POSITION_FIXED || style.position==AETHER_POSITION_ABSOLUTE)) {
        // The native tree traversal can scroll a positioned descendant with its
        // transformed owner, but cannot escape an intervening clip/scroll scope.
        bool transformed_owner = false, intervening_clip = false;
        for (auto* ancestor = box->element ? box->element->parent : nullptr; ancestor; ancestor=ancestor->parent) {
            if (builder->layout->effective_fixed_container_nodes.count(ancestor)) { transformed_owner=true; break; }
            const auto* owner=builder->layout->find_primary_box(ancestor);
            if (owner && style.position==AETHER_POSITION_ABSOLUTE && owner->style.position!=AETHER_POSITION_STATIC) break;
            if (owner && owner!=builder->layout->root &&
                (owner->style.overflow_x!=AETHER_OVERFLOW_VISIBLE || owner->style.overflow_y!=AETHER_OVERFLOW_VISIBLE))
                intervening_clip = true;
        }
        if (intervening_clip && (transformed_owner || style.position==AETHER_POSITION_FIXED))
            throw std::runtime_error("positioned escape from intermediate clip unsupported");
        if (style.position==AETHER_POSITION_FIXED && !transformed_owner && builder->native_scroll_depth)
            throw std::runtime_error("fixed under scroll unsupported");
    }
    if(native && (!std::isfinite(own_opacity) || own_opacity<0 || own_opacity>1)) throw std::runtime_error("opacity range");
    if(native && box==builder->layout->root && own_opacity!=1) throw std::runtime_error("root opacity unsupported");
    const bool group = native && box->kind==LAYOUT_BOX_ELEMENT && own_opacity!=1;
    std::uint64_t group_id=0;
    if(group) {
        group_id=++builder->opacity_serial;
        builder->opacity_events->push_back({cmds.size(),true,group_id,builder->opacity_parents.empty()?0:builder->opacity_parents.back(),own_opacity});
        builder->opacity_parents.push_back(group_id);
    }
    // Public opacity groups (ABI 0.52): an element with opacity opens a group and
    // paints its subtree at 1, as the native groups do; past the nesting limit,
    // or with a non-finite opacity, it folds into the commands as before.
    const bool public_group = !native && builder->public_opacity_groups && box->kind==LAYOUT_BOX_ELEMENT &&
        own_opacity!=1 && std::isfinite(own_opacity) && own_opacity>=0 && own_opacity<=1 &&
        builder->opacity_parents.size() < max_public_opacity_depth;
    std::uint64_t public_group_id=0,public_group_parent=0;
    if(public_group) {
        public_group_id=++builder->opacity_serial;
        public_group_parent=builder->opacity_parents.empty()?0:builder->opacity_parents.back();
        emit_begin_opacity_group(cmds,public_group_id,public_group_parent,own_opacity);
        builder->opacity_parents.push_back(public_group_id);
    }
    ctx.effective_opacity = native||public_group ? 1.f : own_opacity * parent_ctx.inherited_opacity;
    ctx.inherited_opacity = ctx.effective_opacity;
    ctx.element_box = box;
    ctx.text_clip = text_clip_for(builder, box, view, parent_ctx.element_box, parent_ctx.text_clip);

    // CSS transforms are post-layout and scope over the element's own paint
    // plus every descendant. Keeping this as Display List structure avoids
    // baking geometry into commands or duplicating matrix math in bindings.
    // Anonymous text fragments borrow typographic style from their owner but
    // are not independently transformable CSS elements. Their owning element
    // already brackets them, so emitting another scope here would apply the
    // same transform twice.
    ctx.has_transform = box->kind == LAYOUT_BOX_ELEMENT &&
        !view.transforms().empty();
    if (box->visual_sample_valid) {
        ctx.has_transform = box->kind == LAYOUT_BOX_ELEMENT && box->visual_has_transform;
        ctx.transform_override = box->visual_transform;
        ctx.has_transform_override = ctx.has_transform;
    } else if (box->kind == LAYOUT_BOX_ELEMENT && box->element && builder->transition_runtime &&
        aether_transition_runtime_transform_override(
            builder->transition_runtime, box->element, &ctx.transform_override) == AETHER_TRUE) {
        // An active transform transition (including to/from `transform: none`)
        // wins over the static resolution so the interpolated matrix is used.
        ctx.has_transform_override = true;
        ctx.has_transform = true;
    } else if (ctx.has_transform) {
        ctx.transform_override = aether_transform_matrix_resolve(
            IndexedReadRange<aether_transform_operation>(view.transforms()), style.transform_origin, box->border_box,
            style.font_size, builder->root_font_size, builder->viewport, 4); // M11, Rev 4: ops planas físicas (:991)
    }

    if (ctx.has_transform) emit_push_transform(cmds, ctx.transform_override);

    // Text box → emit text command and return
    if (box->kind == LAYOUT_BOX_TEXT) {
        const auto first_text_command = cmds.size();
        if (visible && !empty_border_box && !box->text.empty()) {
            if(builder->native_text_runs && (!box->native_text.run ||
               box->native_text.run->source != box->text ||
               box->native_text.baseline != box->native_text.run->metrics.baseline))
                throw std::runtime_error("native text identity missing");

            emit_text_shadows(cmds, view, box->text.c_str(), box->content_box,
                              AETHER_TEXT_ALIGN_START, false, ctx.effective_opacity);
            // The text of a descendant goes over the gradient in its own colour:
            // usually it inherited `transparent`, and an opaque one hides it.
            const auto& clip = ctx.text_clip;
            const bool own_gradient = clip.style && clip.element == box->element;
            if (clip.style && (own_gradient || style.color.a < 1.f)) {
                aether_linear_gradient gradient{};
                paint_gradient_guard_s gradient_guard{gradient};
                const auto area = clip.area.width > 0.f && clip.area.height > 0.f ? clip.area : box->content_box;
                if (resolve_gradient_for_paint(builder, clip.style->text_gradient(), area,
                                               clip.style->scalars().font_size, &gradient)) {
                    rebase_gradient(gradient, area, box->content_box);
                    emit_draw_text_gradient(cmds, box->text.c_str(), box->content_box,
                                            style.text_family(), style.font_size, style.font_weight,
                                            AETHER_TEXT_ALIGN_START, gradient, ctx.effective_opacity,
                                            style.letter_spacing);
                    /* resolved gradient owned by its scope */
                }
            }
            if (!own_gradient && (!clip.style || style.color.a > 0.f)) {
                emit_draw_text(cmds, box->text.c_str(), box->content_box,
                               style.text_family(), style.font_size, style.font_weight,
                               AETHER_TEXT_ALIGN_START,
                               apply_opacity(style.color, ctx.effective_opacity), false,
                               style.letter_spacing);
            }
        }
            if(builder->native_text_runs && cmds.size()!=first_text_command) {
                // Ciclo 13 (Cambio 5): se admiten comandos DRAW_TEXT_SHADOW
                // previos al DRAW_TEXT, todos de esta misma caja (mismo texto,
                // rect y fuente). El entry de text_runs apunta al DRAW_TEXT,
                // no al primer comando de la caja.
                std::size_t draw_index=first_text_command;
                while(draw_index<cmds.size() && cmds[draw_index].tag==AETHER_PAINT_DRAW_TEXT_SHADOW) {
                    const auto& sh=cmds[draw_index].data.draw_text_shadow;
                    if(!sh.text || std::string_view(sh.text)!=box->text || sh.rect.x!=box->content_box.x || sh.rect.y!=box->content_box.y || sh.rect.width!=box->content_box.width || sh.rect.height!=box->content_box.height ||
                       std::string_view(sh.font_family,strnlen(sh.font_family,sizeof(sh.font_family)))!=std::string_view(style.text_family(),strnlen(style.text_family(),style.font_family.size())) ||
                       sh.font_size!=style.font_size || sh.font_weight!=style.font_weight ||
                       sh.text_align!=AETHER_TEXT_ALIGN_START) throw std::runtime_error("native text effects unsupported");
                    ++draw_index;
                }
                if(cmds.size()!=draw_index+1 || cmds.back().tag!=AETHER_PAINT_DRAW_TEXT)
                    throw std::runtime_error("native text effects unsupported");
                auto placement=box->native_text;
                placement.baseline += box->content_box.y;
                builder->native_text_runs->push_back({draw_index,std::move(placement)});
            }
        if (ctx.has_transform) emit_pop_transform(cmds);
        return;
    }

    if (visible && !empty_border_box) {
        // Box shadows (paint behind background)
        paint_box_shadows(builder, box, cmds);

        // Background fill + border stroke. A native checkbox/radio is painted by the theme: the author background and
        // border are not painted (box_fragment_painter.cc:1873-1890).
        if (box->checkable_native)
            paint_native_checkable(builder, box, ctx, cmds);
        else if (box->table_part)
            paint_table_part_background(builder, box, ctx, cmds);
        else
            paint_background_and_border(builder, box, box->element == builder->canvas_background_source,
                                        ctx, cmds);

        // Ciclo 12: <img> reutiliza DRAW_BACKGROUND_IMAGE (ver plan Q1).
        // El tag es historico: el comando significa "pintar rect de imagen"
        // en general, no solo fondo. Sin PushClip (el flip fraccionario del
        // plan §0.2 C6): el kernel acepta Image fraccionaria sin clip.
        // destination_rect = content box (CSS: el contenido del elemento
        // reemplazado va en la content box; el fondo pinta en border_box).
        // La regla 3 de command_source construye Image{destination_rect,
        // source_rect, ...}: el rect pintado es destination_rect, no
        // paint_rect (verificado en aether_command_source.cpp:94-116).
        // El comando se construye inline (no via emit_draw_background_image):
        // el emisor toma el source de un BackgroundLayerReadView cuyo
        // Utf8ReadView solo se construye desde FrozenCString
        // (style_read_view.h:87-92), y el src del img es un std::string
        // plano del DOM. Los campos espejan el emisor (:120-140).
        // La llamada a image_dimensions va con checked_paint_callback
        // (patrón :679): guarda de época del TU, como en el bg-image.
        if(visible&&!empty_border_box&&box->element&&box->element->tag_name=="img"){
            const auto src_it=box->element->attributes.find("src");
            const std::string src=src_it==box->element->attributes.end()?std::string():src_it->second;
            aether_sizef natural{0,0};
            const bool resolved=!src.empty()&&builder->image_dimensions&&checked_paint_callback(builder,[&]{return builder->image_dimensions(src.c_str(),&natural,builder->image_dimensions_data);})==AETHER_TRUE;
            aether_paint_command_t cmd{};paint_command_guard_s guard{cmd};
            cmd.tag=AETHER_PAINT_DRAW_BACKGROUND_IMAGE;
            auto& d=cmd.data.draw_background_image;
            d.source=checked_strdup(src.c_str());
            d.paint_rect=box->border_box;
            d.position_x={};d.position_y={};
            d.size_kind=AETHER_BACKGROUND_SIZE_AUTO;d.size_x={};d.size_y={};
            d.repeat_x=AETHER_BACKGROUND_NO_REPEAT;d.repeat_y=AETHER_BACKGROUND_NO_REPEAT;
            d.opacity=ctx.effective_opacity;
            if(resolved){d.source_rect={0,0,natural.width,natural.height};d.destination_rect=box->content_box;}
            d.has_resolved_geometry=resolved?AETHER_TRUE:AETHER_FALSE;
            cmds.push_back(cmd);guard.release();
        }
    }

    bool clips = layout_box_clips(style);
    if (clips) {
        const auto outer = aether_border_radii_resolve(style.border_radii, box->border_box, style.font_size, builder->root_font_size, builder->viewport.width, builder->viewport.height, 4); // M11, Rev 4: radios planos físicos (:991)
        // SCROLL-GUTTER: scrolled content is clipped to the scrollport (padding box minus the reserved bars) so it
        // never shows under a transparent track (== padding_box in the overlay model).
        const auto scrollport = box->client_box();
        const auto clip = aether_corner_radii_inset(outer,
            scrollport.x - box->border_box.x, scrollport.y - box->border_box.y,
            box->border_box.x + box->border_box.width - (scrollport.x + scrollport.width),
            box->border_box.y + box->border_box.height - (scrollport.y + scrollport.height));
        emit_push_clip(cmds, scrollport, clip);
    }

    const bool dynamic_scroll = layout_box_has_dynamic_scroll(builder->layout, box);
    const bool scrollbar_chrome = visible && box->element && !empty_border_box && box_has_scrollbar_chrome(builder, box);
    if (dynamic_scroll) { emit_push_scroll_offset(cmds, box->element->style_node_id); if(builder->opacity_events)++builder->native_scroll_depth; }
    // Children (or atomic control paint)
    if (box->is_initial_canvas) {
        // Initial bitmap is transparent; decorations already painted.
    } else if (box->is_atomic_control) {
        if (visible) paint_control(builder, box, focused_element, ctx, cmds);
    } else {
        paint_children(builder, box, focused_element, ctx, cmds);
        // TABLES T1b: collapsed borders paint after the cell backgrounds (Blink box_fragment_painter.cc:1137-1141).
        if (visible && !box->collapsed_edges.empty()) paint_table_collapsed_edges(box, ctx, cmds);
    }

    if (dynamic_scroll) { emit_pop_scroll_offset(cmds); if(builder->opacity_events)--builder->native_scroll_depth; }
    // Scrollbar chrome is retained separately from content offset. Bindings
    // resolve its live thumb position from the same native geometry formula
    // used by hit-testing.
    if (scrollbar_chrome) emit_draw_scrollbar_chrome(cmds, box->element->style_node_id);

    if (clips) {
        emit_pop_clip(cmds);
    }

    // Focus ring
    if (visible && !empty_border_box && box->element == focused_element) {
        auto focus_radii = aether_border_radii_resolve(style.border_radii, box->border_box, style.font_size, builder->root_font_size, builder->viewport.width, builder->viewport.height, 4); // M11, Rev 4: radios planos físicos (:991)
        float* values = &focus_radii.top_left_x;
        for (int i = 0; i < 8; ++i) values[i] += 2.f;
        aether_rectf inflated = aether_rectf_inflate(box->border_box, 2);
        if(builder->native_interaction) {
            auto& focus=*builder->native_interaction;
            if(focus.owner || focus.requested!=box->element)throw std::runtime_error("native focus identity mismatch");
            focus.owner=box->element;focus.border=box->border_box;focus.command_index=cmds.size();
        }
        emit_stroke_rounded_rect(cmds, inflated, focus_radii, 1,
                                 {0.145f, 0.388f, 0.922f, 0.75f});
    }

    if (ctx.has_transform) emit_pop_transform(cmds);
    if(group) {
        builder->opacity_events->push_back({cmds.size(),false,group_id,builder->opacity_parents.size()>1?builder->opacity_parents[builder->opacity_parents.size()-2]:0,own_opacity});
        builder->opacity_parents.pop_back();
    }
    if(public_group) {
        emit_end_opacity_group(cmds,public_group_id,public_group_parent,own_opacity);
        builder->opacity_parents.pop_back();
    }
    if (has_paint_chunk) emit_end_paint_chunk(cmds, box->element->style_node_id);
}

/* ── paint_box_shadows ────────────────────────────────────────────── */

static void paint_box_shadows(aether_display_list_builder_s* builder,
                               aether_layout_box_s* box,
                               std::vector<aether_paint_command_t>& cmds)
{
    const auto view = style_for_box(builder, box);
    const auto& style = view.scalars();
    const auto shadows = view.box_shadows();
    if (shadows.empty()) return;

    const auto radii = aether_border_radii_resolve(style.border_radii, box->border_box, style.font_size, builder->root_font_size, builder->viewport.width, builder->viewport.height, 4); // M11, Rev 4: radios planos físicos (:991)
    // CSS paints the first declared shadow closest to the element. Commands
    // are painter's order, so emit the declaration list back-to-front.
    for (size_t index = shadows.size(); index-- > 0;) {
        const auto& shadow = shadows[index];
        // Inset shadow needs an interior mask and remains deliberately absent
        // from the outer-shadow paint path until that renderer exists.
        if (shadow.inset == AETHER_TRUE) continue;
        emit_draw_box_shadow(cmds, box->border_box, radii, shadow);
    }
}

/* ── paint_background_and_border ──────────────────────────────────── */

static void paint_background_layers(aether_display_list_builder_s* builder,
                                    ComputedStyleReadView view,
                                    const aether_node_s* evidence_node,
                                    const aether_rectf& paint_rect,
                                    const aether_corner_radii& radii,
                                    const paint_context_s& ctx,
                                    std::vector<aether_paint_command_t>& cmds)
{
    const auto& style = view.scalars();
    const auto layers = view.background_layers();
    const auto bg = apply_opacity(style.background_color, ctx.effective_opacity);
    if (bg.a > 0) {
        emit_fill_rounded_rect(cmds, paint_rect, radii, bg);
    }
    // CSS paints the first declared background layer on top. Emit the list in reverse so the
    // flat display list preserves that order above the already-painted background color.
    if (!layers.empty()) {
        // Background layers are clipped as a group. Besides obeying border-radius, this keeps
        // repeated procedural tiles from assigning the corner radius to every individual tile.
        emit_push_clip(cmds, paint_rect, radii);
        for (size_t index = layers.size(); index-- > 0;) {
            const auto layer_view = layers[index].view();
            const auto& layer = layer_view.scalars;
            if (layer.kind == AETHER_BACKGROUND_LAYER_LINEAR_GRADIENT) {
                if (builder->opacity_events) {
                    const auto measures=builder->style_pin->lookup().lookup_measures(evidence_node);
                    if (layers.size()!=1 || !measures || measures->background_gradient()!=aether::css::GradientEvidence::explicit_srgb_cardinal_angle) {
                        builder->native_gradient_output->native_gradient_unproven=true;
                        continue;
                    }
                }
                // Ciclo 03 (Cambio 8): área cero — saltar la capa sin
                // marcar unproven (espejo del Cambio 6 en el validate).
                // Un div de área cero no deja ningún rastro de gradiente
                // en la lista.
                if (paint_rect.width<=0 || paint_rect.height<=0) continue;
                aether_background_image_geometry_context_s context{};
                context.paint_rect = paint_rect;
                context.has_intrinsic_size = false;
                if (builder->opacity_events) context.max_tiles=65536/layer_view.gradient.stops.size();
                context.position_x = layer.position_x;
                context.position_y = layer.position_y;
                context.size_kind = layer.size_kind;
                context.size_x = layer.size_x;
                context.size_y = layer.size_y;
                context.repeat_x = layer.repeat_x;
                context.repeat_y = layer.repeat_y;
                context.font_size = style.font_size;
                context.root_font_size = builder->root_font_size;
                context.viewport_width = builder->viewport.width;
                context.viewport_height = builder->viewport.height;
                std::vector<aether_background_image_tile_s> tiles;
                if (aether_background_image_resolve_geometry(context, tiles) && !tiles.empty()) {
                    for (const auto& tile : tiles) {
                        if (builder->native_gradient_output) {
                            const size_t n=layer_view.gradient.stops.size();
                            auto& used=builder->native_gradient_output->native_gradient_stop_count;
                            if (n<2 || n>64 || used>65536 || n>65536-used)
                                throw std::runtime_error("native gradient stop budget");
                            used+=n;
                        }
                        aether_linear_gradient gradient{};
                paint_gradient_guard_s gradient_guard{gradient};
                        if (!resolve_gradient_for_paint(builder, layer_view.gradient, tile.tile_rect,
                                                        style.font_size, &gradient)) {
                            if (builder->native_gradient_output) builder->native_gradient_output->native_gradient_unproven=true;
                            continue;
                        }
                        emit_fill_rounded_rect_gradient(cmds, tile.destination, {}, gradient,
                                                        ctx.effective_opacity, tile.tile_rect);
                        if (builder->native_gradient_output) builder->native_gradient_output->native_srgb_gradients.insert(
                            cmds.back().data.fill_rounded_rect_gradient.gradient.stops);
                        /* resolved gradient owned by its scope */
                    }
                } else if (builder->native_gradient_output) {
                    builder->native_gradient_output->native_gradient_unproven=true;
                }
            } else if (layer.kind == AETHER_BACKGROUND_LAYER_IMAGE_URL && layer_view.image_source.present()) {
                aether_sizef image_size{};
                const auto dimensions = builder->image_dimensions;
                void* const dimensions_data = builder->image_dimensions_data;
                if (dimensions &&
                    checked_paint_callback(builder, [&] { return dimensions(layer_view.image_source.c_str(), &image_size, dimensions_data); }) == AETHER_TRUE) {
                    aether_background_image_geometry_context_s context{};
                    context.paint_rect = paint_rect;
                    context.image_size = image_size;
                    context.max_tiles = 16384; // §2.3: el desbordamiento de tiles rechaza en snapshot (R1), nunca pinta parcial.
                    context.position_x = layer.position_x;
                    context.position_y = layer.position_y;
                    context.size_kind = layer.size_kind;
                    context.size_x = layer.size_x;
                    context.size_y = layer.size_y;
                    context.repeat_x = layer.repeat_x;
                    context.repeat_y = layer.repeat_y;
                    context.font_size = style.font_size;
                    context.root_font_size = builder->root_font_size;
                    context.viewport_width = builder->viewport.width;
                    context.viewport_height = builder->viewport.height;
                    std::vector<aether_background_image_tile_s> tiles;
                    if (aether_background_image_resolve_geometry(context, tiles)) {
                        for (const auto& tile : tiles) {
                            emit_draw_background_image(cmds, paint_rect, layer_view, ctx.effective_opacity,
                                                       tile.source, tile.destination, AETHER_TRUE);
                        }
                        continue;
                    }
                }
                // Pending or failed resources retain the declarative command so the binding can
                // request it; the renderer intentionally paints no unresolved command.
                emit_draw_background_image(cmds, paint_rect, layer_view, ctx.effective_opacity);
            }
        }
        emit_pop_clip(cmds);
    }
}

static void paint_background_and_border(aether_display_list_builder_s* builder, aether_layout_box_s* box,
                                         const bool suppress_background, const paint_context_s& ctx,
                                         std::vector<aether_paint_command_t>& cmds)
{
    const auto view = style_for_box(builder, box);
    const auto& style = view.scalars();
    const auto radii = aether_border_radii_resolve(style.border_radii, box->border_box, style.font_size, builder->root_font_size, builder->viewport.width, builder->viewport.height, 4); // M11, Rev 4: radios planos físicos (:991)

    // Flat Display List v1 semantics: this snapshots exactly the commands already
    // painted before this box, never its own background, border, or descendants.
    emit_apply_backdrop_filter(cmds, box->border_box, radii, view.backdrop_filters());
    if (!suppress_background) {
        paint_background_layers(builder, view, box->element, box->border_box, radii, ctx, cmds);
    }

    const auto border_begin = cmds.size();
    // Native groups own opacity; applying it in the border painter again
    // would square opacity for the very same element. Legacy output is unchanged.
    auto border_style = style;
    if (builder->opacity_events) border_style.opacity = 1.f;
    // With public groups the box's own opacity is in its group (effective 1) or,
    // past the nesting limit, folded into effective_opacity with its ancestors'.
    else if (builder->public_opacity_groups) border_style.opacity = ctx.effective_opacity;
    // TABLES T1b: a collapsed table's cells and the table itself paint no border here; the table paints every edge band.
    if (!box->border_painted_by_table) aether_paint_border(border_style, box->border_box, radii, box->used_border, cmds);
    if (builder->border_groups && cmds.size() > border_begin &&
        cmds[border_begin].tag == AETHER_PAINT_FILL_BORDER_SIDE)
        builder->border_groups->push_back({border_begin, cmds.size()-border_begin});
}

// TABLES T1a: a row group / row paints its background into each of its cells (Blink table_painters.cc:731-826, :883): the spacing
// between cells stays unpainted, and the part has no border of its own in the separated model. The layers are laid out against the
// cell's border box (Blink positions them against the part and clips to the cell: identical for colors and for a single tile).
static void paint_table_part_background(aether_display_list_builder_s* builder, aether_layout_box_s* box,
                                        const paint_context_s& ctx, std::vector<aether_paint_command_t>& cmds)
{
    const auto view = style_for_box(builder, box);
    const std::function<void(aether_layout_box_s*)> cells = [&](aether_layout_box_s* part) {
        for (auto* child : part->children) {
            if (child->kind != LAYOUT_BOX_ELEMENT) continue;
            if (child->table_part) { cells(child); continue; }
            if (!child->element || rect_is_empty(child->border_box)) continue;
            paint_background_layers(builder, view, box->element, child->border_box, {}, ctx, cmds);
        }
    };
    cells(box);
}

// TABLES T1b: the resolved edge bands of a collapsed table (layout_table.cpp builds them relative to the content origin). Every
// coordinate is pixel snapped, so adjacent bands share their snapped edge (Blink paints collapsed borders pixel snapped).
static void paint_table_collapsed_edges(aether_layout_box_s* box, const paint_context_s& ctx,
                                        std::vector<aether_paint_command_t>& cmds)
{
    const auto snap = [](float v) { return std::floor(v + 0.5f); };
    for (const auto& edge : box->collapsed_edges) {
        const float x0 = snap(box->content_box.x + edge.rect.x), x1 = snap(box->content_box.x + edge.rect.x + edge.rect.width);
        const float y0 = snap(box->content_box.y + edge.rect.y), y1 = snap(box->content_box.y + edge.rect.y + edge.rect.height);
        aether_rectf rect{x0, y0, std::max(x1 - x0, edge.rect.width > 0.f ? 1.f : 0.f), std::max(y1 - y0, edge.rect.height > 0.f ? 1.f : 0.f)};
        aether_paint_border_segment(rect, static_cast<aether_border_side_t>(edge.side), edge.style,
                                    apply_opacity(edge.color, ctx.effective_opacity), cmds);
    }
}

static bool has_canvas_eligible_background(ComputedStyleReadView style) {
    return style.scalars().background_color.a > 0.f || !style.background_layers().empty();
}

static const aether_node_s* document_element_for(const aether_node_s* body) {
    for (auto* node = body ? body->parent : nullptr; node; node = node->parent) {
        if (node->type == AETHER_NODE_ELEMENT && node->tag_name == "html") return node;
    }
    return nullptr;
}

// Validate the effective gradient domain before visibility/opacity can suppress commands.
// This intentionally rejects unlaid-out gradient nodes, rather than silently blessing them.
static void validate_native_gradient_domain(aether_display_list_builder_s* builder,
                                           const aether_node_s* root) {
    if (!builder->opacity_events || !root) return;
    std::vector<const aether_node_s*> pending{root};
    size_t visited=0, total_stops=0;
    while (!pending.empty()) {
        if (++visited>65536) throw std::runtime_error("native gradient node budget");
        const auto* node=pending.back(); pending.pop_back();
        for (const auto* child:node->children) {
            if (pending.size()>=65536) throw std::runtime_error("native gradient node budget");
            pending.push_back(child);
        }
        if (node->type!=AETHER_NODE_ELEMENT) continue;
        const auto view=builder->style_pin->lookup().lookup_node(node);
        if (!view) continue;
        const auto layers=view->background_layers();
        for (const auto& entry:layers) {
            const auto layer=entry.view();
            if (layer.scalars.kind!=AETHER_BACKGROUND_LAYER_LINEAR_GRADIENT) continue;
            const auto measures=builder->style_pin->lookup().lookup_measures(node);
            const auto* box=builder->layout->find_primary_box(const_cast<aether_node_s*>(node));
            if (layers.size()!=1 || !measures || !box ||
                measures->background_gradient()!=aether::css::GradientEvidence::explicit_srgb_cardinal_angle ||
                layer.gradient.stops.size()<2 || layer.gradient.stops.size()>64)
                throw std::runtime_error("native gradient provenance unsupported");
            // Ciclo 03 (Cambio 6): un nodo con área cero no pinta nada;
            // saltar la capa antes de construir la geometría (la guarda de
            // área cero haría fallar el validate). La procedencia se
            // mantiene antes del salto.
            if (box->border_box.width<=0 || box->border_box.height<=0) continue;
            aether_background_image_geometry_context_s geometry{};
            geometry.paint_rect=box->border_box; geometry.has_intrinsic_size=false;
            geometry.max_tiles=(65536-total_stops)/layer.gradient.stops.size();
            if (!geometry.max_tiles) throw std::runtime_error("native gradient stop budget");
            geometry.position_x=layer.scalars.position_x; geometry.position_y=layer.scalars.position_y;
            geometry.size_kind=layer.scalars.size_kind; geometry.size_x=layer.scalars.size_x; geometry.size_y=layer.scalars.size_y;
            geometry.repeat_x=layer.scalars.repeat_x; geometry.repeat_y=layer.scalars.repeat_y;
            geometry.font_size=view->scalars().font_size; geometry.root_font_size=builder->root_font_size;
            geometry.viewport_width=builder->viewport.width; geometry.viewport_height=builder->viewport.height;
            std::vector<aether_background_image_tile_s> tiles;
            if (!aether_background_image_resolve_geometry(geometry,tiles) || tiles.empty() ||
                tiles.size()>(65536-total_stops)/layer.gradient.stops.size())
                throw std::runtime_error("native gradient geometry unsupported");
            total_stops+=tiles.size()*layer.gradient.stops.size();
            for (const auto& tile:tiles) {
                aether_linear_gradient gradient{}; paint_gradient_guard_s guard{gradient};
                if (!resolve_gradient_for_paint(builder,layer.gradient,tile.tile_rect,view->scalars().font_size,&gradient))
                    throw std::runtime_error("native gradient stop range unsupported");
            }
        }
    }
}

static void validate_native_root(aether_display_list_builder_s* builder,const aether_layout_result_s* layout) {
    const auto* body=layout->root?layout->root->element:nullptr;
    const auto* html=document_element_for(body);
    if(builder->opacity_events) {
        for(const auto* n : {html,body}) {
            if(!n) continue;
            const auto st=builder->style_pin->lookup().lookup_node(n);
            float opacity=st?st->scalars().opacity:1.f;
            if(builder->transition_runtime) (void)aether_transition_runtime_opacity_override(builder->transition_runtime,const_cast<aether_node_s*>(n),&opacity);
            if(!std::isfinite(opacity)||opacity!=1) throw std::runtime_error("canvas opacity unsupported");
        }
    }
    if(builder->opacity_events && layout->root && layout->root->visual_sample_valid && layout->root->visual_opacity!=1)
        throw std::runtime_error("root visual opacity unsupported");
}

static void paint_canvas_background(aether_display_list_builder_s* builder,
                                    const aether_layout_result_s* layout,
                                    std::vector<aether_paint_command_t>& cmds) {
    const auto* body = layout->root ? layout->root->element : nullptr;
    const auto* html = document_element_for(body);
    const auto html_style = builder->style_pin->lookup().lookup_node(html);
    const auto body_style = layout->root
        ? std::optional<ComputedStyleReadView>(style_for_box(builder, layout->root)) : std::nullopt;

    // CSS 2.1 §14.2: the root background paints the canvas.  When it is fully
    // transparent/no-image, body's background is propagated instead and body
    // becomes transparent for its ordinary box paint.
    std::optional<ComputedStyleReadView> source_style;
    const aether_node_s* source_node = nullptr;
    if (html_style && has_canvas_eligible_background(*html_style)) {
        source_style = html_style;
        source_node = html;
    } else if (body_style && has_canvas_eligible_background(*body_style)) {
        source_style = body_style;
        source_node = body;
    }
    if (!source_style) return;

    const aether_rectf canvas{0.f, 0.f, layout->viewport.width, layout->viewport.height};
    const aether_corner_radii square{};
    // Canvas background uses the propagated root style's own opacity; it is not
    // an element box, so transition overrides never apply here.
    paint_context_s ctx;
    ctx.effective_opacity = source_style->scalars().opacity;
    paint_background_layers(builder, *source_style, source_node, canvas, square, ctx, cmds);
    builder->canvas_background_source = source_node == body ? source_node : nullptr;
}

/* ── paint_scrollbar ──────────────────────────────────────────────── */

static bool box_has_scrollbar_chrome(const aether_display_list_builder_s* builder,
                                     aether_layout_box_s* box)
{
    (void)builder;
    const auto geometry = aether_resolve_scrollbar_geometry(*box);
    return geometry.vertical_visible || geometry.horizontal_visible;
}


/* ── TEXT-EDIT P1: caret / scroll geometry of a focused single-line text control ───────────────────────────────────────────────────────────
   Rules: src/editing/text_edit_geometry.h (Blink caret_rect.cc, shape_result.cc, scroll_into_view_util.cc, line_utils.cc). The text is the
   host's UTF-16 value (text_edit_paint_view_s), never the DOM attribute. Prefix widths are measured with an unbounded width (the legacy caret
   measured at content-box width, so a long value wrapped and the caret stuck at the right edge). */
namespace {

constexpr float kUnboundedMeasureWidth = 1.0e6f;   // the host measurers treat <= 0 and >= this as "do not wrap"

struct text_edit_geometry_s {
    aether_rectf content{};
    std::string displayed;                 // what is drawn for a non-empty value (UTF-8)
    bool empty_value = true;               // the control shows its placeholder (or nothing)
    float device_scale = 1.f;
    float caret_width = 1.f;
    float text_width = 0.f;                // whole displayed value, letter-spacing included; 0 for an empty value
    float ascent = 0.f, descent = 0.f;
    aether::editing::caret_text_align align = aether::editing::caret_text_align::start;
    const text_edit_paint_view_s* view = nullptr;
    std::function<float(const std::string&)> measure;   // width of a UTF-8 string, letter-spacing included
    std::string value8;
    bool password = false;
    int32_t text_transform = 0;
    std::vector<aether::text_offset_map::entry> edits;

    // UTF-16 offset of the value -> byte offset in `displayed` (Blink maps through the inline offset mapping; text-transform edits use the
    // engine's TextOffsetMap port, password text is one bullet per scalar).
    std::size_t displayed_offset(std::size_t offset16) const {
        const std::size_t off8 = aether::editing::utf8_offset_of_utf16(view->value, offset16);
        if (password) {
            std::size_t scalars = 0;
            for (std::size_t i = 0; i < off8 && i < value8.size(); ++i)
                if ((static_cast<unsigned char>(value8[i]) & 0xC0) != 0x80) ++scalars;
            return std::min(scalars * 3, displayed.size());
        }
        if (text_transform != 0) return std::min(aether::text_offset_map::map_source_to_transformed(edits, off8), displayed.size());
        return std::min(off8, displayed.size());
    }
    float boundary_x(std::size_t offset16) const {
        if (empty_value || offset16 == 0) return 0.f;
        if (offset16 >= view->value.size()) return text_width;
        return measure(displayed.substr(0, displayed_offset(offset16)));
    }
};

static aether::editing::caret_text_align caret_align_of(int32_t text_align) {
    using aether::editing::caret_text_align;
    switch (text_align) {
    case AETHER_TEXT_ALIGN_CENTER: return caret_text_align::center;
    case AETHER_TEXT_ALIGN_END: return caret_text_align::end;
    case AETHER_TEXT_ALIGN_LEFT: return caret_text_align::left;
    case AETHER_TEXT_ALIGN_RIGHT: return caret_text_align::right;
    default: return caret_text_align::start;
    }
}

static text_edit_geometry_s make_text_edit_geometry(aether_display_list_builder_s* builder, const aether_layout_box_s* box,
                                                    const text_edit_paint_view_s& view)
{
    text_edit_geometry_s g;
    g.view = &view;
    g.content = box->content_box;
    g.device_scale = std::max(0.25f, static_cast<float>(builder->scale_quarters) / 4.f);
    g.caret_width = aether::editing::bar_caret_width(g.device_scale);
    const auto style_view = style_for_box(builder, box);
    const auto& style = style_view.scalars();
    g.align = caret_align_of(style.text_align);
    auto* element = box->element;
    g.password = false;
    if (element) {
        const auto type = element->attributes.find("type");
        g.password = type != element->attributes.end() && aether::ascii_iequals(type->second, "password");
    }
    g.text_transform = style.text_transform;
    g.empty_value = view.value.empty();
    g.value8 = aether::editing::utf16_to_utf8(view.value);
    if (!g.empty_value) {
        if (g.password) {
            std::size_t scalars = 0;
            for (const char ch : g.value8) if ((static_cast<unsigned char>(ch) & 0xC0) != 0x80) ++scalars;
            g.displayed.reserve(scalars * 3);
            for (std::size_t i = 0; i < scalars; ++i) g.displayed.append("\xE2\x80\xA2", 3);
        } else if (style.text_transform != 0) {
            auto mapped = aether_apply_text_transform_mapped(g.value8, style.text_transform, true);
            g.displayed = std::move(mapped.text);
            g.edits = std::move(mapped.edits);
        } else {
            g.displayed = g.value8;
        }
    }

    const auto measures = builder->style_pin->lookup().lookup_measures(element);
    auto callback_style = std::make_shared<aether::style::CallbackStyleCopy>();
    const auto copy_status = callback_style->prepare(style_view);
    if (copy_status == AETHER_ERROR_OUT_OF_MEMORY) throw std::bad_alloc();
    if (copy_status != AETHER_OK) throw std::runtime_error("Cannot copy callback style");
    const float used_line_height = measure_used_line_height(measures ? &*measures : nullptr, style);
    const auto contextual_measurer = builder->contextual_text_measurer;
    const auto measurer = builder->text_measurer;
    void* const callback_data = contextual_measurer ? builder->contextual_text_measurer_data : builder->text_measurer_data;
    const float letter_spacing = style.letter_spacing;
    const auto raw_measure = [=](const char* text, float line_height) {
        return contextual_measurer ? contextual_measurer(text, callback_style->get(), line_height, kUnboundedMeasureWidth, callback_data)
                                   : measurer(text, callback_style->get(), kUnboundedMeasureWidth, callback_data);
    };
    g.measure = [builder, raw_measure, used_line_height, letter_spacing](const std::string& text) {
        if (text.empty()) return 0.f;
        const auto metrics = checked_paint_callback(builder, [&] { return raw_measure(text.c_str(), used_line_height); });
        return aether::layout_text::add_letter_spacing(metrics.width, letter_spacing, text.c_str());
    };
    if (!g.empty_value) g.text_width = g.measure(g.displayed);

    // ascent / descent of the primary font: the host callback (rounded Blink values) or, like layout_font_metrics, the strut of the measurer.
    bool have_metrics = false;
    if (view.font_metrics) {
        aether_font_metrics_t host{};
        host.size = sizeof(host);
        const auto status = checked_paint_callback(builder, [&] { return view.font_metrics(callback_style->get(), &host, view.font_metrics_user_data); });
        const auto usable = [](float v) { return std::isfinite(v) && v > 0.f; };
        if (status == AETHER_OK && usable(host.ascent) && usable(host.descent)) {
            g.ascent = host.ascent;
            g.descent = host.descent;
            have_metrics = true;
        }
    }
    if (!have_metrics) {
        const auto strut = checked_paint_callback(builder, [&] { return raw_measure("", -1.f); });
        g.ascent = std::max(0.f, strut.baseline);
        g.descent = std::max(0.f, strut.height - strut.baseline);
        if (g.ascent + g.descent <= 0.f) { g.ascent = style.font_size * 0.8f; g.descent = style.font_size * 0.2f; }
    }
    return g;
}

// caret_rect.cc:186-262: the caret rectangle of `offset16` in layout space.
static aether_rectf text_edit_caret_rect(const text_edit_geometry_s& g, std::size_t offset16) {
    aether::editing::caret_line_input in;
    in.container_width = g.content.width;
    in.text_width = g.text_width;
    in.prefix_x = g.boundary_x(offset16);
    in.text_align = g.align;
    in.caret_width = g.caret_width;
    in.device_scale = g.device_scale;
    const auto line = aether::editing::compute_caret_in_line(in);
    const float x = g.content.x - g.view->scroll_x + line.caret_left;
    const auto vertical = aether::editing::compute_caret_vertical(g.content.y, g.content.height, g.ascent, g.descent, g.device_scale);
    return {x, vertical.top, g.caret_width, vertical.height};
}

// ScrollAlignment::ToEdgeIfNeeded for the caret of `offset16`, from view.scroll_x. The scrollport is the content box plus the caret width: the
// measured Chrome 159 behaviour (a caret one pixel past the content box edge does not scroll; scrollLeft = floor(prefix) - clientWidth when the
// caret leaves on the right), see text_edit_geometry.h.
static float text_edit_reveal(const text_edit_geometry_s& g, std::size_t offset16) {
    aether::editing::caret_line_input in;
    in.container_width = g.content.width;
    in.text_width = g.text_width;
    in.prefix_x = g.boundary_x(offset16);
    in.text_align = g.align;
    in.caret_width = g.caret_width;
    in.device_scale = g.device_scale;
    const auto line = aether::editing::compute_caret_in_line(in);
    const float max_scroll = std::max(0.f, std::ceil(g.text_width) - g.content.width);
    return aether::editing::reveal_scroll_offset(line.caret_left, g.caret_width, g.view->scroll_x, g.content.width + g.caret_width, max_scroll);
}

} // namespace

/* ── paint_control (opaque input text + caret) ────────────────────── */

static AETHER_PAINT_CONTROL_NOINLINE void paint_control(aether_display_list_builder_s* builder,
                           aether_layout_box_s* box,
                           aether_node_s* focused_element,
                           const paint_context_s& ctx,
                           std::vector<aether_paint_command_t>& cmds)
{
    // UA-CB: a checkbox/radio has no text and no caret (a focused one draws only the generic focus ring).
    if (box->checkable_kind != 0) return;
    if (builder->native_text_runs) {
        using namespace aether::rendering;
        const auto& atomic = box->atomic_control;
        const auto& presentation = atomic.presentation;
        if (!builder->native_control_runs || !presentation || presentation->profile != 2 ||
            !presentation->record || presentation->record->node() != box->element ||
            presentation->record->style() != box->style.style_owner() ||
            box->control_display_text != presentation->text ||
            box->control_shows_placeholder != presentation->shows_placeholder || box->native_text.run)
            throw std::runtime_error("native control identity missing");
        const auto caret = [&] {
            if(!builder->native_interaction || box->element!=focused_element)return;
            const auto& c=box->content_box;
            if(c.width<=0 || c.height<=0)return;
            const float advance=presentation->shows_placeholder || presentation->text.empty()?0.f:atomic.text.run->metrics.width;
            if(!std::isfinite(advance)||advance<0)throw std::runtime_error("native caret metrics invalid");
            const float width=std::min(1.f,c.width),height=std::min(c.height,std::max(1.f,box->style.font_size*1.15f));
            const aether_rectf r{c.x+std::min(advance,std::max(0.f,c.width-width)),c.y+(c.height-height)/2.f,width,height};
            emit_push_clip(cmds,c,{});
            emit_fill_rounded_rect(cmds,r,{},box->style.color);
            emit_pop_clip(cmds);
        };
        HTML_LTR_STAGE(control_clip);
        NativeControlEntry evidence;
        evidence.owner = box->element;
        evidence.placement = atomic;
        evidence.clip = box->content_box;
        if (presentation->text.empty()) {
            if (atomic.text.run || atomic.occurrence || atomic.text.baseline != 0 ||
                presentation->kind != html_ltr::ControlKind::empty)
                throw std::runtime_error("native empty control has text");
            builder->native_control_runs->push_back(std::move(evidence));
            caret();
            return;
        }
        const auto& run = atomic.text.run;
        if (!run || !atomic.occurrence || run->source != presentation->text ||
            atomic.text.baseline != run->metrics.baseline ||
            presentation->kind == html_ltr::ControlKind::empty ||
            !run->font || float(run->font->size_26_6)/64.f != box->style.font_size)
            throw std::runtime_error("native control run missing");
        const auto& clip = box->content_box;
        evidence.run_rect = {clip.x, clip.y + std::max(0.f, (clip.height-run->metrics.height)/2.f),
                             run->metrics.width, run->metrics.height};
        // Keep the natural run geometry, even for a zero-width content clip.
        // Decorations were emitted before this exact clip/text/pop scope.
        evidence.push_index = cmds.size();
        emit_push_clip(cmds, clip, {});
        evidence.draw_index = cmds.size();
        aether_paint_command_t command{};
        paint_command_guard_s guard{command};
        command.tag = AETHER_PAINT_DRAW_TEXT;
        command.data.draw_text.text = checked_strdup(presentation->text.c_str());
        command.data.draw_text.rect = evidence.run_rect;
        // The immutable resolved owner supplies the alias, just as for ordinary
        // text. Native profiles validate the alias against their bound font bytes.
        strncpy(command.data.draw_text.font_family, box->style.text_family(), sizeof(command.data.draw_text.font_family)-1);
        command.data.draw_text.font_size = box->style.font_size;
        command.data.draw_text.font_weight = box->style.font_weight;
        command.data.draw_text.text_align = AETHER_TEXT_ALIGN_START;
        command.data.draw_text.color = presentation->color;
        command.data.draw_text.wrap = AETHER_FALSE;
        command.data.draw_text.letter_spacing = box->style.letter_spacing;
        cmds.push_back(command);
        guard.release();
        auto placement = atomic.text;
        placement.baseline += evidence.run_rect.y;
        builder->native_text_runs->push_back({evidence.draw_index, std::move(placement)});
        evidence.pop_index = cmds.size();
        emit_pop_clip(cmds);
        builder->native_control_runs->push_back(std::move(evidence));
        caret();
        return;
    }
    auto* element = box->element;
    const auto view = style_for_box(builder, box);
    const auto& style = view.scalars();

    const bool contextual = builder->style_pin->base_contextual();
    const std::string displayed = contextual ? box->control_display_text : aether_opaque_control_display_text(element, style);
    // Contextual paint never consults live control values. Legacy callers keep
    // the historical live-DOM adapter until they adopt revision snapshots.
    bool shows_placeholder = box->control_shows_placeholder;
    if (!contextual) {
        const auto value = element->attributes.find("value");
        shows_placeholder = value == element->attributes.end() || value->second.empty();
    }
    aether_color_rgba color = !shows_placeholder
        ? style.color
        : aether_color_rgba{0.42f, 0.45f, 0.5f, 1.0f};

    // TEXT-EDIT P1: with a host edit view for this focused control the text is the host's value, scrolled by view.scroll_x, and the caret is
    // placed by the Blink caret rules (text_edit_geometry.h); without one the historic end-of-text caret below is kept verbatim.
    const auto& edit_view = builder->text_edit;
    const bool edit_active = edit_view.element && edit_view.element == element && element == focused_element &&
        (builder->contextual_text_measurer || builder->text_measurer);
    if (edit_active) {
        const auto geometry = make_text_edit_geometry(builder, box, edit_view);
        const std::string& drawn = geometry.empty_value ? displayed : geometry.displayed;
        const bool overflows = geometry.text_width > box->content_box.width;
        aether_rectf text_rect = box->content_box;
        const bool shifted = overflows || edit_view.scroll_x != 0.f;
        if (shifted) {
            text_rect.x = box->content_box.x - edit_view.scroll_x;
            text_rect.width = std::max(box->content_box.width + edit_view.scroll_x, std::ceil(geometry.text_width) + 2.f);
            emit_push_clip(cmds, box->content_box, {});
        }
        emit_text_shadows(cmds, view, drawn.c_str(), text_rect, style.text_align, false, ctx.effective_opacity);
        emit_draw_text(cmds, drawn.c_str(), text_rect,
                       style.text_family(), style.font_size, style.font_weight,
                       shifted ? static_cast<int32_t>(AETHER_TEXT_ALIGN_START) : style.text_align,
                       apply_opacity(color, ctx.effective_opacity), false, style.letter_spacing);
        if (shifted) emit_pop_clip(cmds);
        const std::size_t length = edit_view.value.size();
        const std::size_t anchor = std::min<std::size_t>(static_cast<std::size_t>(std::max(0, edit_view.anchor)), length);
        const std::size_t focus = std::min<std::size_t>(static_cast<std::size_t>(std::max(0, edit_view.focus)), length);
        // frame_caret.cc:318-351 ShouldShowCaret: a caret only for a collapsed selection, in the visible blink phase.
        if (anchor == focus && (edit_view.flags & AETHER_TEXT_EDIT_VIEW_CARET_VISIBLE) &&
            box->content_box.width > 0.f && box->content_box.height > 0.f) {
            const auto rect = text_edit_caret_rect(geometry, focus);
            emit_fill_rounded_rect(cmds, rect, {}, apply_opacity(style.color, ctx.effective_opacity));
        }
        return;
    }

    emit_text_shadows(cmds, view, displayed.c_str(), box->content_box, style.text_align, false,
                      ctx.effective_opacity);
    emit_draw_text(cmds, displayed.c_str(), box->content_box,
                   style.text_family(), style.font_size, style.font_weight,
                   style.text_align,
                   apply_opacity(color, ctx.effective_opacity), false, style.letter_spacing);

    // Caret for focused input
    if (element == focused_element && (builder->contextual_text_measurer || builder->text_measurer)) {
        const auto measures = builder->style_pin->lookup().lookup_measures(element);
        aether::style::CallbackStyleCopy callback_style;
        const auto copy_status = callback_style.prepare(view);
        if (copy_status == AETHER_ERROR_OUT_OF_MEMORY) throw std::bad_alloc();
        if (copy_status != AETHER_OK) throw std::runtime_error("Cannot copy callback style");
        const auto contextual_measurer = builder->contextual_text_measurer;
        const auto measurer = builder->text_measurer;
        void* const callback_data = contextual_measurer
            ? builder->contextual_text_measurer_data : builder->text_measurer_data;
        auto metrics = checked_paint_callback(builder, [&] { return contextual_measurer
            ? contextual_measurer(displayed.c_str(), callback_style.get(),
                measure_used_line_height(measures ? &*measures : nullptr, style), box->content_box.width, callback_data)
            : measurer(displayed.c_str(), callback_style.get(), box->content_box.width, callback_data); });
        // TYP-01: this direct host call bypasses engine_measure_text, so it adds the same letter-spacing.
        metrics.width = aether::layout_text::add_letter_spacing(metrics.width, style.letter_spacing, displayed.c_str());
        float caret_x = std::min(box->content_box.x + box->content_box.width - 1,
                                 box->content_box.x + metrics.width + 1);
        float caret_top = box->content_box.y
            + std::max(1.f, (box->content_box.height - style.font_size * 1.15f) / 2);
        float caret_h = std::min(box->content_box.height - 2, style.font_size * 1.15f);
        emit_fill_rounded_rect(cmds,
                               {caret_x, caret_top, 1, std::max(1.f, caret_h)},
                               {}, apply_opacity(style.color, ctx.effective_opacity));
    }
}

#undef AETHER_PAINT_CONTROL_NOINLINE

/* ══════════════════════════════════════════════════════════════════════
   C ABI implementation
   ══════════════════════════════════════════════════════════════════════ */

// Copia profunda de un comando (textos, paradas de degradado, fuente de la
// imagen y filtros de fondo). Lanza bad_alloc; `out` queda con lo copiado
// hasta ahí y se libera con aether_paint_command_free.
static void copy_paint_command(const aether_paint_command_t& src, aether_paint_command_t* out_cmd) {
    out_cmd->tag = src.tag;
    switch (src.tag) {
        case AETHER_PAINT_FILL_ROUNDED_RECT:
            out_cmd->data.fill_rounded_rect = src.data.fill_rounded_rect;
            break;
        case AETHER_PAINT_DRAW_BOX_SHADOW:
            out_cmd->data.draw_box_shadow = src.data.draw_box_shadow;
            break;
        case AETHER_PAINT_FILL_ROUNDED_RECT_GRADIENT:
            out_cmd->data.fill_rounded_rect_gradient.rect = src.data.fill_rounded_rect_gradient.rect;
            out_cmd->data.fill_rounded_rect_gradient.radii = src.data.fill_rounded_rect_gradient.radii;
            out_cmd->data.fill_rounded_rect_gradient.gradient_rect = src.data.fill_rounded_rect_gradient.gradient_rect;
            out_cmd->data.fill_rounded_rect_gradient.opacity = src.data.fill_rounded_rect_gradient.opacity;
            out_cmd->data.fill_rounded_rect_gradient.gradient = copy_gradient(src.data.fill_rounded_rect_gradient.gradient);
            break;
        case AETHER_PAINT_STROKE_ROUNDED_RECT:
            out_cmd->data.stroke_rounded_rect = src.data.stroke_rounded_rect;
            break;
        case AETHER_PAINT_FILL_BORDER_SIDE:
            out_cmd->data.fill_border_side = src.data.fill_border_side;
            break;
        case AETHER_PAINT_DRAW_TEXT:
            out_cmd->data.draw_text.text = checked_strdup(src.data.draw_text.text);
            out_cmd->data.draw_text.rect = src.data.draw_text.rect;
            strncpy(out_cmd->data.draw_text.font_family, src.data.draw_text.font_family,
                    sizeof(out_cmd->data.draw_text.font_family) - 1);
            out_cmd->data.draw_text.font_size = src.data.draw_text.font_size;
            out_cmd->data.draw_text.font_weight = src.data.draw_text.font_weight;
            out_cmd->data.draw_text.text_align = src.data.draw_text.text_align;
            out_cmd->data.draw_text.color = src.data.draw_text.color;
            out_cmd->data.draw_text.wrap = src.data.draw_text.wrap;
            out_cmd->data.draw_text.letter_spacing = src.data.draw_text.letter_spacing;
            out_cmd->data.draw_text.font_style = src.data.draw_text.font_style; // ABI 0.51
            out_cmd->data.draw_text.decoration = src.data.draw_text.decoration; // ABI 0.51
            break;
        case AETHER_PAINT_DRAW_TEXT_GRADIENT:
            out_cmd->data.draw_text_gradient.text = checked_strdup(src.data.draw_text_gradient.text);
            out_cmd->data.draw_text_gradient.rect = src.data.draw_text_gradient.rect;
            strncpy(out_cmd->data.draw_text_gradient.font_family, src.data.draw_text_gradient.font_family,
                    sizeof(out_cmd->data.draw_text_gradient.font_family) - 1);
            out_cmd->data.draw_text_gradient.font_size = src.data.draw_text_gradient.font_size;
            out_cmd->data.draw_text_gradient.font_weight = src.data.draw_text_gradient.font_weight;
            out_cmd->data.draw_text_gradient.text_align = src.data.draw_text_gradient.text_align;
            out_cmd->data.draw_text_gradient.gradient = copy_gradient(src.data.draw_text_gradient.gradient);
            out_cmd->data.draw_text_gradient.opacity = src.data.draw_text_gradient.opacity;
            out_cmd->data.draw_text_gradient.letter_spacing = src.data.draw_text_gradient.letter_spacing;
            out_cmd->data.draw_text_gradient.font_style = src.data.draw_text_gradient.font_style; // ABI 0.51
            out_cmd->data.draw_text_gradient.decoration = src.data.draw_text_gradient.decoration; // ABI 0.51
            break;
        case AETHER_PAINT_DRAW_TEXT_SHADOW:
            out_cmd->data.draw_text_shadow.text = checked_strdup(src.data.draw_text_shadow.text);
            out_cmd->data.draw_text_shadow.rect = src.data.draw_text_shadow.rect;
            strncpy(out_cmd->data.draw_text_shadow.font_family, src.data.draw_text_shadow.font_family,
                    sizeof(out_cmd->data.draw_text_shadow.font_family) - 1);
            out_cmd->data.draw_text_shadow.font_size = src.data.draw_text_shadow.font_size;
            out_cmd->data.draw_text_shadow.font_weight = src.data.draw_text_shadow.font_weight;
            out_cmd->data.draw_text_shadow.text_align = src.data.draw_text_shadow.text_align;
            out_cmd->data.draw_text_shadow.shadow = src.data.draw_text_shadow.shadow;
            out_cmd->data.draw_text_shadow.wrap = src.data.draw_text_shadow.wrap;
            out_cmd->data.draw_text_shadow.letter_spacing = src.data.draw_text_shadow.letter_spacing;
            out_cmd->data.draw_text_shadow.font_style = src.data.draw_text_shadow.font_style; // ABI 0.51
            out_cmd->data.draw_text_shadow.decoration = src.data.draw_text_shadow.decoration; // ABI 0.51
            break;
        case AETHER_PAINT_PUSH_CLIP:
            out_cmd->data.push_clip = src.data.push_clip;
            break;
        case AETHER_PAINT_DRAW_BACKGROUND_IMAGE:
            out_cmd->data.draw_background_image = src.data.draw_background_image;
            out_cmd->data.draw_background_image.source = nullptr;
            out_cmd->data.draw_background_image.source = checked_strdup(src.data.draw_background_image.source);
            break;
        case AETHER_PAINT_APPLY_BACKDROP_FILTER:
            out_cmd->data.apply_backdrop_filter.rect = src.data.apply_backdrop_filter.rect;
            out_cmd->data.apply_backdrop_filter.radii = src.data.apply_backdrop_filter.radii;
            if (aether_backdrop_filter_list_copy(&src.data.apply_backdrop_filter.filters,
                                                   &out_cmd->data.apply_backdrop_filter.filters) != AETHER_TRUE) throw std::bad_alloc();
            break;
        case AETHER_PAINT_PUSH_TRANSFORM:
            out_cmd->data.push_transform = src.data.push_transform;
            break;
        case AETHER_PAINT_PUSH_SCROLL_OFFSET:
            out_cmd->data.push_scroll_offset = src.data.push_scroll_offset;
            break;
        case AETHER_PAINT_DRAW_SCROLLBAR_CHROME:
            out_cmd->data.draw_scrollbar_chrome = src.data.draw_scrollbar_chrome;
            break;
        case AETHER_PAINT_BEGIN_PAINT_CHUNK:
        case AETHER_PAINT_END_PAINT_CHUNK:
            out_cmd->data.paint_chunk = src.data.paint_chunk;
            break;
        case AETHER_PAINT_BEGIN_OPACITY_GROUP:
        case AETHER_PAINT_END_OPACITY_GROUP:
            out_cmd->data.opacity_group = src.data.opacity_group;
            break;
        case AETHER_PAINT_POP_CLIP:
        case AETHER_PAINT_POP_TRANSFORM:
        case AETHER_PAINT_POP_SCROLL_OFFSET:
            break;
    }
}

extern "C" {

AETHER_API aether_status_t aether_display_list_builder_create(
    aether_text_measurer_fn text_measurer, void* text_measurer_data,
    aether_display_list_builder_t* out_builder)
{
    if (!out_builder) return AETHER_ERROR_NULL_ARG;
    auto* b = new(std::nothrow) aether_display_list_builder_s();
    if (!b) return AETHER_ERROR_OUT_OF_MEMORY;
    b->text_measurer = text_measurer;
    b->text_measurer_data = text_measurer_data;
    *out_builder = b;
    return AETHER_OK;
}

AETHER_API void aether_display_list_builder_destroy(aether_display_list_builder_t builder) {
    delete builder;
}

AETHER_API void aether_display_list_builder_set_image_dimensions_callback(
    aether_display_list_builder_t builder, aether_image_dimensions_fn callback, void* user_data) {
    if (!builder) return;
    builder->image_dimensions = callback;
    builder->image_dimensions_data = user_data;
}

AETHER_API void aether_display_list_builder_set_transition_runtime(
    aether_display_list_builder_t builder, aether_transition_runtime_t runtime) {
    if (!builder) return;
    // The builder borrows the runtime handle; the caller owns its lifetime.
    builder->transition_runtime = runtime;
}

AETHER_API aether_status_t aether_display_list_build(
    aether_display_list_builder_t builder, aether_layout_result_t layout,
    aether_node_t focused_element, aether_display_list_t* out_list)
{
    return aether_display_list_build_with_styles(builder, layout,
                                                 nullptr,
                                                 focused_element, out_list);
}

AETHER_API aether_status_t aether_display_list_build_with_styles(
    aether_display_list_builder_t builder, aether_layout_result_t layout,
    aether_style_map_t current_styles, aether_node_t focused_element,
    aether_display_list_t* out_list)
{
    if (!builder || !layout || !out_list) return AETHER_ERROR_NULL_ARG;
    if (builder->style_pin) return AETHER_ERROR_INVALID_STATE;
    aether::layout::LayoutOperationPin geometry_pin(layout);
    aether::layout::StyleOperationPin style_pin(layout->assets,
        aether::style::pin_style_map(current_styles), current_styles != nullptr);
    if (!layout->root || !style_pin.structure_valid() || !style_pin.accepts_override())
        return AETHER_ERROR_INVALID_STATE;
    const aether::layout::CallbackEpochGuard base_epoch(style_pin.base_version());
    const aether::layout::CallbackEpochGuard selected_epoch(style_pin.selected_version());
    const aether::layout::CallbackEpochGuard document_epoch(style_pin.document_lifetime());
    struct build_scope_s {
        aether_display_list_builder_s* builder;
        ~build_scope_s() { builder->border_groups = nullptr; builder->native_gradient_output = nullptr; builder->canvas_background_source = nullptr; builder->style_pin = nullptr; builder->layout = nullptr; }
    } scope{builder};
    builder->viewport = layout->viewport;
    builder->root_font_size = layout->root_font_size;
    builder->scale_quarters = layout->scale_quarters;
    builder->style_pin = &style_pin;
    builder->layout = layout;

    std::unique_ptr<aether_display_list_s> list_owner(new(std::nothrow) aether_display_list_s());
    auto* list = list_owner.get();
    if (!list) return AETHER_ERROR_OUT_OF_MEMORY;

    try {
    validate_native_root(builder,layout);
    validate_native_gradient_domain(builder,layout->root->element);
    builder->border_groups = &list->border_groups;
    builder->native_gradient_output = builder->opacity_events ? list : nullptr;
    if (!builder->opacity_events) { builder->opacity_parents.clear(); builder->opacity_serial = 0; }
    builder->canvas_background_source = nullptr;
    paint_canvas_background(builder, layout, list->commands);
    paint_box(builder, layout->root, focused_element, paint_context_s{}, list->commands);
    builder->canvas_background_source = nullptr;
    builder->style_pin = nullptr;
    builder->layout = nullptr;
    if (!base_epoch.valid() || !selected_epoch.valid() || !document_epoch.valid() || !style_pin.structure_valid())
        return AETHER_ERROR_INVALID_STATE;
    *out_list = list_owner.release();
    return AETHER_OK;
    } catch (const std::bad_alloc&) { return AETHER_ERROR_OUT_OF_MEMORY; }
    catch (...) { return AETHER_ERROR_INVALID_STATE; }
}

AETHER_API aether_status_t aether_display_list_build_node_with_styles(
    aether_display_list_builder_t builder,
    aether_layout_result_t layout,
    aether_style_map_t current_styles,
    aether_node_t element,
    aether_node_t focused_element,
    aether_display_list_t* out_list)
{
    if (!builder || !layout || !element || !out_list) return AETHER_ERROR_NULL_ARG;
    if (builder->style_pin) return AETHER_ERROR_INVALID_STATE;
    aether::layout::LayoutOperationPin geometry_pin(layout);
    aether::layout::StyleOperationPin style_pin(layout->assets,
        aether::style::pin_style_map(current_styles), current_styles != nullptr);
    if (!layout->root || !style_pin.structure_valid() || !style_pin.accepts_override())
        return AETHER_ERROR_INVALID_STATE;
    const aether::layout::CallbackEpochGuard base_epoch(style_pin.base_version());
    const aether::layout::CallbackEpochGuard selected_epoch(style_pin.selected_version());
    const aether::layout::CallbackEpochGuard document_epoch(style_pin.document_lifetime());
    struct build_scope_s {
        aether_display_list_builder_s* builder;
        ~build_scope_s() { builder->border_groups = nullptr; builder->native_gradient_output = nullptr; builder->canvas_background_source = nullptr; builder->style_pin = nullptr; builder->layout = nullptr; }
    } scope{builder};
    builder->viewport = layout->viewport;
    builder->root_font_size = layout->root_font_size;
    builder->scale_quarters = layout->scale_quarters;
    builder->style_pin = &style_pin;
    builder->layout = layout;
    builder->canvas_background_source = nullptr;

    std::unique_ptr<aether_display_list_s> list_owner(new(std::nothrow) aether_display_list_s());
    auto* list = list_owner.get();
    if (!list) {
        builder->style_pin = nullptr;
        builder->layout = nullptr;
        return AETHER_ERROR_OUT_OF_MEMORY;
    }

    try {
    // An isolated subtree excludes ancestor/canvas state. Root/document nodes
    // cannot use this route, even when their current opacity happens to be 1.
    if(builder->opacity_events && (element==layout->root->element ||
       element==document_element_for(layout->root->element) || element->type==AETHER_NODE_DOCUMENT))
        return AETHER_ERROR_INVALID_STATE;
    validate_native_gradient_domain(builder,element);
    builder->border_groups = &list->border_groups;
    builder->native_gradient_output = builder->opacity_events ? list : nullptr;
    if (!builder->opacity_events) { builder->opacity_parents.clear(); builder->opacity_serial = 0; }
    if (auto* box = layout->find_primary_box(element)) {
        paint_box(builder, box, focused_element, isolated_context(builder, box), list->commands);
    }

    builder->style_pin = nullptr;
    builder->layout = nullptr;
    if (!base_epoch.valid() || !selected_epoch.valid() || !document_epoch.valid() || !style_pin.structure_valid())
        return AETHER_ERROR_INVALID_STATE;
    *out_list = list_owner.release();
    return AETHER_OK;
    } catch (const std::bad_alloc&) { return AETHER_ERROR_OUT_OF_MEMORY; }
    catch (...) { return AETHER_ERROR_INVALID_STATE; }
}

AETHER_API void aether_display_list_destroy(aether_display_list_t list) {
    delete list;
}

AETHER_API int32_t aether_display_list_get_count(aether_display_list_t list) {
    if (!list) return 0;
    return static_cast<int32_t>(list->commands.size());
}

AETHER_API aether_status_t aether_display_list_get_command(
    aether_display_list_t list, int32_t index, aether_paint_command_t* out_cmd)
{
    if (!list || !out_cmd) return AETHER_ERROR_NULL_ARG;
    if (index < 0 || index >= static_cast<int32_t>(list->commands.size())) {
        return AETHER_ERROR_INVALID_STATE;
    }

    auto* destination = out_cmd;
    aether_paint_command_t prepared{};
    paint_command_guard_s guard{prepared};
    out_cmd = &prepared;
    try {
    const auto& src = list->commands[index];
    copy_paint_command(src, out_cmd);
    *destination = prepared;
    guard.release();
    return AETHER_OK;
    } catch (const std::bad_alloc&) { return AETHER_ERROR_OUT_OF_MEMORY; }
}

// ABI 0.55: lista hecha por el anfitrión desde comandos propios (el módulo
// .NET de la superficie con GPU). Se copian enteros; la entrada no se toca.
AETHER_API aether_status_t aether_display_list_create(const aether_paint_command_t* commands, size_t count,
                                                      aether_display_list_t* out_list) {
    if (!out_list) return AETHER_ERROR_NULL_ARG;
    *out_list = nullptr;
    if (count && !commands) return AETHER_ERROR_NULL_ARG;
    if (count > AETHER_DISPLAY_LIST_CREATE_MAX_COMMANDS) return AETHER_ERROR_LIMIT_EXCEEDED;
    const auto valid_gradient = [](const aether_linear_gradient& g) {
        return g.stop_count >= 0 && g.stop_count <= 4096 && (g.stop_count == 0 || g.stops);
    };
    for (size_t i = 0; i < count; ++i) {
        const auto& c = commands[i];
        // La etiqueta viene del anfitrion: se lee como entero, porque un valor
        // fuera del enum no se puede cargar como aether_paint_command_tag_t.
        static_assert(sizeof(aether_paint_command_tag_t) == sizeof(std::int32_t));
        std::int32_t raw_tag{};
        std::memcpy(&raw_tag, &c.tag, sizeof raw_tag);
        if (raw_tag < 0 || raw_tag > AETHER_PAINT_END_OPACITY_GROUP) return AETHER_ERROR_INVALID_ARGUMENT;
        switch (c.tag) {
            case AETHER_PAINT_DRAW_TEXT: if (!c.data.draw_text.text) return AETHER_ERROR_INVALID_ARGUMENT; break;
            case AETHER_PAINT_DRAW_TEXT_SHADOW: if (!c.data.draw_text_shadow.text) return AETHER_ERROR_INVALID_ARGUMENT; break;
            case AETHER_PAINT_DRAW_TEXT_GRADIENT:
                if (!c.data.draw_text_gradient.text || !valid_gradient(c.data.draw_text_gradient.gradient)) return AETHER_ERROR_INVALID_ARGUMENT;
                break;
            case AETHER_PAINT_FILL_ROUNDED_RECT_GRADIENT:
                if (!valid_gradient(c.data.fill_rounded_rect_gradient.gradient)) return AETHER_ERROR_INVALID_ARGUMENT;
                break;
            case AETHER_PAINT_DRAW_BACKGROUND_IMAGE: if (!c.data.draw_background_image.source) return AETHER_ERROR_INVALID_ARGUMENT; break;
            case AETHER_PAINT_APPLY_BACKDROP_FILTER: {
                const auto& f = c.data.apply_backdrop_filter.filters;
                if (f.count < 0 || f.count > 64 || (f.count && !f.items)) return AETHER_ERROR_INVALID_ARGUMENT;
                break;
            }
            default: break;
        }
    }
    try {
        auto list = std::make_unique<aether_display_list_s>();
        list->commands.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            aether_paint_command_t copy{};
            paint_command_guard_s guard{copy};
            copy_paint_command(commands[i], &copy);
            list->commands.push_back(copy);
            guard.release();
        }
        *out_list = list.release();
        return AETHER_OK;
    } catch (const std::bad_alloc&) { return AETHER_ERROR_OUT_OF_MEMORY; }
    catch (...) { return AETHER_ERROR_INTERNAL; }
}

AETHER_API void aether_paint_command_free(aether_paint_command_t* cmd) {
    if (!cmd) return;
    switch (cmd->tag) {
        case AETHER_PAINT_DRAW_TEXT:
            free(cmd->data.draw_text.text);
            cmd->data.draw_text.text = nullptr;
            break;
        case AETHER_PAINT_DRAW_TEXT_GRADIENT:
            free(cmd->data.draw_text_gradient.text);
            cmd->data.draw_text_gradient.text = nullptr;
            aether_linear_gradient_free(&cmd->data.draw_text_gradient.gradient);
            break;
        case AETHER_PAINT_DRAW_TEXT_SHADOW:
            free(cmd->data.draw_text_shadow.text);
            cmd->data.draw_text_shadow.text = nullptr;
            break;
        case AETHER_PAINT_FILL_ROUNDED_RECT_GRADIENT:
            aether_linear_gradient_free(&cmd->data.fill_rounded_rect_gradient.gradient);
            break;
        case AETHER_PAINT_DRAW_BACKGROUND_IMAGE:
            free(cmd->data.draw_background_image.source);
            cmd->data.draw_background_image.source = nullptr;
            break;
        case AETHER_PAINT_APPLY_BACKDROP_FILTER:
            aether_backdrop_filter_list_free(&cmd->data.apply_backdrop_filter.filters);
            break;
        default: break;
    }
}

} // extern "C"

AETHER_API aether_status_t aether_display_list_builder_set_opacity_groups(
    aether_display_list_builder_t builder, aether_bool_t enabled) {
    if (!builder) return AETHER_ERROR_NULL_ARG;
    if (enabled != AETHER_TRUE && enabled != AETHER_FALSE) return AETHER_ERROR_INVALID_ARGUMENT;
    builder->public_opacity_groups = enabled == AETHER_TRUE;
    return AETHER_OK;
}

AETHER_API void aether_display_list_builder_set_contextual_text_measurer(aether_display_list_builder_t builder,
    aether_text_measurer_contextual_fn callback, void* data) {
    if (!builder) return;
    builder->contextual_text_measurer = callback;
    builder->contextual_text_measurer_data = data;
}

namespace aether::rendering {
namespace {
aether_status_t build_scroll(aether_display_list_builder_t b,aether_layout_result_t l,
 aether_style_map_t styles,aether_node_t node,const NativeScrollInput* input,std::unique_ptr<NativePaintList>& out,aether_node_t focused=nullptr,bool interaction=false) noexcept {
 if(!b||!l)return AETHER_ERROR_NULL_ARG;
 if(b->style_pin||b->opacity_events)return AETHER_ERROR_INVALID_STATE;
 try {
  if(input && input->size()>65536)return AETHER_ERROR_INVALID_STATE;
  auto candidate=std::make_unique<NativePaintList>();
  struct Reset {aether_display_list_builder_t b; ~Reset(){b->opacity_events=nullptr;b->native_text_runs=nullptr;b->native_control_runs=nullptr;b->native_interaction=nullptr;b->opacity_parents.clear();b->opacity_serial=0;b->native_scroll_depth=0;}} reset{b};
  b->opacity_events=&candidate->events;
  b->native_text_runs=&candidate->text_runs;
  b->native_control_runs=&candidate->control_runs;
  if(interaction){candidate->interaction_focus.requested=focused;b->native_interaction=&candidate->interaction_focus;}
  const auto status=node?aether_display_list_build_node_with_styles(b,l,styles,node,focused,&NativeListAccess::list(*candidate)):
    aether_display_list_build_with_styles(b,l,styles,focused,&NativeListAccess::list(*candidate));
  if(status!=AETHER_OK)return status;
  auto list=NativeListAccess::list(*candidate);
  if(list->commands.size()>65536)return AETHER_ERROR_INVALID_STATE;
  std::size_t text_index=0, glyph_count=0;
  for(std::size_t i=0;i<list->commands.size();++i) {
   const auto tag=list->commands[i].tag;
   if(tag==AETHER_PAINT_DRAW_TEXT_GRADIENT)
    return AETHER_ERROR_INVALID_STATE;
   if(tag!=AETHER_PAINT_DRAW_TEXT)continue;
   if(text_index>=candidate->text_runs.size())return AETHER_ERROR_INVALID_STATE;
   const auto& entry=candidate->text_runs[text_index++];
   if(entry.command_index!=i || !entry.placement.run ||
      !std::isfinite(entry.placement.baseline))return AETHER_ERROR_INVALID_STATE;
   glyph_count+=entry.placement.run->glyphs.size();
   if(glyph_count>text::max_frame_glyphs)return AETHER_ERROR_INVALID_STATE;
  }
  if(text_index!=candidate->text_runs.size())return AETHER_ERROR_INVALID_STATE;
  std::vector<std::int64_t> ids;
  for(const auto& c:list->commands) {
   if(c.tag==AETHER_PAINT_PUSH_SCROLL_OFFSET)ids.push_back(c.data.push_scroll_offset.scroll_container_id);
   if(c.tag==AETHER_PAINT_DRAW_SCROLLBAR_CHROME)ids.push_back(c.data.draw_scrollbar_chrome.scroll_container_id);
  }
  std::sort(ids.begin(),ids.end());ids.erase(std::unique(ids.begin(),ids.end()),ids.end());
  NativeScrollInput sorted=input?*input:NativeScrollInput{};
  if(!input)for(auto id:ids)sorted.push_back({id,0,0});
  std::sort(sorted.begin(),sorted.end(),[](const auto& a,const auto& b){return a.id<b.id;});
  if(sorted.size()!=ids.size())return AETHER_ERROR_INVALID_STATE;
  for(std::size_t i=0;i<ids.size();++i)if(ids[i]<=0||sorted[i].id!=ids[i])return AETHER_ERROR_INVALID_STATE;
  // Build one bounded map of element IDs, not one traversal per command.
  std::unordered_map<std::int64_t,const aether_layout_box_s*> boxes;
  for(const auto& item:l->primary_boxes)if(item.first)boxes.emplace(item.first->style_node_id,item.second);
  for(const auto& offset:sorted) {
   const auto it=boxes.find(offset.id);
   if(it==boxes.end()||it->second==l->root)return AETHER_ERROR_INVALID_STATE;
   const auto& box=*it->second;
   const double rx=box.scroll.scrollable_overflow_x,ry=box.scroll.scrollable_overflow_y;
   if(!std::isfinite(rx)||!std::isfinite(ry)||rx<0||ry<0||rx>65536||ry>65536||
      !std::isfinite(offset.x)||!std::isfinite(offset.y)||offset.x<0||offset.y<0||offset.x>rx||offset.y>ry)
    return AETHER_ERROR_INVALID_STATE;
   // Resolver API is float. Require exact representability so the thumb and
   // content use precisely the same frozen offset rather than separate rounding.
   const float x=static_cast<float>(offset.x),y=static_cast<float>(offset.y);
   if(double(x)!=offset.x||double(y)!=offset.y)return AETHER_ERROR_INVALID_STATE;
   candidate->scroll.push_back({offset.id,offset.x,offset.y,rx,ry,aether_resolve_scrollbar_geometry(box,{x,y})});
  }
  out=std::move(candidate);return AETHER_OK;
 }catch(const std::bad_alloc&){return AETHER_ERROR_OUT_OF_MEMORY;}catch(...){return AETHER_ERROR_INVALID_STATE;}
}
}
aether_status_t build_native_opacity(aether_display_list_builder_t b,aether_layout_result_t l,
 aether_style_map_t styles,aether_node_t node,std::unique_ptr<NativePaintList>& out) noexcept {
 return build_scroll(b,l,styles,node,nullptr,out);
}
aether_status_t build_native_opacity(aether_display_list_builder_t b,aether_layout_result_t l,
 aether_style_map_t styles,aether_node_t node,const NativeScrollInput& input,std::unique_ptr<NativePaintList>& out) noexcept {
 return build_scroll(b,l,styles,node,&input,out);
}
aether_status_t build_native_interaction(aether_display_list_builder_t b,aether_layout_result_t l,
 aether_style_map_t styles,aether_node_t focused,std::unique_ptr<NativePaintList>& out) noexcept {
 return build_scroll(b,l,styles,nullptr,nullptr,out,focused,true);
}

}

/* ── TEXT-EDIT P1 (ABI 0.50): text edit view + geometry queries ─────────────────────────────────────────────────────────────────────────── */

static aether_status_t validate_text_edit_view(const aether_text_edit_view_t* view) {
    if (!view) return AETHER_ERROR_NULL_ARG;
    if (view->size < sizeof(aether_text_edit_view_t)) return AETHER_ERROR_INVALID_ARGUMENT;
    for (const auto r : view->reserved) if (r != 0) return AETHER_ERROR_INVALID_ARGUMENT;
    if ((view->flags & ~AETHER_TEXT_EDIT_VIEW_CARET_VISIBLE) != 0) return AETHER_ERROR_INVALID_ARGUMENT;
    if (!view->value && view->value_length != 0) return AETHER_ERROR_NULL_ARG;
    if (view->anchor < 0 || view->focus < 0) return AETHER_ERROR_INVALID_ARGUMENT;
    if (!std::isfinite(view->scroll_x) || view->scroll_x < 0.f) return AETHER_ERROR_INVALID_ARGUMENT;
    return AETHER_OK;
}

static text_edit_paint_view_s copy_text_edit_view(aether_node_t element, const aether_text_edit_view_t* view) {
    text_edit_paint_view_s copy;
    copy.element = element;
    if (view->value_length) copy.value.assign(reinterpret_cast<const char16_t*>(view->value), view->value_length);
    copy.anchor = view->anchor;
    copy.focus = view->focus;
    copy.scroll_x = view->scroll_x;
    copy.flags = view->flags;
    copy.font_metrics = view->font_metrics;
    copy.font_metrics_user_data = view->font_metrics_user_data;
    return copy;
}

template <typename Query>
static aether_status_t run_text_edit_query(aether_display_list_builder_t builder, aether_layout_result_t layout, aether_style_map_t current_styles,
                                           aether_node_t element, const aether_text_edit_view_t* view, Query&& query)
{
    if (!builder || !layout || !element) return AETHER_ERROR_NULL_ARG;
    if (const auto status = validate_text_edit_view(view); status != AETHER_OK) return status;
    if (builder->style_pin) return AETHER_ERROR_INVALID_STATE;
    if (!builder->contextual_text_measurer && !builder->text_measurer) return AETHER_ERROR_INVALID_STATE;
    aether::layout::LayoutOperationPin geometry_pin(layout);
    aether::layout::StyleOperationPin style_pin(layout->assets, aether::style::pin_style_map(current_styles), current_styles != nullptr);
    if (!layout->root || !style_pin.structure_valid() || !style_pin.accepts_override()) return AETHER_ERROR_INVALID_STATE;
    const aether::layout::CallbackEpochGuard base_epoch(style_pin.base_version());
    const aether::layout::CallbackEpochGuard selected_epoch(style_pin.selected_version());
    const aether::layout::CallbackEpochGuard document_epoch(style_pin.document_lifetime());
    struct query_scope_s {
        aether_display_list_builder_s* builder;
        ~query_scope_s() { builder->style_pin = nullptr; builder->layout = nullptr; }
    } scope{builder};
    builder->viewport = layout->viewport;
    builder->root_font_size = layout->root_font_size;
    builder->scale_quarters = layout->scale_quarters;
    builder->style_pin = &style_pin;
    builder->layout = layout;
    try {
        auto* box = layout->find_primary_box(element);
        if (!box || !aether_form_control_is_opaque_single_line(element) || box->checkable_kind != 0) return AETHER_ERROR_INVALID_ARGUMENT;
        const auto copy = copy_text_edit_view(element, view);
        const auto geometry = make_text_edit_geometry(builder, box, copy);
        if (!base_epoch.valid() || !selected_epoch.valid() || !document_epoch.valid() || !style_pin.structure_valid()) return AETHER_ERROR_INVALID_STATE;
        query(geometry, copy);
        return AETHER_OK;
    } catch (const std::bad_alloc&) { return AETHER_ERROR_OUT_OF_MEMORY; }
    catch (...) { return AETHER_ERROR_INVALID_STATE; }
}

extern "C" {

AETHER_API aether_status_t aether_display_list_builder_set_text_edit_view(
    aether_display_list_builder_t builder, aether_node_t element, const aether_text_edit_view_t* view)
{
    if (!builder) return AETHER_ERROR_NULL_ARG;
    if (!element || !view) {
        builder->text_edit = text_edit_paint_view_s{};
        return AETHER_OK;
    }
    if (const auto status = validate_text_edit_view(view); status != AETHER_OK) return status;
    try {
        builder->text_edit = copy_text_edit_view(element, view);
    } catch (const std::bad_alloc&) { return AETHER_ERROR_OUT_OF_MEMORY; }
    return AETHER_OK;
}

AETHER_API aether_status_t aether_display_list_builder_text_edit_offset_at_point(
    aether_display_list_builder_t builder, aether_layout_result_t layout, aether_style_map_t styles, aether_node_t element,
    const aether_text_edit_view_t* view, float x, int32_t* out_offset)
{
    if (!out_offset) return AETHER_ERROR_NULL_ARG;
    if (!std::isfinite(x)) return AETHER_ERROR_INVALID_ARGUMENT;
    return run_text_edit_query(builder, layout, styles, element, view, [&](const text_edit_geometry_s& g, const text_edit_paint_view_s& v) {
        aether::editing::caret_line_input in;
        in.container_width = g.content.width;
        in.text_width = g.text_width;
        in.text_align = g.align;
        in.caret_width = g.caret_width;
        in.device_scale = g.device_scale;
        const float line_left = aether::editing::compute_caret_in_line(in).line_left;
        // The text-relative x: layout x - content box left + scroll - the line's alignment offset.
        const float text_x = x - g.content.x + v.scroll_x - line_left;
        *out_offset = static_cast<int32_t>(aether::editing::caret_offset_for_hit_test(
            v.value, text_x, [&](std::size_t offset) { return g.boundary_x(offset); }));
    });
}

AETHER_API aether_status_t aether_display_list_builder_text_edit_caret_rect(
    aether_display_list_builder_t builder, aether_layout_result_t layout, aether_style_map_t styles, aether_node_t element,
    const aether_text_edit_view_t* view, int32_t offset, aether_rectf* out_rect)
{
    if (!out_rect) return AETHER_ERROR_NULL_ARG;
    if (offset < 0) return AETHER_ERROR_INVALID_ARGUMENT;
    return run_text_edit_query(builder, layout, styles, element, view, [&](const text_edit_geometry_s& g, const text_edit_paint_view_s& v) {
        *out_rect = text_edit_caret_rect(g, std::min<std::size_t>(static_cast<std::size_t>(offset), v.value.size()));
    });
}

AETHER_API aether_status_t aether_display_list_builder_text_edit_reveal(
    aether_display_list_builder_t builder, aether_layout_result_t layout, aether_style_map_t styles, aether_node_t element,
    const aether_text_edit_view_t* view, int32_t offset, float* out_scroll_x)
{
    if (!out_scroll_x) return AETHER_ERROR_NULL_ARG;
    if (offset < 0) return AETHER_ERROR_INVALID_ARGUMENT;
    return run_text_edit_query(builder, layout, styles, element, view, [&](const text_edit_geometry_s& g, const text_edit_paint_view_s& v) {
        *out_scroll_x = text_edit_reveal(g, std::min<std::size_t>(static_cast<std::size_t>(offset), v.value.size()));
    });
}

} // extern "C"
