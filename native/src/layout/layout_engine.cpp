#include "initial_canvas.h"
/* ── Layout Engine — core box layout, flow, inline, and intrinsic sizing ─ */
#include "layout_internal.h"
#include "layout_scrollbar.h"
#include "../css/math_slots.h"
#include "../rendering/html_ltr/session.h"
#include "native_text_transaction.h"
using aether::layout::NativeTextAccess;
#include "layout_scroll_bounds.h"
#include "inline_line_resolver.h"
#include "inline_break.h"
#include "line_break.h"
#include "b2_inline_ledger.h"
#include <aether/aether_contextual_transitions.h>
#include "input_hit_test.h"
#include "../animations/transition_runtime.h"
#include <utility>

#include <algorithm>
#include "../primitives/presentation_text.h"
#include <cmath>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

/* ─────────────────────────── helpers ────────────────────────────── */

struct opaque_control_size_s {
    float content_width;
    float content_height;
};

static bool is_opaque_single_line_control(aether_node_s* element) {
    return aether_form_control_is_opaque_single_line(element);
}

// UA-CB: computed px lengths are device px already (style environment dpi_scale); the theme part's 13 css px must follow the same
// factor. Falls back to the engine's scale_quarters (b0 profile) when no measure sidecar exists.
static float checkable_device_scale(const aether_layout_engine_s* engine, aether_node_s* element) {
    if (const auto measures = layout_measures(engine ? engine->measure_styles : nullptr, element)) {
        const float dpi = measures->dpi_scale();
        if (dpi > 0.f) return dpi;
    }
    return engine ? static_cast<float>(engine->scale_quarters) / 4.f : 1.f;
}

static opaque_control_size_s measure_opaque_single_line_control(
    const aether_layout_engine_s* engine,
    aether_node_s* element,
    const BoxStyleSnapshot& style)
{
    if(engine->text_selection() && engine->text_selection()->mode==aether::rendering::text::MeasurementMode::native)
        throw std::invalid_argument("opaque controls outside native text contract");
    const float min_height = std::max(style.font_size * 1.1f, layout_used_line_height(engine, element, style));
    const auto presentation = engine->html_ltr_bridge()
        ? engine->html_ltr_bridge()->control(element, style) : nullptr;
    if (engine->html_ltr_bridge() && !presentation)
        throw std::invalid_argument("native control presentation missing");
    const std::string text = presentation ? presentation->text
        : aether_opaque_control_display_text(element, style);
    if (text.empty()) return {0.f, min_height};
    const auto metrics = engine_measure_text(engine, text.c_str(), &style, 0.f, element);
    return {metrics.width, std::max(metrics.height, min_height)};
}


static float resolve_length(aether_css_length l, float reference,
                             float font_size, float root_font_size,
                             float vp_w, float vp_h, uint32_t scale_quarters) {
    // Ciclo 16 (M8, Rev 4): quarters=4 es identidad — la pública es
    // literalmente resolve_scaled(...,4) (css_length.cpp) — así que se
    // resuelve por la pública y se preserva el contrato histórico que
    // pinnea test_layout_checked_edges (4 llamadas a
    // aether_css_length_resolve por check). L1 (Rev 2) enrutó por
    // resolve_scaled y rompió ese conteo (0 llamadas); la suite no se
    // corrió en los intentos 1-2 y no se vio hasta la suite del
    // intento 3 (aether.layout-checked-edges, Subprocess aborted).
    if (scale_quarters == 4)
        return aether_css_length_resolve(l, reference, font_size, root_font_size, vp_w, vp_h);
    return aether_css_length_resolve_scaled(l, reference, font_size, root_font_size, vp_w, vp_h, scale_quarters);
}

float resolve(const aether_layout_engine_s* e,
              aether_css_length value, float reference,
              const BoxStyleSnapshot& style) {
    // P0-04b: a percentage-bearing math length (marker in the flat field) resolves its sidecar tree against the
    // reference. Any failure (lost sidecar, non-finite basis or result, |x| > FLT_MAX) yields NaN, which every
    // site already treats as auto / none / 0: a style value never fails the layout call.
    if (const auto slot = aether::css::math_marker_slot(value); slot != aether::css::math_slot::none) {
        const auto& owner = style.measures_owner();
        if (!owner) return NAN;
        const aether::style::MeasuresReadView measures(*owner);
        const auto tree = measures.contextual_tree(std::string(aether::css::math_slot_name(slot)));
        double used = 0.;
        if (!tree || !aether::css::resolve_contextual_math(tree, reference, used) || !std::isfinite(used) ||
            std::abs(used) > std::numeric_limits<float>::max()) return NAN;
        return static_cast<float>(used);
    }
    // Ciclo 16 (M8, Rev 4): los inputs ya son físicos (plano :2125/:991,
    // measures M1); resolver con la escala del motor los duplicaría
    // (Defecto 2: 100px -> 200 plano -> 400 layout). quarters=4 es
    // identidad para PX; % y LINEAR usan bases físicas sin tocar.
    const float used = resolve_length(value, reference, style.font_size,
                          e ? e->root_font_size : 16.f,
                          e ? e->viewport_width : 0.f,
                          e ? e->viewport_height : 0.f,
                          4);
    if (value.unit != AETHER_CSS_UNIT_AUTO && !std::isfinite(used))
        throw std::overflow_error("Non-finite used CSS length");
    return used;
}

// Keep all four validations ahead of normalization and border-style suppression.
static aether_thicknessf resolve_checked_edges(const aether_layout_engine_s* e,
                                               aether_css_edges edges, float reference,
                                               const BoxStyleSnapshot& style) {
    const float left = resolve(e, edges.left, reference, style);
    const float top = resolve(e, edges.top, reference, style);
    const float right = resolve(e, edges.right, reference, style);
    const float bottom = resolve(e, edges.bottom, reference, style);
    return {left, top, right, bottom};
}

static aether_thicknessf normalize_checked_edges(aether_thicknessf edges, bool allow_negative) {
    const auto normalize = [allow_negative](float value) {
        // resolve permits non-finite values only for AUTO, whose used edge is zero.
        if (!std::isfinite(value)) return 0.f;
        return allow_negative ? value : std::max(0.f, value);
    };
    return {normalize(edges.left), normalize(edges.top),
            normalize(edges.right), normalize(edges.bottom)};
}

aether_thicknessf resolve_padding_edges(const aether_layout_engine_s* e,
                                        aether_css_edges edges, float reference,
                                        const BoxStyleSnapshot& style,
                                        padding_resolution_phase_e phase) {
    // Ciclo 16 (n1 B4): el bypass contextual resuelve con resolve_contextual_math
    // sin dpi_scale: los literales px de un calc() quedarían en CSS a escala 2
    // (solo em/rem/vw/vh escalan por bases físicas). Hoy inalcanzable en ambas
    // rutas (superficie: admission.cpp:571 exige pixels(value,0,128); B0:
    // b0_declaration_supported :705-707 exige number(0,8192,true,false)); si un
    // ciclo posterior admite calc() en padding, este bypass infra-escalará en
    // silencio y deberá escalar el componente px aquí.
    const auto& owner = style.measures_owner();
    const auto side = [&](const char* property, aether_css_length scalar) {
        if (owner) {
            const aether::style::MeasuresReadView measures(*owner);
            if (const auto tree = measures.contextual_tree(property)) {
                const bool percent = aether::css::math_has_percentage(tree);
                if (phase == padding_resolution_phase_e::indefinite && percent)
                    throw std::invalid_argument("Indefinite contextual padding requires a layout phase");
                const double basis = phase == padding_resolution_phase_e::intrinsic_cyclic ? 0. : reference;
                double value = 0.;
                if (!aether::css::resolve_contextual_math(tree, basis, value) ||
                    !std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max())
                    throw std::overflow_error("Invalid contextual used padding");
                return std::max(0.f, static_cast<float>(value));
            }
        }
        if (phase == padding_resolution_phase_e::indefinite &&
            (scalar.unit == AETHER_CSS_UNIT_PERCENT ||
             (scalar.unit == AETHER_CSS_UNIT_LINEAR && scalar.linear_percent != 0)))
            throw std::invalid_argument("Indefinite padding requires a layout phase");
        return std::max(0.f, resolve(e, scalar,
            phase == padding_resolution_phase_e::intrinsic_cyclic ? 0.f : reference, style));
    };
    // Resolve all four before returning: failure cannot publish partial edges.
    return {side("padding-left", edges.left), side("padding-top", edges.top),
            side("padding-right", edges.right), side("padding-bottom", edges.bottom)};
}

aether_thicknessf resolve_margin_edges(const aether_layout_engine_s* e,
                                       aether_css_edges edges, float reference,
                                       const BoxStyleSnapshot& style) {
    return normalize_checked_edges(resolve_checked_edges(e, edges, reference, style), true);
}

aether_thicknessf resolve_border_edges(const aether_layout_engine_s* e,
                                       const BoxStyleSnapshot& style,
                                       float reference) {
    auto edges = normalize_checked_edges(resolve_checked_edges(e, style.border_width, reference, style), false);
    if (!aether_border_style_occupies_space(style.border_styles.left)) edges.left = 0;
    if (!aether_border_style_occupies_space(style.border_styles.top)) edges.top = 0;
    if (!aether_border_style_occupies_space(style.border_styles.right)) edges.right = 0;
    if (!aether_border_style_occupies_space(style.border_styles.bottom)) edges.bottom = 0;
    return edges;
}

BoxStyleSnapshot get_style_raw(const StyleLookup* styles, aether_node_s* el) {
    auto owner = el ? styles->lookup_node_owner(el) : aether::style::FrozenStyleRef{};
    return BoxStyleSnapshot(owner ? std::move(owner) : styles->default_owner(),
        styles->lookup_measures_owner(el));
}

// LAY-01: display:contents outside the bounded flex profile (contents_in_profile) is demoted to display:block here, at
// the single style lookup, so every layout path (block children, inline classification, flex items) sees a box that
// keeps its children. Inside the profile the value stays and collect_flex_items expands the wrapper.
BoxStyleSnapshot get_style(const StyleLookup* styles, aether_node_s* el) {
    auto style = get_style_raw(styles, el);
    if (style.display == AETHER_DISPLAY_CONTENTS && el && !contents_in_profile(styles, el))
        style.display = AETHER_DISPLAY_BLOCK;
    return style;
}

bool is_out_of_flow(const BoxStyleSnapshot& style) {
    return style.position == AETHER_POSITION_ABSOLUTE ||
           style.position == AETHER_POSITION_FIXED;
}

// P0-05: inline-level boxes that take part in a line as one atomic unit, and the block-level counterparts.
static bool is_atomic_inline_style(const BoxStyleSnapshot& style) {
    return style.display == AETHER_DISPLAY_INLINE_BLOCK || style.inline_flex;
}
static bool is_block_level_style(const BoxStyleSnapshot& style) {
    return style.display == AETHER_DISPLAY_BLOCK || (style.display == AETHER_DISPLAY_FLEX && !style.inline_flex) ||
           style.display == AETHER_DISPLAY_TABLE;
}

static void offset_rect(aether_rectf& r, float dx, float dy) {
    r.x += dx;
    r.y += dy;
}

static void offset_box_descendants(aether_layout_box_s* box, float dx, float dy,
                                   bool local_fixed_container, uint64_t operation,
                                   bool root_shift = false, bool positioned_ancestor = false, bool filter_fixed = false) {
    auto* sink = box->owner ? box->owner->b2_translation_sink : nullptr;
    if (sink && box->owner->records_boxes) {
        sink->visit(box->owner);
        if (box->kind == LAYOUT_BOX_TEXT && box->element &&
            box->element->tag_name != "input" && box->element->tag_name != "button") {
            aether::rendering::html_ltr::B2Translation event{sink,box->owner,operation,
                box->native_text.run.get(),box->element,box->style.style_owner().get(),
                box->content_box,box->native_text.baseline,dx,dy};
#ifdef AETHER_HTML_LTR_TESTING
            const bool deliver = !aether::rendering::html_ltr::testing::translation_event ||
                aether::rendering::html_ltr::testing::translation_event(sink,event);
            if (deliver)
#endif
            sink->translate(event);
#ifdef AETHER_HTML_LTR_TESTING
            if (aether::rendering::html_ltr::testing::translation_applied)
                aether::rendering::html_ltr::testing::translation_applied(sink,event);
#endif
        }
    }
    offset_rect(box->margin_box, dx, dy);
    offset_rect(box->border_box, dx, dy);
    offset_rect(box->padding_box, dx, dy);
    offset_rect(box->content_box, dx, dy);
    box->inline_line_top += dy;   // NaN stays NaN
    const auto* result = box->owner;
    const bool prepared = result && result->effective_context_enabled;
    local_fixed_container = local_fixed_container ||
        (prepared && box->kind == LAYOUT_BOX_ELEMENT &&
         result->effective_fixed_container_nodes.count(box->element) != 0);
    const bool child_positioned_ancestor = positioned_ancestor ||
        (box->kind == LAYOUT_BOX_ELEMENT && box->style.position != AETHER_POSITION_STATIC);
    for (auto* child : box->children) {
        float child_dx = dx, child_dy = dy;
        if (root_shift && child->kind == LAYOUT_BOX_ELEMENT) {
            // Viewport-contained out-of-flow boxes with a vertical inset do not follow the root placement.
            const bool viewport_fixed = child->style.position == AETHER_POSITION_FIXED && !local_fixed_container;
            const bool viewport_absolute = child->style.position == AETHER_POSITION_ABSOLUTE && !child_positioned_ancestor;
            if ((viewport_fixed || viewport_absolute) &&
                (child->style.inset.top.unit != AETHER_CSS_UNIT_AUTO || child->style.inset.bottom.unit != AETHER_CSS_UNIT_AUTO))
                child_dy = 0.f;
        }
        if ((prepared || filter_fixed || box->style.display == AETHER_DISPLAY_FLEX) &&
            !local_fixed_container && child->kind == LAYOUT_BOX_ELEMENT &&
            child->style.position == AETHER_POSITION_FIXED) {
            if (child->style.inset.left.unit != AETHER_CSS_UNIT_AUTO ||
                child->style.inset.right.unit != AETHER_CSS_UNIT_AUTO) child_dx = 0.f;
            if (child->style.inset.top.unit != AETHER_CSS_UNIT_AUTO ||
                child->style.inset.bottom.unit != AETHER_CSS_UNIT_AUTO) child_dy = 0.f;
        }
        if (child_dx != 0.f || child_dy != 0.f)
            offset_box_descendants(child, child_dx, child_dy, local_fixed_container, operation, root_shift,
                                   child_positioned_ancestor, filter_fixed);
    }
}

void offset_box_filter_fixed(aether_layout_box_s* box, float dx, float dy) {
    if (dx == 0.f && dy == 0.f) return;
    auto* sink = box->owner && box->owner->records_boxes ? box->owner->b2_translation_sink : nullptr;
    const uint64_t operation = sink ? sink->operation(box->owner) : 0;
    offset_box_descendants(box, dx, dy, false, operation, false, false, true);
}

void offset_box(aether_layout_box_s* box, float dx, float dy) {
    if (dx == 0.f && dy == 0.f) return;
    auto* sink = box->owner && box->owner->records_boxes ? box->owner->b2_translation_sink : nullptr;
    const uint64_t operation = sink ? sink->operation(box->owner) : 0;
    offset_box_descendants(box, dx, dy, false, operation);
}

void offset_root_box(aether_layout_box_s* box, float dy) {
    if (dy == 0.f) return;
    auto* sink = box->owner && box->owner->records_boxes ? box->owner->b2_translation_sink : nullptr;
    const uint64_t operation = sink ? sink->operation(box->owner) : 0;
    offset_box_descendants(box, 0.f, dy, false, operation, true, false);
}

aether_rectf normal_flow_border_box(const aether_layout_box_s* box) {
    auto rect = box->border_box;
    offset_rect(rect, -box->own_relative_dx, -box->own_relative_dy);
    return rect;
}

aether_rectf normal_flow_margin_box(const aether_layout_box_s* box) {
    auto rect = box->margin_box;
    offset_rect(rect, -box->own_relative_dx, -box->own_relative_dy);
    return rect;
}

static void apply_relative_visual_offset(aether_layout_box_s* box, float dx, float dy) {
    offset_rect(box->margin_box, dx, dy);
    offset_rect(box->border_box, dx, dy);
    offset_rect(box->padding_box, dx, dy);
    offset_rect(box->content_box, dx, dy);
    box->inline_line_top += dy;
    for (auto* child : box->children) {
        float child_dx = dx, child_dy = dy;
        if (child->style.position == AETHER_POSITION_FIXED) {
            // Only direct flex static axes follow the parent's visual movement.
            // Explicit viewport insets and unrelated non-flex fixed anchors stay put.
            if (box->style.display != AETHER_DISPLAY_FLEX) continue;
            if (child->style.inset.left.unit != AETHER_CSS_UNIT_AUTO ||
                child->style.inset.right.unit != AETHER_CSS_UNIT_AUTO) child_dx = 0.f;
            if (child->style.inset.top.unit != AETHER_CSS_UNIT_AUTO ||
                child->style.inset.bottom.unit != AETHER_CSS_UNIT_AUTO) child_dy = 0.f;
        }
        if (child_dx != 0.f || child_dy != 0.f)
            apply_relative_visual_offset(child, child_dx, child_dy);
    }
}

bool is_auto_margin(aether_css_length value) {
    return value.unit == AETHER_CSS_UNIT_AUTO;
}

/* ── apply line alignment ─────────────────────────────────────────── */

struct line_range {
    int start;
    int end;
    float width;
    bool ends_with_forced_break;
    float top = 0.f;     // P0-07: line top and shared ascent, for the ellipsis box
    float ascent = 0.f;
};

static bool is_whitespace_fragment(const aether_layout_box_s* box) {
    return box && box->kind == LAYOUT_BOX_TEXT && box->text == " ";
}

struct line_content_bounds_s {
    int first = 0;
    int last = -1;
};

static line_content_bounds_s find_line_content_bounds(const aether_layout_box_s* parent,
                                                       const line_range& line) {
    line_content_bounds_s bounds{line.start, line.end - 1};
    while (bounds.first < line.end && is_whitespace_fragment(parent->children[bounds.first])) {
        ++bounds.first;
    }
    while (bounds.last >= bounds.first && is_whitespace_fragment(parent->children[bounds.last])) {
        --bounds.last;
    }
    return bounds;
}

static int count_distributable_spaces(const aether_layout_box_s* parent, const line_range& line) {
    const auto bounds = find_line_content_bounds(parent, line);
    int count = 0;
    for (int index = bounds.first; index <= bounds.last; ++index) {
        count += is_whitespace_fragment(parent->children[index]) ? 1 : 0;
    }
    return count;
}

static void expand_box_width(aether_layout_box_s* box, float extra_width) {
    // Legacy justification never receives hanging-line fragments. Do not retain
    // a stale shape if this generic mutator is reused for such a box later.
    box->scroll_proxy.valid = false;
    box->margin_box.width += extra_width;
    box->border_box.width += extra_width;
    box->padding_box.width += extra_width;
    box->content_box.width += extra_width;
}

static void justify_line(aether_layout_box_s* parent, const line_range& line,
                         float available_width) {
    const auto bounds = find_line_content_bounds(parent, line);
    const int gap_count = count_distributable_spaces(parent, line);
    const float extra_per_gap =
        aether_text_justify_extra_per_gap(available_width, line.width, gap_count);
    if (extra_per_gap <= 0.f) return;

    float accumulated_offset = 0.f;
    for (int index = line.start; index < line.end; ++index) {
        auto* child = parent->children[index];
        if (accumulated_offset > 0.f) offset_box(child, accumulated_offset, 0.f);
        if (index >= bounds.first && index <= bounds.last && is_whitespace_fragment(child)) {
            expand_box_width(child, extra_per_gap);
            accumulated_offset += extra_per_gap;
        }
    }
}

static void apply_line_alignment(aether_layout_box_s* parent,
                                 const std::vector<line_range>& lines,
                                 float available_width,
                                 int32_t align) {
    for (size_t line_index = 0; line_index < lines.size(); ++line_index) {
        const auto& line = lines[line_index];
        const bool is_last_line = line_index + 1 == lines.size();
        const int gap_count = count_distributable_spaces(parent, line);
        if (aether_text_line_should_justify(align, is_last_line,
                                             line.ends_with_forced_break, gap_count,
                                             available_width, line.width)) {
            justify_line(parent, line, available_width);
            continue;
        }

        const bool align_to_end = align == AETHER_TEXT_ALIGN_END ||
                                  align == AETHER_TEXT_ALIGN_RIGHT;
        const bool align_to_center = align == AETHER_TEXT_ALIGN_CENTER;
        if (!align_to_end && !align_to_center) continue;
        // CSS Text 3 4.1.3: collapsible spaces at the end of a line (typically the source whitespace after the last
        // atomic inline box, kept under the baseline model) are removed and take no part in alignment.
        float aligned_width = line.width;
        const auto content = find_line_content_bounds(parent, line);
        for (int i = line.end - 1; i > content.last; --i) {
            const auto* trailing = parent->children[i];
            if (trailing->style.white_space != AETHER_WHITE_SPACE_PRE && trailing->style.white_space != AETHER_WHITE_SPACE_PRE_WRAP)
                aligned_width -= trailing->margin_box.width;
        }
        float offset = align_to_center
            ? (available_width - aligned_width) / 2.f
            : available_width - aligned_width;
        if (offset <= 0) continue;
        for (int i = line.start; i < line.end; i++) {
            offset_box(parent->children[i], offset, 0);
        }
    }
}

/* ══════════════════════════════════════════════════════════════════════
   LayoutEngine — core layout methods
   ══════════════════════════════════════════════════════════════════════ */

static float layout_atomic_control(
    const aether_layout_engine_s* engine,
    aether_node_s* element,
    const BoxStyleSnapshot& style,
    float content_width,
    float explicit_height, bool has_explicit_height,
    aether_thicknessf padding,
    aether_thicknessf border);

// One stack-local context per collected native inline sequence. It never escapes
// collection, so measurement callbacks cannot alter another sequence's state.
struct inline_capitalization_context_s {
    bool starts_word = true;
};

static void collect_text_items(aether_node_s* owner,
    const BoxStyleSnapshot& style, const std::string& text,
    std::pmr::vector<inline_item_s>& output, inline_capitalization_context_s& context, aether_node_s* source = nullptr);

static void collect_inline_element(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* element,
    const BoxStyleSnapshot& style,
    std::pmr::vector<inline_item_s>& output, inline_capitalization_context_s& context,
    aether_node_s* enclosing_element = nullptr, const BoxStyleSnapshot* enclosing_style = nullptr);

enum class inline_node_role_e { ignored, inline_content, block_content };

static inline_node_role_e append_inline_node(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* parent,
    const BoxStyleSnapshot& parent_style,
    aether_node_s* node,
    std::pmr::vector<inline_item_s>& output, inline_capitalization_context_s& context);

static initial_canvas_dimensions canvas_size(const aether_layout_engine_s* engine,
    const aether_node_s* node,const BoxStyleSnapshot& style,aether_thicknessf padding,
    aether_thicknessf border,float reference) {
    return initial_canvas_content_size(*initial_canvas_for(engine,node),
        resolve(engine,style.width,reference,style), resolve(engine,style.height,reference,style),
        style.box_sizing==AETHER_BOX_SIZING_BORDER_BOX,
        aether_thicknessf_horizontal(padding)+aether_thicknessf_horizontal(border),
        aether_thicknessf_vertical(padding)+aether_thicknessf_vertical(border));
}

static intrinsic_widths_s measure_intrinsic_flex_widths(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* element,
    const BoxStyleSnapshot& style,
    aether_thicknessf padding, aether_thicknessf border,
    float maximum,
    aether_layout_result_s* result,
    intrinsic_width_request_s request);

static intrinsic_widths_s measure_inline_items_intrinsic_widths(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    const std::pmr::vector<inline_item_s>& items,
    const BoxStyleSnapshot& parent_style, float maximum,
    aether_layout_result_s* result,
    intrinsic_width_request_s request);

static float measure_inline_items_height(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    const std::pmr::vector<inline_item_s>& items,
    float available_width,
    const BoxStyleSnapshot& parent_style,
    aether_layout_result_s* result, aether_node_s* owner);

/* ── Register ──────────────────────────────────────────────────────── */

void register_box(aether_layout_result_s* result, aether_layout_box_s* box) {
    if (!result->records_boxes) return;
    auto existing = result->primary_boxes.find(box->element);
    if (existing != result->primary_boxes.end()) {
        auto previous = std::find(result->paint_order.begin(), result->paint_order.end(), existing->second);
        if (previous != result->paint_order.end()) result->paint_order.erase(previous);
        existing->second = box;
    } else {
        result->primary_boxes.emplace(box->element, box);
    }
    result->paint_order.push_back(box);
}

/* ── LayoutElement ─────────────────────────────────────────────────── */

bool length_depends_on_percentage(aether_css_length value) {
    return value.unit == AETHER_CSS_UNIT_PERCENT ||
        (value.unit == AETHER_CSS_UNIT_LINEAR && value.linear_percent != 0.f);
}

// An unresolved percent acts as auto before opposing-inset precedence. A finite
// zero reference also keeps percentage-free LINEAR values free of NaN * 0.
static float resolve_semantic_height(const aether_layout_engine_s* engine,
                                     aether_css_length value,
                                     percentage_height_s height,
                                     const BoxStyleSnapshot& style, aether_node_s* element = nullptr, const char* property = nullptr) {
    const auto measures = layout_measures(engine ? engine->measure_styles : nullptr, element);
    const bool percentage = layout_measure_has_percentage(measures, property ? property : "", value);
    if (percentage && !height) return NAN;
    return resolve(engine, value, height.value_or(0.f), style);
}

float clamp_border_height(const aether_layout_engine_s* engine,
                                 const BoxStyleSnapshot& style,
                                 float height, float reference, float decorations,
                                 bool semantic_reference, aether_node_s* element) {
    const auto constraint = [&](aether_css_length value, const char* property) {
        if (semantic_reference && length_depends_on_percentage(value) && !std::isfinite(reference))
            return NAN;
        return resolve_semantic_height(engine, value, std::isfinite(reference) ? percentage_height_s(reference) : std::nullopt, style, element, property);
    };
    const float maximum = constraint(style.max_height, "max-height");
    if (std::isfinite(maximum)) height = std::min(height,
        maximum + (style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX ? decorations : 0.f));
    const float minimum = constraint(style.min_height, "min-height");
    if (std::isfinite(minimum)) height = std::max(height,
        minimum + (style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX ? decorations : 0.f));
    return std::max(decorations, height);
}

static bool flow_box_takes_part_in_parent_collapse(const aether_layout_box_s* box);

static aether_layout_box_s* layout_element_pass(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* element,
    aether_rectf containing_block,
    percentage_height_s containing_height,
    float normal_flow_y,
    bool force_available_width,
    float forced_border_width, bool has_forced_border_width,
    float forced_border_height, forced_height_kind_e forced_height_kind,
    bool is_independent_layout_item,
    aether_layout_result_s* result,
    const int32_t* viewport_overflow_override,
    element_completion_s* deferred_completion,
    const intrinsic_measurement_s* intrinsic_measurement,
    float intrinsic_available_width,
    const scrollbar_reserve_s& sb)
{
    auto style = get_style(styles, element);
    // SCROLL-GUTTER: classic mode computes bars from the USED overflow (Chrome: overflow-y:auto alone makes x auto).
    if (engine->scrollbar_classic && !viewport_overflow_override) layout_normalize_used_overflow(style);
    // LAY-01: display:contents outside the bounded flex profile generates a block box instead of failing the layout.
    if (style.display == AETHER_DISPLAY_CONTENTS) style.display = AETHER_DISPLAY_BLOCK;
    const bool intrinsic_width = intrinsic_measurement &&
        intrinsic_measurement->ignores(element, intrinsic_axis_e::width);
    const bool intrinsic_height = intrinsic_measurement &&
        intrinsic_measurement->ignores(element, intrinsic_axis_e::height);
    auto* box = result->create_box();
    box->kind = LAYOUT_BOX_ELEMENT;
    box->element = element;
    box->style = style;
    box->presentation_owner = element ? element->anonymous_flex_owner : nullptr;
    register_box(result, box);

    if (style.display == AETHER_DISPLAY_NONE) {
        return box;
    }

    auto margin     = resolve_margin_edges(engine, style.margin, containing_block.width, style);
    auto padding    = resolve_padding_edges(engine, style.padding, containing_block.width, style);
    auto border     = resolve_border_edges(engine, style, containing_block.width);
    // TABLES T1b: a collapsed table and its cells use the HALF collapsed widths and never paint their own border; the table's
    // padding does not apply in the collapsed model (Blink table_borders / ComputePadding for a collapsed table).
    if (style.display == AETHER_DISPLAY_TABLE) table_prepare_collapsed_borders(engine, styles, element, result);
    if (table_collapsed_border_override(result, element, border)) {
        box->border_painted_by_table = true;
        if (style.display == AETHER_DISPLAY_TABLE) padding = {};
    }
    // SCROLL-GUTTER: the reserved bars sit between the border and the padding. They are carved OUT of a definite size
    // (width/height include them: Blink length_utils.cc:40-110 sizes with border+padding only), they raise the floor of
    // the border box and grow an auto height. `sz_pad` == padding when nothing is reserved (bit-identical).
    const aether_thicknessf sz_pad{padding.left + sb.inset.left, padding.top + sb.inset.top,
        padding.right + sb.inset.right, padding.bottom + sb.inset.bottom};
    const float sb_vertical = sb.inset.top + sb.inset.bottom;
    box->used_border = border;
    box->is_initial_canvas = initial_canvas_for(engine,element)!=nullptr;
    initial_canvas_dimensions canvas{};
    if(box->is_initial_canvas) canvas=canvas_size(engine,element,style,padding,border,containing_block.width);
    box->collapsed_margin_before = margin.top;
    box->collapsed_margin_after = margin.bottom;
    box->margin_before_set = margin_set_s(margin.top);
    box->margin_after_set = margin_set_s(margin.bottom);

    const auto width_measures = layout_measures(styles, element);
    const auto is_keyword = [&](const char* property) {
        return width_measures && width_measures->intrinsic_keyword(property) != aether::css::intrinsic_size_keyword::none;
    };
    const auto used_width = [&](const char* property, aether_css_length value) {
        return is_keyword(property) ? measure_keyword_border_width(engine, styles, element, style, property,
            containing_block.width, std::isfinite(containing_block.width), result,
            intrinsic_keyword_phase_e::used, intrinsic_available_width) : resolve(engine, value, containing_block.width, style);
    };
    float available_border_width = std::max(0.f, containing_block.width - aether_thicknessf_horizontal(margin));
    float specified_width = intrinsic_width ? NAN
        : used_width("width", style.width);
    float border_width = specified_width;

    // TABLES T2: a table's used inline size is the normal block width resolution with GRIDMIN as the floor and, for width:auto,
    // shrink-to-fit between GRIDMIN and GRIDMAX (Blink table_layout_algorithm.cc:254 ComputeAssignableTableInlineSize,
    // length_utils.cc:623 ComputeUsedInlineSizeForTableFragment + :799 "Tables can't shrink below their min-intrinsic size").
    // A forced inline size (flex / grid items) is not floored: the columns then distribute inside it (space.IsFixedInlineSize()).
    const bool table_used_width = style.display == AETHER_DISPLAY_TABLE && !has_forced_border_width && !box->is_initial_canvas;
    intrinsic_widths_s table_grid{};
    if (table_used_width)
        table_grid = measure_table_grid(engine, styles, element, containing_block.width,
                                        aether_thicknessf_horizontal(border) + aether_thicknessf_horizontal(sz_pad), true, result);

    if (box->is_initial_canvas && !is_keyword("width")) {
        border_width = canvas.width + aether_thicknessf_horizontal(padding) + aether_thicknessf_horizontal(border);
    } else if (has_forced_border_width) {
        border_width = forced_border_width;
    } else if (!std::isfinite(border_width) && table_used_width) {
        border_width = std::min(std::max(table_grid.min_content, available_border_width), table_grid.max_content);
    } else if (!std::isfinite(border_width)) {
        // UA-CB: a block-level checkbox/radio keeps its intrinsic width (m3: display:block stays 13, like any replaced element).
        border_width = (force_available_width && aether_form_control_checkable_kind(element) == AETHER_CHECKABLE_NONE)
            ? available_border_width
            : measure_intrinsic_width(engine, styles, element, style, padding, border,
                                      containing_block.width, result);
    } else if (style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX && !is_keyword("width")) {
        border_width += aether_thicknessf_horizontal(padding) + aether_thicknessf_horizontal(border);
    }

    float max_width = intrinsic_width ? NAN
        : used_width("max-width", style.max_width);
    if (std::isfinite(max_width)) {
        float max_border = (style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX && !is_keyword("max-width"))
            ? max_width + aether_thicknessf_horizontal(padding) + aether_thicknessf_horizontal(border)
            : max_width;
        border_width = std::min(border_width, max_border);
    }

    float min_width = intrinsic_width ? NAN
        : used_width("min-width", style.min_width);
    if (std::isfinite(min_width)) {
        float min_border = (style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX && !is_keyword("min-width"))
            ? min_width + aether_thicknessf_horizontal(padding) + aether_thicknessf_horizontal(border)
            : min_width;
        border_width = std::max(border_width, min_border);
    }
    if (table_used_width) border_width = std::max(border_width, table_grid.min_content);   // the min-content floor

    // A definite CSS width is not limited by the containing block.  It may
    // legitimately overflow in either normal flow or out-of-flow positioning;
    // only auto/forced widths above are resolved from the available space.
    // Keep the decoration floor so a content-box cannot become smaller than its
    // own padding and border.
    border_width = std::max(aether_thicknessf_horizontal(border) + aether_thicknessf_horizontal(sz_pad),
                            border_width);

    // Independent items (flex items, positioned boxes and atomic inline boxes)
    // resolve their margins in their owning layout algorithm rather than here.
    if (!is_independent_layout_item) {
        const auto resolved = aether_resolve_auto_margin_pair(
            containing_block.width, border_width, margin.left, margin.right,
            is_auto_margin(style.margin.left), is_auto_margin(style.margin.right));
        margin.left = resolved.before;
        margin.right = resolved.after;
    }

    float border_x = containing_block.x + margin.left;
    float border_y = normal_flow_y + margin.top;
    float content_x = border_x + border.left + sb.inset.left + padding.left;
    float content_y = border_y + border.top + sb.inset.top + padding.top;
    float content_width = std::max(0.f, border_width - aether_thicknessf_horizontal(border) - aether_thicknessf_horizontal(sz_pad));

    float explicit_height;
    bool has_explicit_height;
    if (forced_height_kind != forced_height_kind_e::none) {
        explicit_height = explicit_height_from_forced_border(style, forced_border_height,
            aether_thicknessf_vertical(padding), aether_thicknessf_vertical(border));
        has_explicit_height = true;
    } else {
        explicit_height = intrinsic_height ? NAN
            : resolve_semantic_height(engine, style.height, containing_height, style, element, "height");
        has_explicit_height = std::isfinite(explicit_height);
    }

    bool intrinsic_control = is_opaque_single_line_control(element);
    box->is_atomic_control = intrinsic_control;
    if (intrinsic_control) {
        if (engine->html_ltr_bridge()) {
            auto presentation = engine->html_ltr_bridge()->control(element, style);
            if (!presentation || presentation->profile != 2)
                throw std::invalid_argument("native control presentation missing");
            box->atomic_control.presentation = presentation;
            box->control_display_text = presentation->text;
            box->control_shows_placeholder = presentation->shows_placeholder;
            // Intrinsic probes must not mint final occurrences. The final box
            // retains its own run, never a metrics-only probe's product.
            if (!intrinsic_measurement && !presentation->text.empty()) {
                HTML_LTR_STAGE(control_transport);
                const auto measured = engine_measure_text_transport(engine,
                    presentation->text.c_str(), &style, 0.f, element);
                if (!measured.run) throw std::invalid_argument("native atomic run missing");
                box->atomic_control.text = {measured.run, measured.metrics.baseline};
                box->atomic_control.occurrence = engine->html_ltr_bridge()->occurrence(measured.run.get());
                if (!box->atomic_control.occurrence)
                    throw std::invalid_argument("native atomic occurrence missing");
            }
        } else {
            if (const auto kind = aether_form_control_checkable_kind(element); kind != AETHER_CHECKABLE_NONE) {
                box->checkable_kind = static_cast<uint8_t>(kind);
                box->checkable_checked = aether_form_control_checkable_checked(element);
                box->checkable_disabled = aether_form_control_checkable_disabled(element);
                box->checkable_native = !style.appearance_none();
                box->checkable_scale = checkable_device_scale(engine, element);
            }
            box->control_display_text = aether_opaque_control_display_text(element, style);
            const auto value = element->attributes.find("value");
            box->control_shows_placeholder = value == element->attributes.end() || value->second.empty();
        }
    }

    float definite_content_height;
    if (has_explicit_height) {
        // The scrollbar is carved out of the content area (CSS2.1 11.1.1; Blink sizes with border+padding only and
        // lays children out in BorderScrollbarPadding): a definite height/width includes the bars.
        definite_content_height = (style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX)
            ? std::max(0.f, explicit_height - sb_vertical)
            : std::max(0.f, explicit_height - aether_thicknessf_vertical(padding) - aether_thicknessf_vertical(border) - sb_vertical);
    } else {
        definite_content_height = NAN;
    }

    float child_containing_height = std::isfinite(definite_content_height)
        ? definite_content_height : containing_block.height;

    // Certify only the initial, content-independent height, before children.
    // A final numeric auto size or a min-height on auto is not such a proof.
    const float height_decorations = aether_thicknessf_vertical(padding) + aether_thicknessf_vertical(border);
    percentage_height_s child_percentage_height;
    float semantic_border_height = NAN;
    if (forced_height_kind == forced_height_kind_e::definite) {
        semantic_border_height = forced_border_height;
    } else if (forced_height_kind == forced_height_kind_e::none && !intrinsic_height) {
        const float specified = resolve_semantic_height(engine, style.height, containing_height, style, element, "height");
        if (std::isfinite(specified)) semantic_border_height = specified +
            (style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX ? height_decorations : 0.f);
    }
    if (std::isfinite(semantic_border_height)) {
        semantic_border_height = intrinsic_height ? std::max(height_decorations, semantic_border_height)
            : clamp_border_height(engine, style, semantic_border_height,
                containing_height.value_or(NAN), height_decorations, true, element);
        child_percentage_height = std::max(0.f, semantic_border_height - height_decorations - sb_vertical);
    }
    if (child_percentage_height) child_containing_height = *child_percentage_height;

    flex_placement_plan_s flex_placement;
    flow_margin_result_s flow_margins;
    float content_height;
    bool flow_centering = false; // BTN-CENTER: <button> flow content, centred once the final border height is known
    // P0-04: min-height / max-height as content-box sizes, for a grid container with an auto height.
    float grid_min_content_height = NAN, grid_max_content_height = NAN;
    if (style.grid && !has_explicit_height && !intrinsic_height) {
        const auto content_box_size = [&](float border_size) {
            return std::isfinite(border_size) ? std::max(0.f, style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX ? border_size : border_size - height_decorations) : NAN;
        };
        grid_min_content_height = content_box_size(resolve_semantic_height(engine, style.min_height, containing_height, style, element, "min-height"));
        grid_max_content_height = content_box_size(resolve_semantic_height(engine, style.max_height, containing_height, style, element, "max-height"));
    }
    if (box->is_initial_canvas) {
        content_height = canvas.height;
    } else if (intrinsic_control) {
        content_height = layout_atomic_control(engine, element, style,
                                               content_width,
                                               explicit_height, has_explicit_height,
                                               padding, border);
    } else if (style.display == AETHER_DISPLAY_FLEX) {
        content_height = layout_flex_children(engine, styles, box, element,
                                              {content_x, content_y, content_width, child_containing_height},
                                              child_percentage_height,
                                              style,
                                              std::isfinite(definite_content_height),
                                              containing_height, height_decorations, flex_placement,
                                              result, intrinsic_measurement);
    } else if (style.grid) {
        content_height = layout_grid_children(engine, styles, box, element,
                                              {content_x, content_y, content_width,
                                               std::isfinite(definite_content_height) ? definite_content_height : NAN},
                                              style, result, grid_min_content_height, grid_max_content_height);
    } else if (style.display == AETHER_DISPLAY_TABLE) {
        content_height = layout_table_children(engine, styles, box, element,
                                               {content_x, content_y, content_width, child_containing_height},
                                              child_percentage_height,
                                               result);
    } else {
        content_height = layout_flow_children(engine, styles, box, element,
                                              {content_x, content_y, content_width, child_containing_height},
                                              child_percentage_height,
                                              style, result, &flow_margins);
        // Chromium centers in-flow content inside form controls that carry it (buttons): AlignBlockContent
        // (block_layout_algorithm_utils.cc:183) moves the children by half the free space between the FINAL border-box
        // block size (explicit height, min/max-height, flex/grid stretch) and the content extent. The final height is
        // only known below, so the shift is applied after clamp_border_height (BTN-CENTER).
        flow_centering = aether_form_control_content_model(element) == AETHER_FORM_CONTROL_FLOW_CONTENT;
    }

    // Parent/child collapsing is represented as an outward margin on this box and a
    // consumed margin inside its content extent. The children are moved so the margin set that adjoins the
    // content edge sits outside the box; the enclosing block will subsequently position this box using the
    // collapsed value. A grid container's items never collapse their margins through it (P0-04); its own margins
    // still collapse with siblings/parent because the box itself is block-level.
    // G5: the margin sets come from the flow loop (leading/trailing margin-through blocks included), the extent is
    // signed (negative margins), and every child/anchor moves by the same lead.
    bool box_margins_collapse_through = false;
    if (!intrinsic_control && !box->is_initial_canvas && style.display == AETHER_DISPLAY_BLOCK && !style.grid &&
        flow_margins.valid) {
        // Flex items, positioned boxes and inline-block/atomic layout items
        // establish a BFC just as overflow containers do. This prevents child
        // margins from collapsing through an independently laid-out item.
        // G5b: the root element is the initial BFC (an html root never collapses with its children), and an overflow
        // that propagates to the viewport (viewport_overflow_override[2]) is not the root element's own, so a body
        // whose overflow went to the viewport stays an ordinary block (Chrome: body{overflow:hidden} still collapses).
        const bool overflow_propagated = viewport_overflow_override && viewport_overflow_override[2] != 0;
        const bool html_root = viewport_overflow_override && element && element->tag_name == "html";
        const bool has_bfc = is_independent_layout_item || html_root ||
                             (!overflow_propagated &&
                              (style.overflow_x != AETHER_OVERFLOW_VISIBLE || style.overflow_y != AETHER_OVERFLOW_VISIBLE));
        const float specified_min_height = resolve_semantic_height(engine, style.min_height, containing_height, style, element, "min-height");

        aether_margin_adjacency_facts start_facts{};
        start_facts.has_border_or_padding_before = aether_box_has_before_decoration(padding, border);
        start_facts.has_in_flow_content_before = flow_margins.lead_blocked;
        start_facts.establishes_block_formatting_context = has_bfc;
        aether_margin_adjacency_facts end_facts{};
        end_facts.has_border_or_padding_after = aether_box_has_after_decoration(padding, border);
        end_facts.has_in_flow_content_after = flow_margins.trail_blocked;
        end_facts.establishes_block_formatting_context = has_bfc;
        end_facts.has_definite_height = has_explicit_height;
        end_facts.has_positive_min_height = std::isfinite(specified_min_height) && specified_min_height > 0;

        aether_margin_adjacency_facts through_facts{};
        through_facts.has_border_or_padding_before = start_facts.has_border_or_padding_before;
        through_facts.has_border_or_padding_after = end_facts.has_border_or_padding_after;
        through_facts.establishes_block_formatting_context = has_bfc;
        through_facts.has_definite_height = has_explicit_height;
        through_facts.has_positive_min_height = end_facts.has_positive_min_height;

        if (flow_margins.through && !intrinsic_height && aether_empty_block_margins_adjoin(through_facts)) {
            // Margin-through block: its own margins collapse with the whole chain of its children's margins
            // (collapse is idempotent over repeated members, so before/after both carry the chain).
            box->margin_before_set.add(flow_margins.through_set);
            box->margin_after_set.add(flow_margins.through_set);
            box->collapsed_margin_before = box->margin_before_set.collapsed();
            box->collapsed_margin_after = box->margin_after_set.collapsed();
            content_height = 0.f;
            box_margins_collapse_through = true;
            // The chain's margins now belong to this box: its through children rest at the content edge.
            for (auto* child : box->children)
                if (child->margins_collapse_through) offset_box(child, 0, content_y - normal_flow_border_box(child).y);
        } else {
            float extent = flow_margins.extent;
            if (aether_parent_start_margin_adjoins_child(start_facts)) {
                box->margin_before_set.add(flow_margins.lead_set);
                box->collapsed_margin_before = box->margin_before_set.collapsed();
                if (flow_margins.lead != 0.f) {
                    const float dy = -flow_margins.lead;
                    // Margin-through blocks before the first separator sit at the content edge (their margins now
                    // belong to this box); everything else moves up by the lead.
                    bool leading = true;
                    for (auto* child : box->children) {
                        leading = leading && child->margins_collapse_through;
                        if (leading) offset_box(child, 0, content_y - normal_flow_border_box(child).y);
                        else offset_box(child, 0, dy);
                    }
                    for (size_t index = flow_margins.lead_anchor_count; index < box->block_static_anchors.size(); ++index)
                        box->block_static_anchors[index].block_offset += dy;
                    extent -= flow_margins.lead;
                }
            }
            if (aether_parent_end_margin_adjoins_child(end_facts)) {
                box->margin_after_set.add(flow_margins.trail_set);
                box->collapsed_margin_after = box->margin_after_set.collapsed();
                extent -= flow_margins.trail;
            }
            content_height = std::max(0.f, extent);
        }
    }

    // Cursor provenance has served its construction-only correction purpose.
    for (auto& anchor : box->block_static_anchors) anchor.cursor_owner = nullptr;

    // Resolve the final border height (content + explicit + min/max clamps) before laying
    // out positioned descendants: their containing block is the finished padding box, so a
    // min-height:100vh body anchors bottom-inset descendants to the viewport bottom like Chrome.
    float border_height = has_explicit_height
        ? border_height_from_explicit(style, explicit_height,
            aether_thicknessf_vertical(padding), aether_thicknessf_vertical(border))
        : content_height + aether_thicknessf_vertical(sz_pad) + aether_thicknessf_vertical(border); // auto height grows by the bars

    border_height = intrinsic_height ? std::max(height_decorations, border_height)
        : clamp_border_height(engine, style, border_height,
            containing_height.value_or(NAN), height_decorations, true, element);

    // BTN-CENTER: a <button>'s flow content floats in the middle of the FINAL border box. The extent is the signed
    // content extent after margin collapse plus padding/bars/border (the same sum as the auto height above, Blink's
    // unconstrained_intrinsic_block_size, block_layout_algorithm.cc:1374). Buttons use safe alignment: overflow
    // (negative free space) never moves the content up (Chrome 159: height:8px button with a 20px child, dy 0).
    if (flow_centering && !intrinsic_height && !box->is_initial_canvas && !box_margins_collapse_through) {
        const float decorated_extent = content_height + aether_thicknessf_vertical(sz_pad) + aether_thicknessf_vertical(border);
        const float dy = aether_control_flow_centering_offset(border_height, decorated_extent);
        if (dy != 0.f) {
            for (auto* child : box->children) offset_box(child, 0.f, dy);
            for (auto& anchor : box->block_static_anchors) anchor.block_offset += dy;
        }
    }

    box->margins_collapse_through = box_margins_collapse_through && border_height <= .001f;
    box->scroll_flow_height = content_height;
    box->scroll_base_height = viewport_overflow_override
        ? engine->viewport_height : definite_content_height;
    const int32_t overflow_x = viewport_overflow_override
        ? viewport_overflow_override[0] : style.overflow_x;
    const int32_t overflow_y = viewport_overflow_override
        ? viewport_overflow_override[1] : style.overflow_y;
    box->scroll_completion_flags = LAYOUT_SCROLL_VALID |
        (aether_overflow_is_scroll_container(overflow_x) ? LAYOUT_SCROLL_X : 0) |
        (aether_overflow_is_scroll_container(overflow_y) ? LAYOUT_SCROLL_Y : 0) |
        (viewport_overflow_override ? LAYOUT_SCROLL_VIEWPORT : 0);
    element_completion_s completion{box, margin, padding, border,
                                    containing_block, containing_height, std::move(flex_placement)};
    completion.scrollbar_inset = sb.inset;
    completion.scrollbar_bars = sb.bars;
    const aether_rectf natural_border{border_x, border_y, border_width, border_height};
    if (deferred_completion) {
        // Internal ancestor lookup can see meaningful natural geometry, but no
        // positioned/scroll/relative completion has run on this cell yet.
        box->border_box = natural_border;
        box->padding_box = aether_rectf_deflate(natural_border, border);
        box->content_box = aether_rectf_deflate(box->padding_box, padding);
        box->margin_box = {containing_block.x, border_y - box->collapsed_margin_before,
            border_width + aether_thicknessf_horizontal(margin),
            border_height + box->collapsed_margin_before + box->collapsed_margin_after};
        *deferred_completion = std::move(completion);
    } else {
        layout_complete_element(engine, styles, completion, natural_border, result);
    }
    return box;
}


// SCROLL-GUTTER: the public entry. Overlay model (default): exactly one pass, bit-identical to the pre-0.47 engine.
// Classic model: Blink's relayout loop (core/layout/block_node.cc:553-641). Bars start at the static reservation
// (overflow:scroll, scrollbar-gutter), a bar that an `auto` axis needs is added once and the box is laid out again; a
// bar is never removed and an axis whose bar appeared is frozen (AddScrollbarFreeze, length_utils.cc:1978-1991), which
// bounds the loop at v / h / v = 3 passes. Measure passes freeze both axes after the first addition (block_node.cc:606-608).
aether_layout_box_s* layout_element(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* element,
    aether_rectf containing_block,
    percentage_height_s containing_height,
    float normal_flow_y,
    bool force_available_width,
    float forced_border_width, bool has_forced_border_width,
    float forced_border_height, forced_height_kind_e forced_height_kind,
    bool is_independent_layout_item,
    aether_layout_result_s* result,
    const int32_t* viewport_overflow_override,
    element_completion_s* deferred_completion,
    const intrinsic_measurement_s* intrinsic_measurement,
    float intrinsic_available_width)
{
    const auto pass = [&](const scrollbar_reserve_s& reserve) {
        return layout_element_pass(engine, styles, element, containing_block, containing_height, normal_flow_y,
            force_available_width, forced_border_width, has_forced_border_width, forced_border_height,
            forced_height_kind, is_independent_layout_item, result, viewport_overflow_override, deferred_completion,
            intrinsic_measurement, intrinsic_available_width, reserve);
    };
    if (!engine->scrollbar_classic || viewport_overflow_override || deferred_completion || !element)
        return pass(scrollbar_reserve_s{});
    auto style = get_style(styles, element);
    layout_normalize_used_overflow(style);
    const auto plan = layout_scrollbar_plan(engine, style);
    if (!plan.possible) return pass(scrollbar_reserve_s{});
    auto reserve = plan.static_reserve;
    const bool measure_pass = intrinsic_measurement != nullptr;
    for (int attempt = 0;; ++attempt) {
        result->scrollbar_reserve_map[element] = reserve.inset;
        auto* box = pass(reserve);
        if (!box || !(box->scroll_completion_flags & LAYOUT_SCROLL_VALID)) return box;
        const bool need_v = plan.auto_y && plan.thick_v > 0.f && !(reserve.bars & 1) && layout_scrollbar_axis_overflows(*box, false);
        const bool need_h = plan.auto_x && plan.thick_h > 0.f && !(reserve.bars & 2) && layout_scrollbar_axis_overflows(*box, true);
        if ((!need_v && !need_h) || attempt >= 2 || (measure_pass && attempt >= 1)) return box;
        result->discard_box_tree(box);
        if (need_v) layout_scrollbar_add_bar(plan, reserve, true);
        if (need_h) layout_scrollbar_add_bar(plan, reserve, false);
    }
}

void layout_recompute_saved_scroll(aether_layout_box_s* box) {
    const auto flags = box->scroll_completion_flags;
    if (!(flags & LAYOUT_SCROLL_VALID)) return;
    const bool scrolls_x = (flags & LAYOUT_SCROLL_X) != 0;
    const bool scrolls_y = (flags & LAYOUT_SCROLL_Y) != 0;
    const auto& content = box->content_box;
    const float flow_height = box->scroll_flow_height;
    const float base_height = box->scroll_base_height;
    // Never change stored offsets or sample callbacks. Placement/relative
    // translations have already changed this live content origin when repairing.
    box->scroll.scrollable_overflow_x = 0.f;
    box->scroll.scrollable_overflow_y = 0.f;
    if (scrolls_x || (scrolls_y && std::isfinite(base_height))) {
        float right = content.x + content.width;
        float bottom = content.y + std::max(0.f, flow_height);
        accumulate_scrollable_descendant_extent(box, scrolls_x, scrolls_y, right, bottom);
        if (scrolls_x) {
            const float extent = std::max(content.width, right - content.x);
            box->scroll.scrollable_overflow_x = std::max(0.f, extent - content.width);
        }
        if (scrolls_y && std::isfinite(base_height)) {
            const float extent = std::max(flow_height, bottom - content.y);
            box->scroll.scrollable_overflow_y = std::max(0.f, extent - base_height);
        }
    }
}

void layout_complete_element(const aether_layout_engine_s* engine,
    const StyleLookup* styles, const element_completion_s& completion,
    aether_rectf final_border, aether_layout_result_s* result, bool table_allocation)
{
    auto* box = completion.box;
    const auto& style = box->style;
    const auto& containing_block = completion.containing_block;
    const auto containing_height = completion.containing_height;
    const auto final_padding = aether_rectf_deflate(final_border, completion.border);
    // SCROLL-GUTTER: the reserved bars sit between the border and the padding; the client box (padding box minus bars)
    // is the containing block of positioned descendants (out_of_flow_layout_part.cc:627-633).
    const auto final_client = aether_rectf_deflate(final_padding, completion.scrollbar_inset);
    const auto final_content = aether_rectf_deflate(final_client, completion.padding);
    box->scrollbar_inset = completion.scrollbar_inset;
    box->scrollbar_bars = completion.scrollbar_bars;
    place_flex_children(styles, box, completion.flex_placement, final_content);
    if (!box->is_initial_canvas) layout_positioned_children(engine, styles, box, box->element,
                               final_client, final_content, result);
    box->border_box = final_border;
    box->padding_box = final_padding;
    box->content_box = final_content;
    box->margin_box = {containing_block.x, final_border.y - box->collapsed_margin_before,
        final_border.width + aether_thicknessf_horizontal(completion.margin),
        final_border.height + box->collapsed_margin_before + box->collapsed_margin_after};
    if (table_allocation) {
        box->scroll_base_height = final_content.height;
        if (result->records_boxes) {
            box->scroll_completion_flags |= LAYOUT_SCROLL_TABLE_CELL;
            result->has_finalized_table_cells = true;
        }
    }
    else if ((box->scroll_completion_flags & LAYOUT_SCROLL_Y) &&
             !(box->scroll_completion_flags & LAYOUT_SCROLL_VIEWPORT)) {
        // A y-scroll container with an auto (or otherwise non-definite) height, or whose used height was
        // moved by min/max-height, scrolls against the used content height. The guard keeps the
        // already-exact base of definite boxes bit-identical.
        const float base = box->scroll_base_height;
        if (!std::isfinite(base) || std::fabs(base - final_content.height) > .001f)
            box->scroll_base_height = final_content.height;
    }
    layout_recompute_saved_scroll(box);

    // Relative positioning preserves the element's space in normal flow while moving its visual
    // box (and its descendants) by the requested inset. A specified left/top wins over right/bottom.
    if (style.position == AETHER_POSITION_RELATIVE) {
        const float left = resolve(engine, style.inset.left, containing_block.width, style);
        const float right = resolve(engine, style.inset.right, containing_block.width, style);
        const float top = resolve_semantic_height(engine, style.inset.top, containing_height, style);
        const float bottom = resolve_semantic_height(engine, style.inset.bottom, containing_height, style);
        const float dx = std::isfinite(left) ? left : (std::isfinite(right) ? -right : 0.f);
        const float dy = std::isfinite(top) ? top : (std::isfinite(bottom) ? -bottom : 0.f);
        box->own_relative_dx = dx;
        box->own_relative_dy = dy;
        if (dx != 0.f || dy != 0.f) apply_relative_visual_offset(box, dx, dy);
    }
}

/* ── LayoutAtomicControl ───────────────────────────────────────────── */

static float layout_atomic_control(
    const aether_layout_engine_s* engine,
    aether_node_s* element,
    const BoxStyleSnapshot& style,
    float content_width,
    float explicit_height, bool has_explicit_height,
    aether_thicknessf padding,
    aether_thicknessf border)
{
    (void)content_width;
    if (aether_form_control_checkable_kind(element) != AETHER_CHECKABLE_NONE) {
        // UA-CB: the theme part's intrinsic size is the DEFAULT content size, an author height (any box-sizing) overrides it
        // (Blink layout_box.cc:322-329, :1317-1327); no text measure, no font*1.1 floor.
        if (has_explicit_height)
            return style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX
                ? explicit_height
                : std::max(0.f, explicit_height - aether_thicknessf_vertical(padding) - aether_thicknessf_vertical(border));
        return aether_control_checkable_intrinsic_size(!style.appearance_none(), checkable_device_scale(engine, element));
    }
    float measured_height = 0.f;
    if (!has_explicit_height) {
        measured_height = measure_opaque_single_line_control(engine, element, style).content_height;
    }
    return aether_control_opaque_content_height_used(
        measured_height,
        style.font_size,
        layout_used_line_height(engine, element, style),
        has_explicit_height,
        explicit_height,
        style.box_sizing,
        aether_thicknessf_vertical(padding),
        aether_thicknessf_vertical(border));
}

// Retaining admission evidence must not create a legacy paragraph or consume
// a pending collapsed block margin.
static bool has_legacy_inline_content(const std::pmr::vector<inline_item_s>& items) {
    return std::any_of(items.begin(), items.end(),
        [](const inline_item_s& item) { return !item.legacy_ignored && item.strut_event == inline_item_s::strut_event_e::none; });
}

static bool transparent_unit_inline(const BoxStyleSnapshot& style) {
    const auto zero = [](aether_css_length v) {
        return v.unit != AETHER_CSS_UNIT_AUTO && v.value == 0.f &&
            v.linear_percent == 0.f && v.linear_em == 0.f && v.linear_rem == 0.f &&
            v.linear_vw == 0.f && v.linear_vh == 0.f;
    };
    const auto edges_zero = [&](aether_css_edges e) {
        return zero(e.left) && zero(e.top) && zero(e.right) && zero(e.bottom);
    };
    return (style.display == AETHER_DISPLAY_INLINE || style.display == AETHER_DISPLAY_LINE_BREAK) &&
        style.position == AETHER_POSITION_STATIC &&
        edges_zero(style.margin) && edges_zero(style.padding) && edges_zero(style.border_width) &&
        style.background_color.a == 0.f && style.opacity == 1.f &&
        style.view().background_layers().empty() && style.view().transforms().empty() &&
        style.view().box_shadows().empty() && style.view().text_shadows().empty() &&
        style.view().backdrop_filters().empty() && !style.has_text_gradient;
}

static void retain_unit_admission(std::pmr::vector<inline_item_s>& output,
    aether_node_s* owner, const BoxStyleSnapshot& style, bool barrier) {
    auto marker = inline_item_s::text_item(owner, style, "",output.get_allocator().resource());
    marker.source_node = owner;
    marker.legacy_ignored = true;
    marker.unit_barrier = barrier;
    output.push_back(std::move(marker));
}

// One side-effect-free admission decision on the entire IFC, including empty
// inline ancestors. There is no prefix admission or fallback after measuring.
// ASCII excludes bidi/shaping/Unicode line-breaking from this initial contract.
static bool b2_inline_policy(const aether_layout_engine_s* engine) {
    return engine && engine->html_ltr_bridge() && engine->html_ltr_bridge()->b2_inline_policy();
}

// P0-05: a whitespace-only text node that is a direct child of the block container is retained as
// `legacy_ignored` evidence (B2/source units). The hanging/legacy/intrinsic loops drop it, which removes the
// collapsible space between two atomic inline boxes (and between an atom and a span). With the baseline model on
// (LH-01 opt-in host, no html_ltr bridge: the same gate as LH-02/LH-02b) the text is processed like any other
// text; empty and unit-barrier markers stay ignored. Other hosts keep the legacy drop, which
// test_inline_units ("fallback capitalization keeps legacy whitespace boundary") and
// test_inline_capitalization (VT/FF fixtures) pin.
static bool inline_item_skipped(const aether_layout_engine_s* engine, const inline_item_s& item) {
    return item.legacy_ignored && (item.text.empty() || item.unit_barrier || !layout_baseline_model(engine));
}

static bool b2_inline_policy(const aether_layout_engine_s* engine, const std::pmr::vector<inline_item_s>& items) {
    return b2_inline_policy(engine) && !items.empty() &&
        engine->html_ltr_bridge()->b2_inline_owner(items.front().element);
}

static bool uses_source_unit_resolver(const aether_layout_engine_s* engine,
                                     const std::pmr::vector<inline_item_s>& items,
                                     const BoxStyleSnapshot& parent_style,
                                     bool intrinsic_width = false) {
    const bool b2 = b2_inline_policy(engine, items);
    const auto reject = [b2]() {
        if (b2) throw std::invalid_argument("B2 inline source admission rejected; legacy fallback forbidden");
        return false;
    };
    const auto mode = parent_style.white_space;
    if (b2 && mode != AETHER_WHITE_SPACE_NORMAL && mode != AETHER_WHITE_SPACE_NOWRAP) return reject();
    // P0-07: the bridge cannot cut text or add an ellipsis box, so a bridged layout must never silently drop text-overflow.
    if (b2 && parent_style.text_overflow() != 0) return reject();
    // PRE_WRAP is admitted only for intrinsic widths. Its hanging/geometry
    // resolver stays unchanged; HTML newlines separated by markup remain two breaks.
    if (!(intrinsic_width && mode == AETHER_WHITE_SPACE_PRE_WRAP) &&
        mode != AETHER_WHITE_SPACE_NORMAL && mode != AETHER_WHITE_SPACE_PRE_LINE &&
        mode != AETHER_WHITE_SPACE_NOWRAP && mode != AETHER_WHITE_SPACE_PRE) return reject();
    for (const auto& item : items) {
        if (item.unit_barrier || item.hanging_barrier || item.is_atomic ||
            item.block_anchor_index != static_cast<size_t>(-1) || item.style.white_space != mode ||
            (b2 && (item.style.text_align != parent_style.text_align ||
                    item.style.text_transform != AETHER_TEXT_TRANSFORM_NONE)))
            return reject();
        if (b2) {
            // P0-06: the bridge cannot measure substrings, so a break policy is rejected deterministically.
            if (item.style.text_break_bits() != 0) return reject();
            if (!aether_b2_inline_text_supported(item.text)) return reject();
            if (!item.text.empty() && (!item.source_node || item.source_node->type != AETHER_NODE_TEXT ||
                item.source_begin != 0 || item.source_end != item.source_node->text.size() ||
                std::string_view(item.text) != std::string_view(item.source_node->text))) return reject();
            continue;
        }
        for (const unsigned char c : item.text)
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == ' ' || c == '\r' || c == '\n'))
                return false;
    }
    return true;
}

// Anonymous flex wrappers have one inherited style and own a single CSS text
// sequence. Join raw DOM text before transformation/tokenization so node and
// comment boundaries cannot change shaping, whitespace or break opportunities.
// The children remain borrowed aliases; no authored node or text is modified.
static bool collect_anonymous_flex_text_items(
    aether_node_s* element,
    const BoxStyleSnapshot& style,
    std::pmr::vector<inline_item_s>& output)
{
    if (!element->anonymous_flex_owner) return false;
    std::string text;
    for (const auto* child : element->children) {
        if (child->type == AETHER_NODE_TEXT) text.append(child->text);
    }
    inline_capitalization_context_s context;
    collect_text_items(element, style, text, output, context);
    return true;
}

/* ── LayoutFlowChildren ────────────────────────────────────────────── */

// Block-level children whose vertical margins take part in parent/child collapsing. TABLES T2: a table is a block-level box in the
// parent's flow (its wrapper's margins collapse with the parent's and with siblings, Chrome 159 G5/table_first: the 20px top margin
// of a first-child table lands on the parent); only its OWN contents never collapse through it (it establishes a BFC, so an empty
// table does not margin-collapse through either: layout_element_pass keeps display:table out of the margin-through branch).
static bool flow_box_takes_part_in_parent_collapse(const aether_layout_box_s* box) {
    return box && box->kind == LAYOUT_BOX_ELEMENT && box->element &&
        (box->style.display == AETHER_DISPLAY_BLOCK || box->style.display == AETHER_DISPLAY_TABLE ||
         (box->style.display == AETHER_DISPLAY_FLEX && !box->style.inline_flex));
}

float layout_flow_children(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_layout_box_s* parent_box,
    aether_node_s* parent,
    aether_rectf content,
    percentage_height_s containing_height,
    const BoxStyleSnapshot& parent_style,
    aether_layout_result_s* result,
    flow_margin_result_s* margins)
{
    flow_margin_result_s local_margins;
    if (!margins) margins = &local_margins;
    *margins = flow_margin_result_s{};
    if (NativeTextAccess::owns(engine,parent)) {
        const auto measured=NativeTextAccess::measure(engine,parent,parent_style);
        if(!measured.run) return 0.f;
        auto* fragment=result->create_box();
        fragment->kind=LAYOUT_BOX_TEXT; fragment->element=parent;
        fragment->style=parent_style; fragment->text=measured.run->source;
        fragment->native_text={measured.run,measured.metrics.baseline};
        fragment->content_box={content.x,content.y,measured.metrics.width,measured.metrics.height};
        fragment->padding_box=fragment->border_box=fragment->margin_box=fragment->content_box;
        parent_box->add_child(fragment);
        if(result->records_boxes) result->paint_order.push_back(fragment);
        return std::max(measured.metrics.height,layout_used_line_height(engine,parent,parent_style));
    }
    float cursor_y = content.y;
    std::pmr::vector<inline_item_s> inline_items(b2_inline_policy(engine)?engine->html_ltr_bridge()->b2_resource():std::pmr::get_default_resource());
    inline_capitalization_context_s context;
    if (collect_anonymous_flex_text_items(parent, parent_style, inline_items)) {
        return layout_inline_items(engine, styles, parent_box, inline_items,
            content.x, content.y, content.width, content.height, containing_height, parent_style, result);
    }
    bool has_pending_margin = false;
    margin_set_s pending_set;
    aether_node_s* cursor_owner = nullptr;
    // G5: margins adjoining the parent's content edges. `lead` is fixed by the first separator (non-through block
    // or non-empty line); a flow without any separator is a margin-through chain.
    bool lead_open = true, any_separator = false;
    margin_set_s lead_set;
    bool lead_blocked = false, trail_blocked = false;
    size_t lead_anchor_count = 0;

    auto flush_inline = [&]() {
        if (b2_inline_policy(engine) && !inline_items.empty())
            (void)uses_source_unit_resolver(engine, inline_items, parent_style);
        if (b2_inline_policy(engine,inline_items) &&
            std::none_of(inline_items.begin(),inline_items.end(),[&](const inline_item_s& item){
                return item.is_line_break||aether_inline_text_has_visible_content(item.text,parent_style.white_space);})) {
            (void)layout_inline_items(engine,styles,parent_box,inline_items,content.x,cursor_y,content.width,
                content.height,containing_height,parent_style,result);
            inline_items.clear();return;
        }
        if (!has_legacy_inline_content(inline_items)) { inline_items.clear(); return; }
        // An eligible all-collapsed sequence has no line at all. In particular,
        // nested whitespace must not consume the margin separating two blocks.
        if (uses_source_unit_resolver(engine, inline_items, parent_style) &&
            std::none_of(inline_items.begin(), inline_items.end(), [&](const inline_item_s& item) {
                return item.is_line_break ||
                    aether_inline_text_has_visible_content(item.text, parent_style.white_space);
            })) {
            inline_items.clear();
            return;
        }
        const margin_set_s consumed_set = has_pending_margin ? pending_set : margin_set_s{};
        if (has_pending_margin) {
            cursor_y += pending_set.collapsed();
            has_pending_margin = false;
            pending_set = margin_set_s{};
        }
        const float used = layout_inline_items(engine, styles, parent_box, inline_items,
                                               content.x, cursor_y, content.width,
                                               content.height, containing_height, parent_style, result);
        cursor_y += used;
        // A non-empty inline line separates adjacent block margins. Whitespace
        // alone has zero height and must not prevent the normal CSS collapse.
        if (used > 0.f) {
            cursor_owner = nullptr;
            has_pending_margin = false;
            pending_set = margin_set_s{};
            any_separator = true;
            if (lead_open) { lead_set = consumed_set; lead_blocked = false; lead_open = false; lead_anchor_count = 0; }
            trail_blocked = false;
        }
        inline_items.clear();
    };

    for (auto* node : parent->children) {
        if (node->type == AETHER_NODE_ELEMENT && node->pseudo_element == aether_pseudo_element_t::none) {
            const auto style = get_style(styles, node);
            if (is_out_of_flow(style) && has_block_static_position(style)) {
                const size_t index = parent_box->block_static_anchors.size();
                parent_box->block_static_anchors.push_back({node, cursor_owner, 0.f,
                    cursor_y - content.y + (has_pending_margin ? pending_set.collapsed() : 0.f)});
                // A marker never creates a run or flushes a pending block margin.
                // Existing real runs retain their existing whitespace/flush behavior.
                if (has_legacy_inline_content(inline_items)) inline_items.push_back(inline_item_s::block_anchor(index));
                retain_unit_admission(inline_items, node, style, true);
                continue;
            }
        }
        const auto role = append_inline_node(engine, styles, parent, parent_style, node, inline_items, context);
        if (role == inline_node_role_e::block_content) {
                flush_inline();
                auto* child_box = layout_element(engine, styles, node,
                                                 {content.x, cursor_y, content.width, content.height}, containing_height,
                                                 cursor_y, true,
                                                 0, false, 0, forced_height_kind_e::none, false, result);
                // A pending margin exists only when no in-flow separator has been
                // laid out since the preceding block. Inline content flushes it, so
                // the remaining siblings are adjoining at this point.
                margin_set_s before_set = child_box->margin_before_set;
                if (has_pending_margin) before_set.add(pending_set);
                const float collapsed_before = before_set.collapsed();
                const float border_y = cursor_y + collapsed_before;
                offset_box(child_box, 0, border_y - normal_flow_border_box(child_box).y);
                parent_box->add_child(child_box);
                // G5: layout_element decides whether this block's margins collapse through it (empty block, no
                // padding/border/height/BFC, all in-flow children margin-through themselves). Empty flex/grid/
                // overflow/table blocks are never through; abspos children do not count.
                if (child_box->margins_collapse_through) {
                    pending_set = before_set;
                    pending_set.add(child_box->margin_after_set);
                } else {
                    const auto flow_border = normal_flow_border_box(child_box);
                    cursor_y = flow_border.y + flow_border.height;
                    cursor_owner = node;
                    pending_set = child_box->margin_after_set;
                    const bool takes_part = flow_box_takes_part_in_parent_collapse(child_box);
                    any_separator = true;
                    if (lead_open) {
                        lead_set = before_set; lead_blocked = !takes_part; lead_open = false;
                        lead_anchor_count = parent_box->block_static_anchors.size();
                    }
                    trail_blocked = !takes_part;
                }
                has_pending_margin = true;
        }
    }

    flush_inline();
    margins->valid = true;
    margins->trail_set = has_pending_margin ? pending_set : margin_set_s{};
    margins->trail = margins->trail_set.collapsed();
    margins->extent = cursor_y - content.y + margins->trail;
    // Without any separator the through chain's margin set is what adjoins the content top.
    margins->lead_set = lead_open ? margins->trail_set : lead_set;
    margins->lead = margins->lead_set.collapsed();
    margins->lead_anchor_count = lead_open ? parent_box->block_static_anchors.size() : lead_anchor_count;
    margins->through = !any_separator;
    margins->through_margin = margins->trail;
    margins->through_set = margins->trail_set;
    margins->lead_blocked = lead_blocked;
    margins->trail_blocked = trail_blocked && has_pending_margin;
    return std::max(0.f, margins->extent);
}

// The phase-one path is deliberately sequence-wide. Unsupported content or a
// flattened inline decoration keeps the complete legacy sequence, rather than
// mixing incompatible line decisions halfway through a paragraph.
static bool uses_hanging_line_resolver(const aether_layout_engine_s* engine, const std::pmr::vector<inline_item_s>& items) {
    bool pre_wrap = false;
    bool nowrap_content = false, nowrap_pending_space = false;
    for (const auto& item : items) {
        if (inline_item_skipped(engine, item) || item.strut_event != inline_item_s::strut_event_e::none) continue;
        if (item.hanging_barrier || item.block_anchor_index != static_cast<size_t>(-1)) return false;
        // V1a: an atomic inline box with an active `vertical-align` needs the per-line box tree of the legacy loop.
        if (item.is_atomic && layout_baseline_model(engine) && item.style.valign_style().active()) return false;
        pre_wrap |= item.style.white_space == AETHER_WHITE_SPACE_PRE_WRAP;
        for (unsigned char c : item.text) {
            if (c >= 128 || c == '\t' || c == '\v' || c == '\f') return false;
        }
        // CSS trailing collapse precedes hanging. This phase does not replace
        // that legacy algorithm: mixed collapsible whitespace is admitted only
        // when it is provably internal to an unbreakable nowrap unit. Decide
        // before any measurement, never fall back after processing a prefix.
        if (item.is_atomic || item.is_line_break || item.style.white_space != AETHER_WHITE_SPACE_NOWRAP) {
            if (nowrap_pending_space) return false;
            nowrap_content = false;
        }
        for (const auto& token : aether_tokenize_inline_text(item.text, item.style.white_space)) {
            if (token.kind == aether_inline_text_token_kind_e::forced_break) {
                if (nowrap_pending_space) return false;
                nowrap_content = false;
            } else if (token.kind == aether_inline_text_token_kind_e::collapsible_space) {
                if (item.style.white_space != AETHER_WHITE_SPACE_NOWRAP || !nowrap_content) return false;
                nowrap_pending_space = true;
            } else if (item.style.white_space == AETHER_WHITE_SPACE_NOWRAP) {
                nowrap_content = true;
                nowrap_pending_space = false;
            }
        }
    }
    return pre_wrap && !nowrap_pending_space;
}

struct measured_inline_fragment {
    size_t item_index = 0;
    std::pmr::string text;
    inline_line_metrics metrics;
    aether_layout_box_s* atomic_box = nullptr;
    std::vector<aether_layout_box_s*> atomic_paint_order;
    aether::rendering::text::Placement native_text;
    size_t source_first_range = static_cast<size_t>(-1), source_range_count = 0;
    size_t source_token = static_cast<size_t>(-1), source_fragment = static_cast<size_t>(-1), source_group = static_cast<size_t>(-1);
    measured_inline_fragment(size_t item,std::string_view str,inline_line_metrics met,
        aether_layout_box_s* atomic=nullptr,std::vector<aether_layout_box_s*> order={},
        aether::rendering::text::Placement native={},size_t first=static_cast<size_t>(-1),size_t count=0,
        size_t token=static_cast<size_t>(-1),size_t fragment=static_cast<size_t>(-1),size_t group=static_cast<size_t>(-1),
        std::pmr::memory_resource* resource=std::pmr::get_default_resource()):item_index(item),text(str,resource),metrics(met),
        atomic_box(atomic),atomic_paint_order(std::move(order)),native_text(std::move(native)),source_first_range(first),
        source_range_count(count),source_token(token),source_fragment(fragment),source_group(group){}
};

// Source-unit preparation is operation-local and never measures or joins text
// belonging to different owners. An inline/comment/empty-span boundary is not a
// line-break opportunity. Admission is performed once before calling this code.
using aether::rendering::html_ltr::B2InlineResult;
using aether::rendering::html_ltr::B2Disposition;
using aether::rendering::html_ltr::B2Work;
using aether::rendering::html_ltr::b2_no_index;
struct inline_source_fragment {
    size_t item_index;
    std::pmr::string text;
    size_t first_range=b2_no_index, range_count=0, fragment=b2_no_index;
    std::pmr::vector<size_t> strut_events;   // LH-02b: marker items placed before this fragment
    inline_source_fragment(size_t i,std::pmr::memory_resource* r):item_index(i),text(r),strut_events(r){}
};
// INL-01b: what ended a line by force: a <br> element, or a preserved newline of the text of `newline_owner` (Blink: a control item
// inside the inline box that owns the text, logical_line_builder.cc:240-275).
struct inline_break_note_s { aether_node_s* br = nullptr; aether_node_s* newline_owner = nullptr; };
enum class inline_source_kind { word, space, forced };
struct inline_source_unit {
    inline_source_kind kind;
    std::pmr::vector<inline_source_fragment> fragments;
    aether_node_s* break_node=nullptr;
    aether_node_s* break_owner=nullptr;   // INL-01b: owner of a preserved newline (break_node is null then)
    std::pmr::vector<size_t> strut_events;   // LH-02b: marker items placed before a forced break
    inline_source_unit(inline_source_kind k,std::pmr::memory_resource* r):kind(k),fragments(r),strut_events(r){}
};
struct inline_source_collection {
    std::pmr::vector<inline_source_unit> units;
    std::pmr::vector<size_t> trailing_strut_events;   // LH-02b: markers after the last placed content
    B2InlineResult provenance;
    bool b2;
    inline_source_collection(std::pmr::memory_resource* r,bool enabled):units(r),trailing_strut_events(r),provenance(r),b2(enabled){}
};
static inline_source_collection collect_source_units(
    const aether_layout_engine_s* engine,const std::pmr::vector<inline_item_s>& items, int32_t mode,aether_node_s* block_owner=nullptr)
{
    const bool b2=b2_inline_policy(engine,items);
    auto* bridge=b2?engine->html_ltr_bridge().get():nullptr;
    auto* resource=b2?bridge->b2_resource():std::pmr::get_default_resource();
    inline_source_collection collection(resource,b2);
    auto& units=collection.units;auto& report=collection.provenance;report.block_owner=block_owner;
    if(b2)for(const auto& item:items){bridge->b2_work(B2Work::token_visits,1);
        if(item.source_node && (report.participants.empty()||report.participants.back().node!=item.source_node))
            report.participants.push_back({item.source_node,item.element,item.style.style_owner().get()});}
    const bool first_collection=b2&&bridge->b2_begin_collection(report);
    bool previous_cr = false, line_content = false, pending_space = false;
    std::vector<size_t> strut_markers;   // LH-02b: markers waiting for the next fragment / forced unit
    const auto take_markers=[&](std::pmr::vector<size_t>& to){to.assign(strut_markers.begin(),strut_markers.end());strut_markers.clear();};
    size_t pending_owner = 0,pending_first=b2_no_index,pending_count=0,fragment_serial=0,visible_scalars=0;
    const bool preserve_spaces = mode == AETHER_WHITE_SPACE_PRE || mode == AETHER_WHITE_SPACE_PRE_WRAP;
    const bool preserve_breaks = preserve_spaces || mode == AETHER_WHITE_SPACE_PRE_LINE;
    auto append = [&](inline_source_kind kind, size_t owner, char c,size_t offset) {
        if (units.empty() || units.back().kind != kind) {
            if(first_collection)bridge->b2_work(B2Work::tokens,1);
            units.emplace_back(kind,resource);
        }
        auto& fragments = units.back().fragments;
        if (fragments.empty() || fragments.back().item_index != owner) {
            if(first_collection)bridge->b2_work(B2Work::fragments,1);
            fragments.emplace_back(owner,resource);
            take_markers(fragments.back().strut_events);
            if(b2){auto& f=fragments.back();f.fragment=fragment_serial++;
                f.first_range=report.ranges.size();f.range_count=1;
                report.ranges.push_back({items[owner].source_node,offset,offset,B2Disposition::visible});
                report.ranges.back().token=units.size()-1;
                report.ranges.back().fragment=f.fragment;}
        }
        fragments.back().text += c;
        if(b2)report.ranges[fragments.back().first_range].end=offset+1;
    };
    auto discard_pending=[&](B2Disposition why){
        if(b2)for(size_t i=0;i<pending_count;++i)report.ranges[pending_first+i].disposition=why;
        pending_first=b2_no_index;pending_count=0;pending_space=false;
    };
    auto forced = [&](aether_node_s* node, aether_node_s* owner = nullptr) {
        discard_pending(B2Disposition::trailing);
        if(first_collection)bridge->b2_work(B2Work::tokens,1);
        units.emplace_back(inline_source_kind::forced,resource);units.back().break_node=node;units.back().break_owner=owner;
        take_markers(units.back().strut_events);
        line_content = false;
    };
    for (size_t index = 0; index < items.size(); ++index) {
        const auto& item = items[index];
        if (item.strut_event != inline_item_s::strut_event_e::none) {strut_markers.push_back(index);continue;}
        if (item.is_line_break) {forced(item.source_node);previous_cr = false;continue;}
        for (size_t offset=0;offset<item.text.size();++offset) {
            if(b2)bridge->b2_work(B2Work::token_visits,1);
            const char c=item.text[offset];
            if (!b2 && c == '\n' && previous_cr) { previous_cr = false; continue; }
            previous_cr = c == '\r';
            if ((c == '\r' || c == '\n') && preserve_breaks) {forced(nullptr, item.element);continue;}
            const bool space = b2 ? aether_b2_inline_space_byte(static_cast<unsigned char>(c))
                                  : c == ' ' || c == '\r' || c == '\n';
            if (space && !preserve_spaces) {
                if(b2){
                    if(pending_first==b2_no_index){pending_first=report.ranges.size();pending_owner=index;}
                    if(pending_count && report.ranges.back().node==item.source_node && report.ranges.back().end==offset)
                        report.ranges.back().end=offset+1;
                    else {report.ranges.push_back({item.source_node,offset,offset+1,B2Disposition::leading});++pending_count;}
                }
                if (line_content && !pending_space) {pending_space = true;pending_owner = index;}
                continue;
            }
            if(b2 && !line_content) discard_pending(B2Disposition::leading);
            if (pending_space) {
                if(b2){
                    if(first_collection){bridge->b2_work(B2Work::tokens,1);bridge->b2_work(B2Work::fragments,1);}
                    units.emplace_back(inline_source_kind::space,resource);auto& u=units.back();
                    u.fragments.emplace_back(pending_owner,resource);auto& f=u.fragments.back();f.text=" ";
                    take_markers(f.strut_events);
                    f.first_range=pending_first;f.range_count=pending_count;f.fragment=fragment_serial++;
                    for(size_t i=0;i<pending_count;++i){auto& range=report.ranges[pending_first+i];range.disposition=B2Disposition::contributor;range.group=units.size()-1;
                        range.token=units.size()-1;range.fragment=f.fragment;}
                    ++visible_scalars;pending_first=b2_no_index;pending_count=0;
                }else append(inline_source_kind::space, pending_owner, ' ',0);
                pending_space = false;
            }
            append(space ? inline_source_kind::space : inline_source_kind::word, index, c,offset);
            if(b2 && (static_cast<unsigned char>(c)&0xc0)!=0x80)++visible_scalars;
            line_content = true;
        }
    }
    discard_pending(B2Disposition::trailing);
    take_markers(collection.trailing_strut_events);
    if(b2){
        if(!visible_scalars)for(auto& range:report.ranges)range.disposition=B2Disposition::empty_context;
        bridge->b2_preflight(report,units.size(),visible_scalars);
    }
    return collection;
}

static float checked_inline_sum(float left, float right) {
    const float sum = left + right;
    if (!std::isfinite(sum)) throw std::overflow_error("Non-finite inline unit advance");
    return sum;
}

// ── P0-06 long-text breaking (overflow-wrap / word-wrap / word-break) ──────────────────────────────────────
// One pass object per resolver invocation: the call budget (placement and the height probe run the very same
// sequence and exhaust it at the same point) and the per-pass cluster width memo.
namespace tb = aether::text_break;
// P0-06b: widths of the atoms (text between two line-break opportunities) memoised by (style, element, text).
// One map lives for the whole layout call (the placement, height and intrinsic probes of one paragraph measure
// the same atoms again and again); outside a layout call a pass-local map is used.
struct atom_memo_s {
    std::unordered_map<std::string, aether_text_metrics_t> metrics;
    static constexpr size_t cap = 1u << 16;
};
static thread_local atom_memo_s g_atom_memo;
struct break_pass_s {
    tb::break_budget budget;
    tb::cluster_cache cache;
    atom_memo_s local_memo;
};
namespace lbk = aether::line_break;
struct break_piece_s {
    size_t clusters = 0;
    aether::rendering::text::Measurement measured{};
};
static tb::policy item_break_policy(const inline_item_s& item) {
    return tb::policy_from_bits(item.style.text_break_bits());
}
static uint64_t break_style_key(const inline_item_s& item) {
    return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(item.style.style_owner().get()));
}
// The next piece of `text` starting at cluster `first`: the largest cluster prefix that fits `limit`
// (0 clusters == not even one fits and `force_one` is false). `avg` seeds the search and drives the estimate
// that replaces host calls once the pass budget is exhausted (never an error).
static break_piece_s measure_break_piece(const aether_layout_engine_s* engine, const inline_item_s& item,
    std::string_view text, std::span<const uint32_t> ends, size_t first, float limit, float avg,
    const aether_text_metrics_t& whole, break_pass_s& pass, bool force_one)
{
    const size_t remaining = ends.size() - first;
    const size_t start = first ? ends[first - 1] : 0;
    break_piece_s out;
    const auto estimated = [&](size_t k) {
        out.clusters = k;
        out.measured = {{avg > 0.f ? avg * static_cast<float>(k) : whole.width, whole.height, whole.baseline}, {}};
        return out;
    };
    if (!pass.budget.take_piece()) return estimated(remaining);   // the rest becomes one overflowing piece
    std::unordered_map<size_t, aether::rendering::text::Measurement> memo;
    const auto measure = [&](std::string_view s) {
        const std::string owned(s);
        auto measured = engine_measure_text_transport(engine, owned.c_str(), &item.style, 0.f, item.element);
        const float width = measured.metrics.width;
        memo.insert_or_assign(s.size(), std::move(measured));
        return width;
    };
    const auto fit = tb::fit_prefix(measure, text, ends, first, limit, avg, &pass.budget);
    size_t k = fit.clusters;
    if (fit.estimated && k > 0) return estimated(k);
    if (k == 0) {
        if (!force_one) return out;
        k = 1;   // progress guarantee: a piece always holds one cluster (the line overflows by it)
        if (!memo.count(ends[first] - start)) {
            if (!pass.budget.take_call()) return estimated(1);
            measure(text.substr(start, ends[first] - start));
        }
    }
    const size_t bytes = ends[first + k - 1] - start;
    auto found = memo.find(bytes);
    if (found == memo.end()) { measure(text.substr(start, bytes)); found = memo.find(bytes); }
    out.clusters = k;
    out.measured = std::move(found->second);
    return out;
}
// P0-06b: the text pieces of one unbreakable unit (one per inline item / token). The opportunities are computed over the
// concatenated text, so `foo-` + `bar` (two items) and `a` + `-` + `5` see the right context.
struct text_part_s {
    const inline_item_s* item = nullptr;
    std::string_view text;
    aether::rendering::text::Measurement whole;
};
struct atom_segment_s {
    size_t part = 0, begin = 0, end = 0;   // byte range inside parts[part].text
    aether::rendering::text::Measurement measured;
};
// One measurement of an atom segment (memoised); false when the pass budget is exhausted (the caller estimates).
static bool measure_atom_segment(const aether_layout_engine_s* engine, const inline_item_s& item, std::string_view text,
    break_pass_s& pass, aether::rendering::text::Measurement& out)
{
    atom_memo_s& memo = engine && engine->layout_in_progress ? g_atom_memo : pass.local_memo;
    std::string key(2 * sizeof(uintptr_t), '\0');
    const uintptr_t style_id = reinterpret_cast<uintptr_t>(item.style.style_owner().get());
    const uintptr_t element_id = reinterpret_cast<uintptr_t>(item.element);
    std::memcpy(key.data(), &style_id, sizeof style_id);
    std::memcpy(key.data() + sizeof style_id, &element_id, sizeof element_id);
    key.append(text);
    if (const auto found = memo.metrics.find(key); found != memo.metrics.end()) { out = {found->second, {}}; return true; }
    if (!pass.budget.take_call()) return false;
    const std::string owned(text);
    out = engine_measure_text_transport(engine, owned.c_str(), &item.style, 0.f, item.element);
    if (!out.run && memo.metrics.size() < atom_memo_s::cap) memo.metrics.emplace(std::move(key), out.metrics);
    return true;
}
// Splits a unit at its atoms. The greedy rule is Chrome's: the line takes the largest run of whole atoms that fits;
// when not even the first atom fits, a line with content is closed first; on an empty line an `emergency` policy
// (overflow-wrap:break-word|anywhere, word-break:break-word) breaks that one atom by clusters (its last piece
// continues the line), otherwise the atom overflows whole. `opportunities` are byte offsets over the concatenated text.
// place(part, text, measured) appends a piece of parts[part]; line_break() closes the line softly.
template<class Room, class HasContent, class Place, class LineBreak>
static void split_atom_run(const aether_layout_engine_s* engine, std::span<const text_part_s> parts,
    std::span<const uint32_t> opportunities, bool emergency, break_pass_s& pass,
    Room room, HasContent has_content, Place place, LineBreak line_break)
{
    std::vector<size_t> part_start(parts.size() + 1, 0);
    for (size_t k = 0; k < parts.size(); ++k) part_start[k + 1] = part_start[k] + parts[k].text.size();
    const size_t total = part_start.back();
    if (!total) return;
    std::vector<size_t> bounds;
    bounds.reserve(opportunities.size() + 2);
    bounds.push_back(0);
    for (const auto o : opportunities) if (o > bounds.back() && o < total) bounds.push_back(o);
    bounds.push_back(total);
    const size_t atom_count = bounds.size() - 1;
    // segments of every atom (an atom crossing an item boundary has one segment per part)
    std::vector<atom_segment_s> segments;
    std::vector<size_t> atom_first(atom_count + 1, 0);
    std::vector<float> atom_width(atom_count, 0.f);
    size_t part = 0;
    for (size_t a = 0; a < atom_count; ++a) {
        atom_first[a] = segments.size();
        const size_t begin = bounds[a], end = bounds[a + 1];
        while (part + 1 < parts.size() && part_start[part + 1] <= begin) ++part;
        for (size_t k = part; k < parts.size() && part_start[k] < end; ++k) {
            const size_t lo = std::max(begin, part_start[k]), hi = std::min(end, part_start[k + 1]);
            if (hi <= lo) continue;
            atom_segment_s segment{k, lo - part_start[k], hi - part_start[k], {}};
            const auto& source = parts[k];
            if (segment.begin == 0 && segment.end == source.text.size()) segment.measured = source.whole;
            else if (!measure_atom_segment(engine, *source.item, source.text.substr(segment.begin, segment.end - segment.begin), pass, segment.measured)) {
                const float share = source.text.empty() ? 0.f : static_cast<float>(segment.end - segment.begin) / static_cast<float>(source.text.size());
                segment.measured = {{source.whole.metrics.width * share, source.whole.metrics.height, source.whole.metrics.baseline}, {}};
            }
            atom_width[a] += segment.measured.metrics.width;
            segments.push_back(std::move(segment));
        }
    }
    atom_first[atom_count] = segments.size();
    // The last piece of an atom broken by clusters is held back: the atoms that follow on the same line continue it as ONE
    // text box (Chrome has one text run there; `-cc` after a broken `bbbbbb`).
    struct pending_s { bool on = false; size_t part = 0, begin = 0, end = 0; aether::rendering::text::Measurement measured; } pending;
    const auto flush_pending = [&]() {
        if (!pending.on) return;
        pending.on = false;
        place(pending.part, parts[pending.part].text.substr(pending.begin, pending.end - pending.begin), pending.measured);
    };
    // places the atoms [a, b): consecutive segments of one part become one piece
    const auto place_atoms = [&](size_t a, size_t b) {
        size_t k = atom_first[a];
        const size_t stop = atom_first[b];
        while (k < stop) {
            size_t m = k + 1;
            float width = segments[k].measured.metrics.width;
            while (m < stop && segments[m].part == segments[k].part) { width += segments[m].measured.metrics.width; ++m; }
            const auto& source = parts[segments[k].part];
            size_t begin = segments[k].begin;
            const size_t end = segments[m - 1].end;
            float height = segments[k].measured.metrics.height, baseline = segments[k].measured.metrics.baseline;
            if (pending.on) {
                if (pending.part == segments[k].part && pending.end == begin) {
                    begin = pending.begin;
                    width += pending.measured.metrics.width;
                    height = pending.measured.metrics.height; baseline = pending.measured.metrics.baseline;
                    pending.on = false;
                } else flush_pending();
            }
            if (begin == 0 && end == source.text.size()) place(segments[k].part, source.text, source.whole);
            else place(segments[k].part, source.text.substr(begin, end - begin),
                       aether::rendering::text::Measurement{{width, height, baseline}, {}});
            k = m;
        }
    };
    // one atom wider than an empty line: break it by clusters, segment by segment
    const auto split_atom = [&](size_t a) {
        for (size_t k = atom_first[a]; k < atom_first[a + 1]; ++k) {
            const auto& segment = segments[k];
            const auto& source = parts[segment.part];
            const std::string_view text = source.text.substr(segment.begin, segment.end - segment.begin);
            const bool whole_part = segment.begin == 0 && segment.end == source.text.size();
            std::vector<uint32_t> ends;
            tb::cluster_ends(text, ends);
            const size_t clusters = ends.size();
            if (!clusters) continue;
            const float avg = segment.measured.metrics.width / static_cast<float>(clusters);
            size_t position = 0;
            bool stalled = false;
            while (position < clusters) {
                const float limit = room();
                if (position == 0 && segment.measured.metrics.width <= limit) { place(segment.part, text, whole_part ? source.whole : segment.measured); break; }
                const auto piece = measure_break_piece(engine, *source.item, text, ends, position, limit, avg, segment.measured.metrics, pass,
                                                       !has_content() || stalled);
                if (piece.clusters == 0) { line_break(); stalled = true; continue; }
                stalled = false;
                const size_t from = position ? ends[position - 1] : 0, to = ends[position + piece.clusters - 1];
                position += piece.clusters;
                if (position == clusters && k + 1 == atom_first[a + 1] && a + 1 < atom_count) {
                    pending = {true, segment.part, segment.begin + from, segment.begin + to, piece.measured};
                    break;
                }
                place(segment.part, text.substr(from, to - from), piece.measured);
                if (position < clusters) line_break();
            }
        }
    };
    size_t a = 0;
    bool fresh = false;   // the line was closed by this loop and has not received an atom yet
    while (a < atom_count) {
        const float limit = room() - (pending.on ? pending.measured.metrics.width : 0.f);
        float sum = 0.f;
        size_t b = a;
        while (b < atom_count && sum + atom_width[b] <= limit) { sum += atom_width[b]; ++b; }
        if (b > a) {
            place_atoms(a, b);
            a = b;
            fresh = false;
            if (a < atom_count) { line_break(); fresh = true; }
            continue;
        }
        if ((pending.on || has_content()) && !fresh) { flush_pending(); line_break(); fresh = true; continue; }
        if (emergency) split_atom(a); else place_atoms(a, a + 1);
        ++a;
        fresh = false;
    }
    flush_pending();
}
// Splits one text run into pieces. room() = width left on the current line, has_content() = the line holds
// something, place(text, measured, first_piece) appends a piece, line_break() closes the current line softly.
// P0-06b: a run with line-break opportunities (hyphens, `?`, CJK, ...) is cut at its atoms first, clusters only for
// an atom that still does not fit (emergency policies); `break-all` ignores the atoms.
// INL-01a: `trail` is the end edge of the boxes that close right after the run; the last piece of a continuation
// line and the edge are one unit (Blink HandleOverflow scans back to the latest opportunity where the tag sizes fit).
template<class Room, class HasContent, class Place, class LineBreak>
static void split_text_run(const aether_layout_engine_s* engine, const inline_item_s& item, std::string_view text,
    const aether::rendering::text::Measurement& whole, break_pass_s& pass,
    Room room, HasContent has_content, Place place, LineBreak line_break, float trail = 0.f)
{
    const auto policy = item_break_policy(item);
    if (!policy.all_opportunity) {
        std::vector<uint32_t> opportunities;
        lbk::opportunities(text, {policy.keep_all}, opportunities);
        if (!opportunities.empty()) {
            const text_part_s part{&item, text, whole};
            split_atom_run(engine, std::span<const text_part_s>(&part, 1), opportunities, policy.emergency, pass, room, has_content,
                [&](size_t, std::string_view piece, const aether::rendering::text::Measurement& measured) { place(piece, measured, piece.data() == text.data()); },
                line_break);
            return;
        }
        if (!policy.active()) { place(text, whole, true); return; }
    }
    std::vector<uint32_t> ends;
    tb::cluster_ends(text, ends);
    const size_t total = ends.size();
    if (!total) return;
    const float avg = whole.metrics.width / static_cast<float>(total);
    size_t position = 0;
    bool stalled = false;
    while (position < total) {
        const float limit = room();
        if (position == 0 && whole.metrics.width <= limit) { place(text, whole, true); return; }
        auto piece = measure_break_piece(engine, item, text, ends, position, limit, avg, whole.metrics, pass,
                                         !has_content() || stalled);
        if (trail > 0.f && position > 0 && piece.clusters > 0 && position + piece.clusters == total &&
            piece.measured.metrics.width + trail > limit)
            piece = measure_break_piece(engine, item, text, ends, position, limit - trail, avg, whole.metrics, pass,
                                        !has_content() || stalled);
        if (piece.clusters == 0) { line_break(); stalled = true; continue; }
        stalled = false;
        const size_t begin = position ? ends[position - 1] : 0, end = ends[position + piece.clusters - 1];
        place(text.substr(begin, end - begin), piece.measured, position == 0);
        position += piece.clusters;
        if (position < total) line_break();
    }
}
// P0-06b: min-content of a word with line-break opportunities = its widest atom (the whole word when it has none).
static float run_widest_atom(const aether_layout_engine_s* engine, const inline_item_s& item,
    std::string_view text, float width, break_pass_s& pass)
{
    std::vector<uint32_t> opportunities;
    lbk::opportunities(text, {item_break_policy(item).keep_all}, opportunities);
    if (opportunities.empty()) return width;
    float widest = 0.f;
    size_t begin = 0;
    opportunities.push_back(static_cast<uint32_t>(text.size()));
    for (const auto end : opportunities) {
        aether::rendering::text::Measurement measured;
        const auto atom = text.substr(begin, end - begin);
        if (measure_atom_segment(engine, item, atom, pass, measured)) widest = std::max(widest, measured.metrics.width);
        else widest = std::max(widest, width * static_cast<float>(atom.size()) / static_cast<float>(text.size()));
        begin = end;
    }
    return widest;
}
// min-content of one breakable run: its widest cluster (memoised per pass).
static float run_widest_cluster(const aether_layout_engine_s* engine, const inline_item_s& item,
    std::string_view text, float width, break_pass_s& pass)
{
    std::vector<uint32_t> ends;
    tb::cluster_ends(text, ends);
    if (ends.empty()) return width;
    const auto measure = [&](std::string_view s) {
        const std::string owned(s);
        return engine_measure_text_transport(engine, owned.c_str(), &item.style, 0.f, item.element).metrics.width;
    };
    return tb::widest_cluster(measure, text, ends, pass.cache, break_style_key(item), &pass.budget,
        width / static_cast<float>(ends.size()));
}

struct measured_source_unit {
    std::pmr::vector<measured_inline_fragment> fragments;
    float width = 0.f;
    explicit measured_source_unit(std::pmr::memory_resource* resource=std::pmr::get_default_resource()):fragments(resource){}
};
static measured_source_unit measure_source_unit(const aether_layout_engine_s* engine,
    const std::pmr::vector<inline_item_s>& items, const inline_source_unit& source,size_t token)
{
    auto* resource=source.fragments.get_allocator().resource();
    measured_source_unit result(resource);
    for (const auto& fragment : source.fragments) {
        if(b2_inline_policy(engine,items))engine->html_ltr_bridge()->b2_work(B2Work::token_visits,1);
        const auto& item = items[fragment.item_index];
        const auto measured = engine_measure_text_transport(engine, fragment.text.c_str(), &item.style, 0.f, item.element);
        const auto metrics = measured.metrics;
        result.width = checked_inline_sum(result.width, metrics.width);
        result.fragments.push_back({fragment.item_index, fragment.text,
            {metrics.width, metrics.height, metrics.baseline, true,
             source.kind == inline_source_kind::space, item.style.white_space}, nullptr, {}, {measured.run, metrics.baseline},fragment.first_range,fragment.range_count,
             token,fragment.fragment,source.kind==inline_source_kind::space?token:b2_no_index,resource});
    }
    return result;
}

// LH-02b: open inline boxes and not yet placed (empty) inline boxes. A strut applies to every line that
// receives content (text, atom, forced break) while its element is open; an inline box without content
// applies to the line that gets the next content, or to the last line when that line has content.
struct inline_strut_state {
    struct pair { float ascent, descent; };
    std::vector<pair> open;
    pair pending{-std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()};
    static pair measure(const aether_layout_engine_s* engine, const inline_item_s& item) {
        const auto m = engine_measure_text(engine, "", &item.style, 0.f, item.element);
        return {m.baseline, m.height - m.baseline};
    }
    void event(const aether_layout_engine_s* engine, const inline_item_s& item) {
        if (!item.marker_strut) return;   // INL-01a: an edge-only marker pair carries no strut
        if (item.strut_event == inline_item_s::strut_event_e::open) {
            const auto p = measure(engine, item);
            open.push_back(p);
            pending = {std::max(pending.ascent, p.ascent), std::max(pending.descent, p.descent)};
        } else if (!open.empty()) open.pop_back();
    }
    // Merge the open boxes and the pending ones into (ascent, descent); clears pending.
    template<class Extend> void apply(Extend extend, bool with_open = true) {
        pair r = pending;
        if (with_open) for (const auto& p : open) r = {std::max(r.ascent, p.ascent), std::max(r.descent, p.descent)};
        if (std::isfinite(r.ascent)) extend(r.ascent, r.descent);
        pending = {-std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()};
    }
};

// INL-01a: horizontal margin + border + padding of the open non-atomic inline elements, shared by the three loops
// that see padded spans (final layout, height probe, intrinsic widths). Blink models them as open/close tag items
// with an inline size (third_party/blink/renderer/core/layout/inline/line_breaker.cc:4096 ComputeOpenTagResult,
// :4116 HandleOpenTag, :4169 HandleCloseTag, :283 ComputeInlineEndSize). The start edge (the "lead") is applied when
// the first non-space content of the box is placed, so a break right after the open tag moves it to the next line
// (line_breaker.cc:2625 RewindTrailingOpenTags; a forced break keeps it, :2658); the end edge is added at the close
// tag, in item order; a start edge is taken once and an end edge once, which is box-decoration-break:slice
// (inline_box_state.cc:345-351, :425-452). Percentages resolve against the containing block width and are 0 for
// intrinsic contributions (length_utils.h:545; min/max-content are indefinite).
struct inline_edge_state {
    struct open_box { float start, end; bool lead_pending; };
    std::vector<open_box> stack;
    void open(const aether_layout_engine_s* engine, const inline_item_s& item, float reference, bool cyclic) {
        const auto& style = item.style;
        const float basis = cyclic ? 0.f : reference;
        const auto padding = resolve_padding_edges(engine, style.padding, basis, style,
            cyclic ? padding_resolution_phase_e::intrinsic_cyclic : padding_resolution_phase_e::used);
        const auto border = resolve_border_edges(engine, style, basis);
        const auto margin = resolve_margin_edges(engine, style.margin, basis, style);
        stack.push_back({margin.left + border.left + padding.left, margin.right + border.right + padding.right, true});
    }
    // Close tag: the end edge (plus the start edge when the box never received content: an empty box occupies it).
    float close() {
        if (stack.empty()) return 0.f;
        const auto box = stack.back();
        stack.pop_back();
        return (box.lead_pending ? box.start : 0.f) + box.end;
    }
    float pending_lead() const {
        float sum = 0.f;
        for (const auto& box : stack) if (box.lead_pending) sum += box.start;
        return sum;
    }
    float take_lead() {
        float sum = 0.f;
        for (auto& box : stack) if (box.lead_pending) { sum += box.start; box.lead_pending = false; }
        return sum;
    }
    // The word / atom at `index` and the end edges of the boxes that close right after it are one unbreakable unit
    // (line_breaker.cc:4199 "a break opportunity before a close tag always propagates to after the close tag").
    // Only the positive part counts: a negative end edge does not rescue the fit test (the overflow is detected on
    // the text item before the close tag is processed, :4169).
    float trail_lookahead(const aether_layout_engine_s* engine, const std::pmr::vector<inline_item_s>& items, size_t index) const {
        if (stack.empty()) return 0.f;
        float sum = 0.f;
        size_t closed = 0;
        for (size_t j = index + 1; j < items.size(); ++j) {
            const auto& next = items[j];
            if (inline_item_skipped(engine, next)) continue;
            if (next.strut_event != inline_item_s::strut_event_e::none) {
                if (!next.marker_edges) continue;
                if (next.strut_event == inline_item_s::strut_event_e::close) {
                    if (closed < stack.size()) sum += stack[stack.size() - 1 - closed].end;
                    ++closed;
                    continue;
                }
                break;
            }
            if (next.text.empty() && !next.is_atomic && !next.is_line_break &&
                next.block_anchor_index == static_cast<size_t>(-1)) continue;   // the barrier marker of a nested box
            break;
        }
        return std::max(0.f, sum);
    }
};

// ── V1a: inline `vertical-align` (Blink InlineBoxState stack, resolved per line) ─────────────────────────────────
// Blink: core/layout/inline/inline_box_state.cc ApplyBaselineShift (:1243), EndBoxState (:483), OnOpenTag/OnCloseTag
// (:397-457); logical_line_builder.cc HandleOpenTag (:363, ComputeTextMetrics for EVERY open tag, also an empty one),
// PlaceAtomicInline (:474) + PlaceLayoutResult (:524). Every open box that owns a strut and every aligned atomic inline
// of the line is a node of a per-line tree; nodes are closed from the last to the first (children are created after their
// parents), each box shifts its accumulated metrics by its own `vertical-align` and unites them into its parent.
// All shifts are LayoutUnit (1/64 px) arithmetic exactly like Blink: `sub`/`super` use the parent's font size rounded to
// 1/64 and integer divisions (inline_box_state.cc:1387-1402), `middle` an integer half of (ascent - descent) minus the
// rounded half x-height of the parent font (:1419-1426), lengths and percentages truncate toward zero (ValueForLength).
// Only the legacy `layout_inline_items` loop runs this model; content without an active value never reaches it.
struct va_pair { float ascent, descent; };
static constexpr float va_none = -std::numeric_limits<float>::infinity();
static inline va_pair va_unite(va_pair a, va_pair b) { return {std::max(a.ascent, b.ascent), std::max(a.descent, b.descent)}; }
static inline va_pair va_move(va_pair m, float shift) { return {m.ascent - shift, m.descent + shift}; }
static inline int64_t va_round_raw(float v) { return static_cast<int64_t>(std::round(v * 64.f)); }   // LayoutUnit::FromFloatRound
static inline int64_t va_trunc_raw(float v) { return static_cast<int64_t>(v * 64.f); }               // LayoutUnit(float): toward zero
static inline float va_from_raw(int64_t raw) { return static_cast<float>(raw) / 64.f; }

struct va_node_s {
    enum class kind_e : uint8_t { root, box, atom };
    kind_e kind = kind_e::box;
    int parent = -1;
    const BoxStyleSnapshot* style = nullptr;   // root: the block's style; box: its marker's style; atom: the atom box style
    aether_node_s* element = nullptr;
    va_pair m{va_none, va_none};               // metrics above / below THIS box's baseline, children united in
    valign_style_s va{};
    float shift = 0.f;                         // down positive
    float cum = 0.f;                           // offset of this box's baseline from the line baseline (own + ancestors)
    std::vector<int> pending;                  // children waiting for THIS box's font (text-top / text-bottom)
};

// Resolves the tree of one line (Blink: every EndBoxState in reverse creation order). `nodes[0]` is the line box.
// Returns the line's {ascent, descent}; shift/cum of every node are written (callers that only peek pass a copy).
static va_pair va_resolve(const aether_layout_engine_s* engine, std::vector<va_node_s>& nodes) {
    const auto font_of = [&](const va_node_s& node) { return layout_font_metrics(engine, *node.style, node.element); };
    const auto settle_pending = [&](va_node_s& box) {
        if (box.pending.empty()) return;
        const auto font = font_of(box);
        for (const int c : box.pending) {
            auto& child = nodes[static_cast<size_t>(c)];
            // Blink :1257-1285: text-top moves the child's top to the parent's font ascent (no leading), text-bottom its
            // bottom to the parent's font descent (FixedAscent / FixedDescent: rounded).
            const float s = child.va.kind == VALIGN_TEXT_TOP ? child.m.ascent - font.ascent : font.descent - child.m.descent;
            child.shift = s; child.m = va_move(child.m, s);
            box.m = va_unite(box.m, child.m);
        }
        box.pending.clear();
    };
    for (size_t i = nodes.size(); i-- > 1;) {
        auto& node = nodes[i];
        auto& parent = nodes[static_cast<size_t>(node.parent)];
        settle_pending(node);
        int64_t raw = 0;
        switch (node.va.kind) {
        case VALIGN_SUB:      raw = va_round_raw(parent.style->font_size) / 5 + 64; break;
        case VALIGN_SUPER:    raw = -(va_round_raw(parent.style->font_size) / 3 + 64); break;
        case VALIGN_LENGTH:   raw = -va_trunc_raw(node.va.value); break;
        case VALIGN_PERCENT:  // the element's own line-height (ComputedLineHeightAsFixed), ValueForLength truncates
            raw = -va_trunc_raw(layout_line_strut(engine, node.element, *node.style) * node.va.value / 100.f); break;
        case VALIGN_MIDDLE:   raw = (va_round_raw(node.m.ascent) - va_round_raw(node.m.descent)) / 2 -
                                    va_round_raw(font_of(parent).x_height / 2.f); break;
        case VALIGN_TEXT_TOP: case VALIGN_TEXT_BOTTOM:
            parent.pending.push_back(static_cast<int>(i));   // resolved when the parent closes
            continue;
        default: break;   // baseline; top / bottom are V1b and behave as baseline here
        }
        node.shift = va_from_raw(raw);
        node.m = va_move(node.m, node.shift);
        parent.m = va_unite(parent.m, node.m);
    }
    settle_pending(nodes[0]);
    for (size_t i = 1; i < nodes.size(); ++i) nodes[i].cum = nodes[static_cast<size_t>(nodes[i].parent)].cum + nodes[i].shift;
    return nodes[0].m;
}

// LH-02b open / pending inline boxes on top of the node tree (replaces inline_strut_state while a valign line model runs).
// An entry is an open or not yet placed marker pair; `node` is its node on the CURRENT line (-1: none yet). Rules (the
// same as inline_strut_state, derived from the LH-02b matrix): a box applies to every line that receives content while it
// is open; a box without content applies to the line that gets the next content, or to the last line when that line has
// content; an open tag at a wrap point goes to the next line.
struct inline_valign_state {
    struct entry { const inline_item_s* item; int parent; int node; bool fresh; bool closed; };
    std::vector<entry> entries;
    std::vector<int> open;      // entry indices, innermost last
    std::vector<int> live;      // entries still needing attention (fresh, or open), ascending
    std::vector<va_node_s> nodes;

    void begin_line(const BoxStyleSnapshot& root_style, aether_node_s* root_element, float strut_ascent, float strut_height) {
        nodes.clear();
        va_node_s root;
        root.kind = va_node_s::kind_e::root;
        root.style = &root_style; root.element = root_element;
        root.m = {strut_ascent, strut_height - strut_ascent};
        nodes.push_back(std::move(root));
    }
    void event(const inline_item_s& item) {
        if (!item.marker_strut) return;   // INL-01a: an edge-only marker pair carries no strut
        if (item.strut_event == inline_item_s::strut_event_e::open) {
            const int index = static_cast<int>(entries.size());
            entries.push_back({&item, open.empty() ? -1 : open.back(), -1, true, false});
            open.push_back(index); live.push_back(index);
        } else if (!open.empty()) {
            entries[static_cast<size_t>(open.back())].closed = true;
            open.pop_back();
        }
    }
    void materialize(const aether_layout_engine_s* engine, int index) {
        auto& e = entries[static_cast<size_t>(index)];
        if (e.parent >= 0 && entries[static_cast<size_t>(e.parent)].node < 0) materialize(engine, e.parent);
        va_node_s node;
        node.parent = e.parent >= 0 ? entries[static_cast<size_t>(e.parent)].node : 0;
        node.style = &e.item->style; node.element = e.item->element;
        const auto strut = engine_measure_text(engine, "", &e.item->style, 0.f, e.item->element);
        node.m = {strut.baseline, strut.height - strut.baseline};
        node.va = e.item->style.valign_style();
        e.node = static_cast<int>(nodes.size());
        e.fresh = false;
        nodes.push_back(std::move(node));
    }
    // Content is placed (text, atom, forced break): give every box that applies a node on this line.
    void apply(const aether_layout_engine_s* engine, bool with_open = true) {
        for (const int index : live) {
            const auto& e = entries[static_cast<size_t>(index)];
            if (e.node < 0 && (e.fresh || (with_open && !e.closed))) materialize(engine, index);
        }
    }
    int leaf_node() const { return open.empty() ? 0 : std::max(0, entries[static_cast<size_t>(open.back())].node); }
    // The line was emitted: boxes that stay open start the next line without a node; fresh ones keep waiting.
    void end_line() {
        size_t kept = 0;
        for (const int index : live) {
            auto& e = entries[static_cast<size_t>(index)];
            if (!e.fresh) e.node = -1;
            if (e.closed && !e.fresh) continue;   // placed and closed: done
            live[kept++] = index;
        }
        live.resize(kept);
    }
};
struct va_leaf_s { int node; float baseline; bool aligned; };

// Width, height and geometry share the same source units and callback slices.
// A collapsible separator waits for the next whole word, so wrapping drops it
// rather than painting trailing whitespace or allowing a break inside a word.
template<class EmitLine>
static float resolve_source_inline_lines(
    const aether_layout_engine_s* engine, const std::pmr::vector<inline_item_s>& items,
    int32_t mode, float available_width, float minimum_line_height, EmitLine emit_line,
    bool final_pass=false,aether_node_s* block_owner=nullptr,float start_x=0,float start_y=0,float strut_ascent=NAN,
    inline_break_note_s* break_note=nullptr)
{
    auto collection = collect_source_units(engine,items,mode,block_owner);
    const auto& units=collection.units;
    auto* output=collection.b2&&final_pass?&collection.provenance:nullptr;
    if(output){output->block_owner=block_owner;output->start_x=start_x;output->start_y=start_y;
        output->available_width=available_width;output->minimum_line_height=minimum_line_height;}
    const bool wrap = aether_white_space_allows_soft_wrap(mode);
    auto* resource=collection.units.get_allocator().resource();
    inline_line_resolver resolver(available_width, minimum_line_height,resource,strut_ascent);
    break_pass_s break_pass;
    std::pmr::vector<measured_inline_fragment> line(resource);
    measured_source_unit pending(resource);
    const inline_source_unit* pending_source = nullptr;
    float total_height = 0.f;
    // LH-02b: struts of the inline boxes carried by marker items (same rules as the hanging resolver).
    inline_strut_state struts;
    const bool use_struts = std::isfinite(strut_ascent);
    auto extend = [&](float a, float d) { resolver.extend(a, d); };
    const auto run_events = [&](const std::pmr::vector<size_t>& events) {
        if (use_struts) for (const size_t index : events) struts.event(engine, items[index]);
    };
    auto close = [&](inline_line_end end) {
        if (!resolver.empty() || end == inline_line_end::forced) {
            // a forced break is content of every open box; a soft wrap applies nothing (an open tag at the
            // wrap point belongs to the next line), the paragraph end applies the boxes already placed
            if (use_struts && end != inline_line_end::soft) struts.apply(extend, end == inline_line_end::forced);
            const auto summary = resolver.close(end);
            emit_line(line, summary, total_height, end,output);
            total_height = checked_inline_sum(total_height, summary.height);
        }
        resolver.reset();
        line.clear();
    };
    auto accept = [&](measured_source_unit& unit, const inline_source_unit* source) {
        for (size_t k = 0; k < unit.fragments.size(); ++k) {
            if (source) run_events(source->fragments[k].strut_events);
            if (use_struts) struts.apply(extend);
            resolver.append(unit.fragments[k].metrics);
            line.push_back(std::move(unit.fragments[k]));
        }
        unit.fragments.clear();
        unit.width = 0.f;
    };
    // P0-06: places one broken unit. The pending separator joins the line with the first piece (or is dropped
    // when the line breaks before anything of the unit fits); b2 rejects break policies, so no provenance here.
    auto split_unit = [&](measured_source_unit& unit, const inline_source_unit& source) {
        const auto drop_pending_and_close = [&]() {
            close(inline_line_end::soft);
            if (pending_source) for (const auto& f : pending_source->fragments) run_events(f.strut_events);
            pending.fragments.clear();
            pending.width = 0.f;
            pending_source = nullptr;
        };
        for (size_t k = 0; k < unit.fragments.size(); ++k) {
            const auto& item = items[unit.fragments[k].item_index];
            const auto place = [&](measured_inline_fragment fragment, bool first_piece) {
                if (!pending.fragments.empty()) { accept(pending, pending_source); }
                pending_source = nullptr;
                if (first_piece) run_events(source.fragments[k].strut_events);
                if (use_struts) struts.apply(extend);
                resolver.append(fragment.metrics);
                line.push_back(std::move(fragment));
            };
            if (!item_break_policy(item).active()) { place(std::move(unit.fragments[k]), true); continue; }
            const auto& whole_fragment = unit.fragments[k];
            const aether::rendering::text::Measurement whole{
                {whole_fragment.metrics.width, whole_fragment.metrics.height, whole_fragment.metrics.baseline},
                whole_fragment.native_text.run};
            split_text_run(engine, item, std::string_view(whole_fragment.text), whole, break_pass,
                [&]() { return line_fit_limit(available_width) - resolver.physical_width() - pending.width; },
                [&]() { return !resolver.empty(); },
                [&](std::string_view text, const aether::rendering::text::Measurement& measured, bool first_piece) {
                    place({whole_fragment.item_index, text,
                        {measured.metrics.width, measured.metrics.height, measured.metrics.baseline, true, false,
                         item.style.white_space}, nullptr, {}, {measured.run, measured.metrics.baseline},
                        whole_fragment.source_first_range, whole_fragment.source_range_count,
                        whole_fragment.source_token, whole_fragment.source_fragment, whole_fragment.source_group, resource},
                        first_piece);
                },
                drop_pending_and_close);
        }
        unit.fragments.clear();
        unit.width = 0.f;
    };
    for (const auto& source : units) {
        if(collection.b2)engine->html_ltr_bridge()->b2_work(B2Work::token_visits,1);
        if (source.kind == inline_source_kind::forced) {
            run_events(source.strut_events);
            if (break_note) { break_note->br = source.break_node; break_note->newline_owner = source.break_node ? nullptr : source.break_owner; }   // INL-01b
            close(inline_line_end::forced);
            if(output){if(!source.break_node||output->lines.empty())throw std::logic_error("B2 forced break without origin/line");
                output->breaks.push_back({source.break_node,output->lines.size()-1});}
            continue;
        }
        auto unit = measure_source_unit(engine, items, source,size_t(&source-units.data()));
        if (wrap && source.kind == inline_source_kind::space) {
            pending = std::move(unit);
            pending_source = &source;
            continue;
        }
        // P0-06: a unit with an active break policy that does not fit the room left is split into pieces.
        // break-all fills the current line (no move to a fresh line first); the emergency policies keep the
        // existing move-to-the-next-line decision and break only what still does not fit an empty line.
        bool policy_active = false, fill_first = false;
        if (wrap && source.kind == inline_source_kind::word) {
            for (size_t k = 0; k < source.fragments.size(); ++k) {
                const auto policy = item_break_policy(items[source.fragments[k].item_index]);
                policy_active |= policy.active();
                if (k == 0) fill_first = policy.all_opportunity;
            }
        }
        const auto overflows = [&]() {
            return resolver.physical_width() + checked_inline_sum(pending.width, unit.width) > line_fit_limit(available_width);
        };
        const bool skip_prebreak = policy_active && fill_first && overflows();
        if (!skip_prebreak && wrap && !pending.fragments.empty() &&
            resolver.needs_break(checked_inline_sum(pending.width, unit.width), true)) {
            close(inline_line_end::soft);
            if(output)for(const auto& f:pending.fragments){
                output->soft_breaks.push_back({f.source_group,output->lines.size()-1,f.native_text.run});
                for(size_t i=0;i<f.source_range_count;++i){
                    auto& r=output->ranges.at(f.source_first_range+i);r.disposition=B2Disposition::soft_break;
                    r.group=b2_no_index;r.line=output->lines.size()-1;
                }
            }
            // the dropped separator still opens/closes its boxes (they wait for the next content)
            if (pending_source) for (const auto& f : pending_source->fragments) run_events(f.strut_events);
            pending.fragments.clear();
            pending.width = 0.f;
        }
        if (policy_active && overflows()) {
            split_unit(unit, source);
            continue;
        }
        accept(pending, pending_source);
        pending_source = nullptr;
        accept(unit, &source);
    }
    if (pending_source && !pending.fragments.empty()) for (const auto& f : pending_source->fragments) run_events(f.strut_events);
    run_events(collection.trailing_strut_events);
    close(inline_line_end::paragraph_end);
    if(output)engine->html_ltr_bridge()->b2_inline_result(*output);
    return total_height;
}

static aether_inline_intrinsic_sizes_s measure_source_intrinsic_sizes(
    const aether_layout_engine_s* engine, const std::pmr::vector<inline_item_s>& items, int32_t mode)
{
    auto collection = collect_source_units(engine,items,mode);
    const auto& units=collection.units;
    aether_inline_intrinsic_sizes_s result{};
    float line_width = 0.f;
    break_pass_s break_pass;
    const bool wrap = aether_white_space_allows_soft_wrap(mode);
    for (const auto& source : units) {
        if(collection.b2)engine->html_ltr_bridge()->b2_work(B2Work::token_visits,1);
        if (source.kind == inline_source_kind::forced) {
            result.max_content = std::max(result.max_content, line_width);
            line_width = 0.f;
            continue;
        }
        const auto unit = measure_source_unit(engine, items, source,size_t(&source-units.data()));
        line_width = checked_inline_sum(line_width, unit.width);
        if (wrap && source.kind == inline_source_kind::word) {
            // P0-06: fragments whose policy lets them break anywhere contribute their widest cluster; runs of
            // other fragments keep their summed width (a documented approximation for mixed units).
            float unit_min = 0.f, run = 0.f;
            for (size_t k = 0; k < unit.fragments.size(); ++k) {
                const auto& fragment = unit.fragments[k];
                const auto& item = items[fragment.item_index];
                if (item_break_policy(item).min_breaks) {
                    unit_min = std::max({unit_min, run, run_widest_cluster(engine, item, fragment.text, fragment.metrics.width, break_pass)});
                    run = 0.f;
                } else run = checked_inline_sum(run, fragment.metrics.width);
            }
            result.min_content = std::max(result.min_content, std::max(unit_min, run));
        }
    }
    result.max_content = std::max(result.max_content, line_width);
    if (!wrap) result.min_content = result.max_content;
    return result;
}

// LH-02: CSS 2.1 10.8.1 baseline of an atomic inline box, as the ascent above its margin-box top.
// Hook for replaced boxes (img, svg, video, canvas, iframe, object): they have no line box of their
// own, so their baseline is the bottom margin edge even when generated children or fallback text
// exist. The engine lays out no such box yet; the first image/svg item overrides this predicate.
static bool is_replaced_inline_box(const aether_layout_box_s* box) {
    return box->is_atomic_control || box->is_initial_canvas;
}
enum class baseline_result_e { none, found, unsupported };
static baseline_result_e box_baseline_y(const aether_layout_engine_s* engine, const aether_layout_box_s* box,
                                        bool first, float& y);
static bool is_scroll_container(const aether_layout_box_s* box) {
    const auto scrolls = [](int32_t o) { return o != AETHER_OVERFLOW_VISIBLE && o != AETHER_OVERFLOW_CLIP; };
    return scrolls(box->style.overflow_x) || scrolls(box->style.overflow_y);
}
// false: the atom has no derivable baseline (unsupported inner display kind): keep top alignment.
static bool atomic_inline_baseline(const aether_layout_engine_s* engine, const aether_layout_box_s* box, float& ascent) {
    const float bottom = box->margin_box.height;
    ascent = bottom;
    // UA-CB: a native checkbox/radio's inline-block baseline edge is its BORDER box (layout_theme.cc AdjustCheckboxStyle /
    // AdjustRadioStyle SetInlineBlockBaselineEdge(kBorderBox)): the bottom margin edge minus the bottom margin. appearance:none
    // is an empty inline-block, whose baseline is the bottom margin edge as for any replaced-like box.
    if (box->checkable_native) {
        ascent = box->border_box.y + box->border_box.height - box->margin_box.y;
        return true;
    }
    // P0-05: a flex container keeps its first-item baseline even when it is a scroll container (measured in
    // Chrome 159: `inline-flex;overflow:hidden` and a block `flex` child with `overflow:hidden`); only block
    // containers fall back to the bottom margin edge.
    if (is_replaced_inline_box(box) || (is_scroll_container(box) && box->style.display != AETHER_DISPLAY_FLEX)) return true;
    float y = 0.f;
    switch (box_baseline_y(engine, box, false, y)) {
    case baseline_result_e::found:
        ascent = y - box->margin_box.y;
        // P0-05b: a flex scroll container (overflow other than visible/clip on either axis) clamps its baseline to its
        // border-box bottom (Chrome 159: `inline-flex;overflow:hidden;height:10px` with a 32px item has baseline 10).
        if (is_scroll_container(box) && box->style.display == AETHER_DISPLAY_FLEX)
            ascent = std::min(ascent, box->border_box.y + box->border_box.height - box->margin_box.y);
        return true;
    case baseline_result_e::none: return true;
    case baseline_result_e::unsupported: return false;
    }
    return false;
}
// Baseline (absolute y) of one in-flow element child. `first` selects the first line box
// (flex items) instead of the last (block containers).
static baseline_result_e element_baseline_y(const aether_layout_engine_s* engine, const aether_layout_box_s* child,
                                            bool first, float& y) {
    if (is_atomic_inline_style(child->style) || child->is_atomic_control || child->is_initial_canvas) {
        float a = 0.f;
        if (!atomic_inline_baseline(engine, child, a)) return baseline_result_e::unsupported;
        y = child->margin_box.y + a - child->inline_baseline_shift;   // V1a: the line baseline, not a shifted atom's own
        return baseline_result_e::found;
    }
    switch (child->style.display) {
    case AETHER_DISPLAY_TABLE: case AETHER_DISPLAY_TABLE_ROW: case AETHER_DISPLAY_TABLE_CELL:
    case AETHER_DISPLAY_TABLE_ROW_GROUP: case AETHER_DISPLAY_TABLE_HEADER_GROUP:
    case AETHER_DISPLAY_TABLE_FOOTER_GROUP: case AETHER_DISPLAY_TABLE_CAPTION:
        return baseline_result_e::unsupported;   // table baselines are not derived: top alignment
    default: break;
    }
    if (is_scroll_container(child) && child->style.display != AETHER_DISPLAY_FLEX) {
        y = child->margin_box.y + child->margin_box.height;   // scroll container: bottom margin edge
        return baseline_result_e::found;
    }
    return box_baseline_y(engine, child, first, y);
}
// First baseline (absolute y) of one in-flow flex/grid item. A flex item that is a scroll container still contributes its
// first baseline (Chrome 159: `inline-flex > span{overflow:hidden;text-overflow:ellipsis;white-space:nowrap}`); the
// bottom-margin-edge rule only applies to the inline-block / atomic box itself. An item without a baseline synthesises it
// from its border box (not the margin box). P0-05b: a scroll-container item clamps its baseline to its border-box bottom.
static baseline_result_e flex_item_baseline_y(const aether_layout_engine_s* engine, const aether_layout_box_s* item, float& y) {
    const bool scroll_item = is_scroll_container(item) && !is_atomic_inline_style(item->style) &&
        !item->is_atomic_control && !item->is_initial_canvas && item->style.display != AETHER_DISPLAY_FLEX &&
        item->style.display != AETHER_DISPLAY_TABLE && item->style.display != AETHER_DISPLAY_TABLE_ROW &&
        item->style.display != AETHER_DISPLAY_TABLE_CELL;
    auto result = scroll_item ? box_baseline_y(engine, item, true, y) : element_baseline_y(engine, item, true, y);
    if (result == baseline_result_e::none) { y = item->border_box.y + item->border_box.height; result = baseline_result_e::found; }
    if (result == baseline_result_e::found && is_scroll_container(item))
        y = std::min(y, item->border_box.y + item->border_box.height);
    return result;
}
// P0-05b: ascent of a flex item's first baseline above its margin-box top; false when no baseline can be derived
// (unsupported inner display kind): the item then keeps start alignment.
bool layout_flex_item_baseline(const aether_layout_engine_s* engine, const aether_layout_box_s* item, float& ascent) {
    float y = 0.f;
    if (item->kind != LAYOUT_BOX_ELEMENT || flex_item_baseline_y(engine, item, y) != baseline_result_e::found) return false;
    ascent = y - item->margin_box.y;
    return std::isfinite(ascent);
}
static baseline_result_e box_baseline_y(const aether_layout_engine_s* engine, const aether_layout_box_s* box,
                                        bool first, float& y) {
    if ((box->style.display == AETHER_DISPLAY_FLEX || box->style.grid) && box->kind == LAYOUT_BOX_ELEMENT) {
        // P0-05b (Chrome 159): a horizontal-tb row flex container whose FIRST line holds baseline-aligned items takes
        // its baseline from the first of them (grid, column and later lines keep the first item).
        if (box->style.display == AETHER_DISPLAY_FLEX && !box->style.grid)
            for (const auto* item : box->children)
                if (item->flex_baseline_item) {
                    const auto picked = flex_item_baseline_y(engine, item, y);
                    if (picked != baseline_result_e::unsupported) return picked;
                    break;
                }
        // Flex container (P0-04: and grid container, whose children are in placement order): the baseline of its first in-flow item (item margin-box top plus the item's own
        // first baseline; an item without one contributes its bottom margin edge).
        for (const auto* item : box->children) {
            if (item->kind == LAYOUT_BOX_TEXT) {
                y = item->content_box.y + layout_fragment_metrics(engine, *item).baseline - item->inline_baseline_shift;
                return baseline_result_e::found;
            }
            if (item->kind != LAYOUT_BOX_ELEMENT || is_out_of_flow(item->style)) continue;
            switch (item->style.display) {
            case AETHER_DISPLAY_NONE: case AETHER_DISPLAY_LINE_BREAK: case AETHER_DISPLAY_CONTENTS: continue;
            default: break;
            }
            return flex_item_baseline_y(engine, item, y);
        }
        return baseline_result_e::none;
    }
    const auto count = static_cast<std::ptrdiff_t>(box->children.size());
    for (std::ptrdiff_t n = 0; n < count; ++n) {
        const auto* child = box->children[static_cast<size_t>(first ? n : count - 1 - n)];
        if (child->kind == LAYOUT_BOX_TEXT) {
            // V1a: a fragment inside a shifted inline box reports the line baseline, not its own shifted one (Blink: baseline of the last line)
            y = child->content_box.y + layout_fragment_metrics(engine, *child).baseline - child->inline_baseline_shift;
            return baseline_result_e::found;
        }
        if (child->kind != LAYOUT_BOX_ELEMENT || is_out_of_flow(child->style)) continue;
        switch (child->style.display) {
        case AETHER_DISPLAY_NONE: case AETHER_DISPLAY_LINE_BREAK: case AETHER_DISPLAY_CONTENTS:
        case AETHER_DISPLAY_INLINE: continue;
        default: break;
        }
        const auto result = element_baseline_y(engine, child, first, y);
        if (result != baseline_result_e::none) return result;   // an empty block child is skipped
    }
    return baseline_result_e::none;
}
// T3a: first baseline (absolute y) of a table cell's in-flow content, false when there is no line box (a nested table as first
// child is `unsupported` and falls back too: the caller then uses the end content edge of the cell, FinalizeTableCellLayout).
bool layout_table_cell_first_baseline(const aether_layout_engine_s* engine, const aether_layout_box_s* cell, float& y) {
    return box_baseline_y(engine, cell, true, y) == baseline_result_e::found && std::isfinite(y);
}

// P0-05: used border-box width of an atomic inline box with `width:auto` (CSS Sizing 3 fit-content, the shrink-to-fit
// of CSS 2.1 10.3.9): min(max-content, max(min-content, available - margins)). NAN when the box sizes itself
// (own width, intrinsic keyword, opaque control, canvas). The result is passed to layout_element as a forced
// border width, so min-width/max-width and the padding/border floor are still applied there.
float atomic_inline_fit_width(const aether_layout_engine_s* engine, const StyleLookup* styles,
                              aether_node_s* element, float available_width, aether_layout_result_s* result) {
    if (!std::isfinite(available_width) || is_opaque_single_line_control(element) || initial_canvas_for(engine, element)) return NAN;
    const auto style = get_style(styles, element);
    const auto measures = layout_measures(styles, element);
    if (measures && measures->intrinsic_keyword("width") != aether::css::intrinsic_size_keyword::none) return NAN;
    if (std::isfinite(resolve(engine, style.width, available_width, style))) return NAN;
    const auto padding = resolve_padding_edges(engine, style.padding, available_width, style);
    const auto border = resolve_border_edges(engine, style, available_width);
    const auto margin = resolve_margin_edges(engine, style.margin, available_width, style);
    const auto raw = measure_intrinsic_widths(engine, styles, element, style, padding, border, available_width, result, {true, true});
    return std::max(raw.min_content, std::min(raw.max_content, std::max(0.f, available_width - aether_thicknessf_horizontal(margin))));
}

// SCROLL-GUTTER: an atomic inline box (inline-block, ...) is sized shrink-to-fit by the caller before its layout. When its
// layout adds a scrollbar the intrinsic widths change (they include the bars that exist now), so the box is laid out
// again with the converged width (Blink block_node.cc:590-604 compares the inline size and bars before and after).
static aether_layout_box_s* layout_atomic_inline_box(const aether_layout_engine_s* engine, const StyleLookup* styles,
    aether_node_s* element, aether_rectf containing_block, percentage_height_s containing_height, float y,
    float available_width, aether_layout_result_s* result)
{
    const float fit = atomic_inline_fit_width(engine, styles, element, available_width, result);
    const bool classic = engine->scrollbar_classic && std::isfinite(fit);
    const float before = classic ? layout_scrollbar_horizontal_reserve(engine, result, element, get_style(styles, element)) : 0.f;
    auto* box = layout_element(engine, styles, element, containing_block, containing_height, y, false,
        std::isfinite(fit) ? fit : 0.f, std::isfinite(fit), 0, forced_height_kind_e::none, true, result);
    if (classic && std::fabs(layout_scrollbar_horizontal_reserve(engine, result, element, get_style(styles, element)) - before) > .001f) {
        const float converged = atomic_inline_fit_width(engine, styles, element, available_width, result);
        if (std::isfinite(converged) && std::fabs(converged - fit) > .001f) {
            result->discard_box_tree(box);
            box = layout_element(engine, styles, element, containing_block, containing_height, y, false,
                converged, true, 0, forced_height_kind_e::none, true, result);
        }
    }
    return box;
}

// Shared streaming adapter for height measurement and final geometry. It only
// buffers the current line and the next indivisible unit. Token strings stay
// individual, and immutable item indexes survive every vector reallocation.
// Every first measurement occurs in source order; closing a line never measures.
template<class MeasureAtomic, class EmitLine>
static float resolve_hanging_inline_lines(
    const aether_layout_engine_s* engine, const std::pmr::vector<inline_item_s>& items,
    float available_width, float minimum_line_height,
    MeasureAtomic measure_atomic, EmitLine emit_line, float strut_ascent = NAN, inline_break_note_s* break_note = nullptr)
{
    inline_line_resolver resolver(available_width, minimum_line_height, std::pmr::get_default_resource(), strut_ascent);
    inline_strut_state struts;
    const bool use_struts = std::isfinite(strut_ascent);
    auto extend = [&](float a, float d) { resolver.extend(a, d); };
    std::pmr::vector<measured_inline_fragment> line, unit;
    break_pass_s break_pass;
    float total_height = 0.f, unit_width = 0.f;
    bool previous_collapsible = false;
    bool opportunity = false, preserved_opportunity = false;
    bool unit_can_wrap = false;
    auto close = [&](inline_line_end end) {
        if (!resolver.empty() || end == inline_line_end::forced) {
            if (use_struts) struts.apply(extend, end == inline_line_end::forced);   // a forced break is content of every open box
            const auto summary = resolver.close(end);
            emit_line(line, summary, total_height, end);
            total_height += summary.height;
            if (!std::isfinite(total_height)) throw std::overflow_error("Non-finite inline height");
        }
        resolver.reset(); line.clear();
        opportunity = preserved_opportunity = false;
    };
    auto accept = [&](measured_inline_fragment fragment) {
        if (use_struts) struts.apply(extend);
        resolver.append(fragment.metrics);
        line.push_back(std::move(fragment));
    };
    // P0-06: pieces of an unbreakable unit that does not fit. The spaces before the unit are already on the line.
    auto split_unit = [&]() {
        const auto line_break = [&]() { close(inline_line_end::soft); };
        for (auto& fragment : unit) {
            const auto& item = items[fragment.item_index];
            if (!item_break_policy(item).active() || !aether_white_space_allows_soft_wrap(item.style.white_space)) {
                accept(std::move(fragment));
                continue;
            }
            const aether::rendering::text::Measurement whole{
                {fragment.metrics.width, fragment.metrics.height, fragment.metrics.baseline}, fragment.native_text.run};
            const std::string text(fragment.text);
            split_text_run(engine, item, text, whole, break_pass,
                [&]() { return line_fit_limit(available_width) - resolver.physical_width(); },
                [&]() { return !resolver.empty(); },
                [&](std::string_view piece, const aether::rendering::text::Measurement& measured, bool) {
                    accept(measured_inline_fragment{fragment.item_index, piece,
                        {measured.metrics.width, measured.metrics.height, measured.metrics.baseline, true, false,
                         item.style.white_space}, nullptr, {}, {measured.run, measured.metrics.baseline}});
                },
                line_break);
        }
    };
    // P0-06b: a unit with line-break opportunities (`-`, `?`, CJK, ...) that does not fit is cut at its atoms. The
    // opportunities are computed over the concatenated unit text (context crosses item boundaries).
    auto split_unit_atoms = [&](const std::vector<uint32_t>& opportunities) {
        std::vector<std::string> texts;
        texts.reserve(unit.size());
        for (const auto& fragment : unit) texts.emplace_back(fragment.text);
        std::vector<text_part_s> parts;
        parts.reserve(unit.size());
        for (size_t k = 0; k < unit.size(); ++k) {
            const auto& fragment = unit[k];
            parts.push_back({&items[fragment.item_index], texts[k],
                {{fragment.metrics.width, fragment.metrics.height, fragment.metrics.baseline}, fragment.native_text.run}});
        }
        split_atom_run(engine, std::span<const text_part_s>(parts), opportunities, item_break_policy(*parts.front().item).emergency, break_pass,
            [&]() { return line_fit_limit(available_width) - resolver.physical_width(); },
            [&]() { return !resolver.empty(); },
            [&](size_t part, std::string_view piece, const aether::rendering::text::Measurement& measured) {
                const auto& item = *parts[part].item;
                accept(measured_inline_fragment{unit[part].item_index, piece,
                    {measured.metrics.width, measured.metrics.height, measured.metrics.baseline, true, false,
                     item.style.white_space}, nullptr, {}, {measured.run, measured.metrics.baseline}});
            },
            [&]() { close(inline_line_end::soft); });
    };
    auto flush_unit = [&]() {
        if (unit.empty()) return;
        bool policy_active = false, fill_first = false;
        for (size_t index = 0; unit_can_wrap && index < unit.size(); ++index) {
            const auto& item = items[unit[index].item_index];
            const auto policy = item_break_policy(item);
            policy_active |= policy.active() && aether_white_space_allows_soft_wrap(item.style.white_space);
            if (index == 0) fill_first = policy.all_opportunity;
        }
        const auto overflows = [&]() { return resolver.physical_width() + unit_width > line_fit_limit(available_width); };
        const bool opportunity_here = opportunity && (preserved_opportunity || unit_can_wrap);
        std::vector<uint32_t> atom_opportunities;
        if (unit_can_wrap && !(policy_active && fill_first) && overflows()) {
            bool wraps = true;
            std::string joined;
            for (const auto& fragment : unit) {
                wraps = wraps && aether_white_space_allows_soft_wrap(items[fragment.item_index].style.white_space);
                joined.append(fragment.text);
            }
            if (wraps) lbk::opportunities(joined, {item_break_policy(items[unit.front().item_index]).keep_all}, atom_opportunities);
        }
        if (!(policy_active && fill_first && overflows()) && atom_opportunities.empty() && resolver.needs_break(unit_width, opportunity_here))
            close(inline_line_end::soft);
        if (!atom_opportunities.empty()) split_unit_atoms(atom_opportunities);
        else if (policy_active && overflows()) split_unit();
        else for (auto& fragment : unit) accept(std::move(fragment));
        unit.clear(); unit_width = 0.f;
        opportunity = preserved_opportunity = false;
    };
    for (size_t item_index = 0; item_index < items.size(); ++item_index) {
        const auto& item = items[item_index];
        if (inline_item_skipped(engine, item)) continue;
        if (item.strut_event != inline_item_s::strut_event_e::none) {
            if (use_struts) struts.event(engine, item);
            continue;
        }
        if (item.is_line_break) {
            flush_unit();
            if (break_note) break_note->br = item.element;   // INL-01b
            close(inline_line_end::forced); previous_collapsible = false;
            continue;
        }
        if (item.is_atomic) {
            flush_unit();
            // The operation is performed once at its source position. Emission
            // translates the already-built atom if its complete width must wrap.
            auto fragment = measure_atomic(item_index, total_height);
            if (resolver.needs_break(fragment.metrics.width, true)) close(inline_line_end::soft);
            accept(std::move(fragment));
            opportunity = true; preserved_opportunity = false;
            previous_collapsible = false;
            continue;
        }
        for (const auto& token : aether_tokenize_inline_text(item.text, item.style.white_space)) {
            if (token.kind == aether_inline_text_token_kind_e::forced_break) {
                flush_unit();
                if (break_note) break_note->newline_owner = item.element;   // INL-01b
                close(inline_line_end::forced); previous_collapsible = false;
                continue;
            }
            const bool collapsible = token.kind == aether_inline_text_token_kind_e::collapsible_space;
            const bool whitespace = token.kind != aether_inline_text_token_kind_e::word;
            const bool wrap = aether_white_space_allows_soft_wrap(item.style.white_space);
            if (whitespace && wrap) flush_unit();
            if (collapsible && (previous_collapsible || (resolver.empty() && unit.empty()))) continue;
            const auto measured = engine_measure_text_transport(engine, token.text.c_str(), &item.style, 0.f, item.element);
            const auto metrics = measured.metrics;
            measured_inline_fragment fragment{item_index, token.text,
                {metrics.width, metrics.height, metrics.baseline, true, whitespace, item.style.white_space}, nullptr, {}, {measured.run, metrics.baseline}};
            if (whitespace && wrap) {
                // A preserved trailing group never wraps due to its own width.
                accept(std::move(fragment));
                opportunity = true;
                preserved_opportunity |= item.style.white_space == AETHER_WHITE_SPACE_PRE_WRAP;
            } else {
                if (unit.empty()) unit_can_wrap = wrap;
                unit_width += metrics.width;
                if (!std::isfinite(unit_width)) throw std::overflow_error("Non-finite inline unit");
                unit.push_back(std::move(fragment));
            }
            previous_collapsible = collapsible;
        }
    }
    flush_unit(); close(inline_line_end::paragraph_end);
    return total_height;
}

// ── P0-07 text-overflow: ellipsis ───────────────────────────────────────────────────────────────────────────
// A post-pass over the boxes of ONE finished line (all three line builders end in it). Pure geometry over the boxes
// already built plus fit_prefix and one host measure of U+2026 (lazy: lines that fit make no extra host call).
// Cut boxes stay in `children` with their real geometry (scrollable extent, enumeration) but carry
// `ellipsis_hidden`; a text box "…" in the container's style is inserted after the last kept box.
struct ellipsis_pass_s {
    bool measured = false;
    aether::rendering::text::Measurement ellipsis{};
    tb::break_budget budget;
};
// Float noise / per-token vs whole-run sums of shrink-to-fit boxes must not produce an ellipsis (equality fits).
static constexpr float ellipsis_tolerance = 0.01f;

static bool text_overflow_applies(const aether_layout_engine_s* engine, const BoxStyleSnapshot& parent_style,
                                  float available_width) {
    // direction:rtl is skipped (no RTL inline layout: the ellipsis would belong at the inline-start edge).
    return parent_style.text_overflow() == 1 && layout_box_clips(parent_style) && !parent_style.direction_rtl() && !engine->html_ltr_bridge() &&
        std::isfinite(available_width);
}
static bool is_space_only_text(const aether_layout_box_s* box) {
    if (!box || box->kind != LAYOUT_BOX_TEXT || box->text.empty()) return false;
    return std::all_of(box->text.begin(), box->text.end(), [](char c) { return c == ' ' || c == '\t'; });
}
// Trailing collapsible spaces and the hanging spaces of pre-wrap take no part in the overflow test (Chrome);
// `pre` spaces do count.
static bool is_hanging_space_box(const aether_layout_box_s* box) {
    return is_space_only_text(box) && box->style.white_space != AETHER_WHITE_SPACE_PRE;
}

static int apply_text_overflow_line(const aether_layout_engine_s* engine, aether_layout_result_s* result,
    aether_layout_box_s* parent_box, const BoxStyleSnapshot& parent_style, int first, int end,
    float limit_x, float line_top, float ascent, ellipsis_pass_s& pass)
{
    auto& kids = parent_box->children;
    if (first < 0 || end > static_cast<int>(kids.size()) || first >= end) return 0;
    int last = end - 1;
    while (last >= first && is_hanging_space_box(kids[last])) --last;
    if (last < first) return 0;
    const auto right_of = [](const aether_layout_box_s* box) { return box->margin_box.x + box->margin_box.width; };
    float extent = -std::numeric_limits<float>::infinity();
    for (int i = first; i <= last; ++i) extent = std::max(extent, right_of(kids[i]));
    if (!(extent > line_fit_limit(limit_x))) return 0;   // LAYOUT-FIT-EPS: same 1/64 slack as soft wrapping; the cut positions below keep ellipsis_tolerance

    if (!pass.measured) {
        pass.ellipsis = engine_measure_text_transport(engine, "\xE2\x80\xA6", &parent_style, 0.f, parent_box->element);
        pass.measured = true;
    }
    const auto ellipsis = pass.ellipsis.metrics;
    const float space = limit_x - ellipsis.width;
    int cut = -1;
    for (int i = first; i <= last; ++i)
        if (right_of(kids[i]) > space + ellipsis_tolerance) { cut = i; break; }
    if (cut < 0) return 0;

    auto* cut_box = kids[cut];
    int kept_end = cut;                 // exclusive end of the fully kept boxes
    float ellipsis_x = cut_box->margin_box.x;
    if (cut_box->kind == LAYOUT_BOX_TEXT && !is_space_only_text(cut_box)) {
        std::vector<uint32_t> ends;
        tb::cluster_ends(cut_box->text, ends);
        if (!ends.empty()) {
            const float original_x = cut_box->content_box.x, original_width = cut_box->content_box.width;
            const float average = original_width / static_cast<float>(ends.size());
            const auto measure = [&](std::string_view piece) {
                const std::string owned(piece);
                return engine_measure_text_transport(engine, owned.c_str(), &cut_box->style, 0.f, cut_box->element).metrics.width;
            };
            auto fit = tb::fit_prefix(measure, cut_box->text, std::span<const uint32_t>(ends), 0,
                                      space + ellipsis_tolerance - original_x, average, &pass.budget);
            if (fit.clusters == 0 && cut == first) {
                // The first cluster of a line is always kept; the ellipsis follows it and is clipped by the box.
                fit.clusters = 1;
                fit.width = pass.budget.take_call() ? measure(std::string_view(cut_box->text).substr(0, ends[0])) : average;
            }
            if (fit.clusters >= ends.size()) {
                kept_end = cut + 1;
                ellipsis_x = right_of(cut_box);
            } else if (fit.clusters > 0) {
                cut_box->text.resize(ends[fit.clusters - 1]);
                cut_box->native_text = {};
                if (!cut_box->scroll_proxy.valid)
                    cut_box->scroll_proxy = {double(original_x), double(original_x) + original_width, original_x, true};
                cut_box->content_box.width = fit.width;
                cut_box->padding_box.width = cut_box->border_box.width = cut_box->margin_box.width = fit.width;
                kept_end = cut + 1;
                ellipsis_x = original_x + fit.width;
            }
        }
    } else if (cut == first) {
        kept_end = cut + 1;
        ellipsis_x = right_of(cut_box);
    }

    auto* box = result->create_box();
    box->kind = LAYOUT_BOX_TEXT;
    box->element = parent_box->element;
    box->style = parent_style;
    box->presentation_owner = parent_box->element ? parent_box->element->anonymous_flex_owner : nullptr;
    box->text = "\xE2\x80\xA6";
    box->content_box = {ellipsis_x, line_top + std::max(0.f, ascent - ellipsis.baseline), ellipsis.width, ellipsis.height};
    box->padding_box = box->border_box = box->margin_box = box->content_box;
    if (kept_end > first) box->inline_line_top = kids[kept_end - 1]->inline_line_top;
    else if (cut < end) box->inline_line_top = kids[cut]->inline_line_top;
    for (int i = kept_end; i < end; ++i) kids[i]->ellipsis_hidden = true;
    kids.insert(kids.begin() + kept_end, box);
    if (result->records_boxes) result->paint_order.push_back(box);
    return 1;
}

// ── INL-01b: inline box fragments (one record per element and line, stored relative to an anchor leaf box) ───────
// Blink: Element::getBoundingClientRect folds RectF::Union over the quads of the element (core/dom/element.cc:3642-3668,
// ui/gfx/geometry/rect_f.cc:135-144), the quads of a LayoutInline are the box fragments of its lines
// (layout/layout_inline.cc:404-475 CollectLineBoxRects). A box fragment exists for an inline box that "should create a box
// fragment" (layout_inline.cc:182-217 ComputeInitialShouldCreateBoxFragment, inline_items_builder.cc:250-280
// ShouldCreateBoxFragmentForChild, :1285-1312 atomic child, :1655-1700 empty box); its rectangle is the font content box of
// ITS font (inline_box_state.cc:527-583 AddBoxFragmentPlaceholder: rounded ascent / descent, never the line-height) widened
// by its vertical border + padding, horizontally the span of its first and last leaf widened by its own and the nested boxes'
// margin / border / padding (inline_box_state.cc:905-985, ComputeInlinePositions). A culled box (no fragment) takes the union
// of its children (InlineCursor::MoveToIncludingCulledInline, inline/inline_cursor.cc:1746). Text items are font boxes too:
// text_top = -ascent, text_height = LineHeight() are set before AddLeading (inline_box_state.cc:142-190), a control item
// (<br>) takes the enclosing box's text_top / text_height with a zero inline size (logical_line_builder.cc:240-275, 440-452).
// The line-trailing collapsible space is emptied (inline/line_breaker.cc:2650-2700 RemoveTrailingCollapsibleSpace).
//
// What is NOT ported (documented, no fragment is invented): empty boxes without any leaf (inline_items_builder.cc:1676-1700),
// relative positioning of plain inline text (the engine does not shift it either), an element that contains a block child
// (the anonymous block quad is part of Blink's rectangle; nothing is published for it), outline / anchor / paint-layer /
// containment / text-box-trim reasons for a box fragment, RTL, first-line style, per-ITEM rects of a culled box (getClientRects
// of a culled box has one rect per item; the union per line is identical), box-decoration-break: clone.
// INL-01b: the opt-in (AETHER_TEXT_MEASURE_INLINE_FRAGMENTS on top of the Chrome line model) and a published result.
static bool inline_fragments_enabled(const aether_layout_engine_s* engine, const aether_layout_result_s* result) {
    return result && result->records_boxes && layout_baseline_model(engine) &&
        (engine->text_measure_options & AETHER_TEXT_MEASURE_INLINE_FRAGMENTS) != 0;
}
struct inline_line_record_s {
    std::vector<aether_layout_box_s*> leaves;   // the boxes of the line (text and atomic boxes), in order
    // inline extent {x0, x1} of every leaf as the line was laid out: text-overflow cuts the text of the boxes later (the box keeps only the
    // fitting prefix) while Blink's rectangle still covers the whole text (the clip is paint only)
    std::vector<std::pair<float, float>> extents;
    float baseline = 0.f;                       // absolute y of the line baseline (the single baseline source of the line)
    float start_x = 0.f;                        // x where an empty line starts (a line that only holds a <br>)
    aether_node_s* br = nullptr;                // the <br> element that ended the line (a control item without a box)
    aether_node_s* newline_owner = nullptr;     // the element whose preserved newline ended the line
    std::vector<std::pair<const aether_node_s*, float>> shifts;   // V1a: baseline offset of the boxes open on this line
};
static void inline_record_extents(inline_line_record_s& line) {
    line.extents.clear();
    for (const auto* box : line.leaves) {
        if (box->kind == LAYOUT_BOX_TEXT) line.extents.emplace_back(box->content_box.x, box->content_box.x + box->content_box.width);
        else { const auto margin = normal_flow_margin_box(box); line.extents.emplace_back(margin.x, margin.x + margin.width); }
    }
}
struct inline_fragment_recorder_s {
    bool on = false;
    std::vector<inline_line_record_s> lines;
    inline_break_note_s pending;                // set right before a forced break (a <br> element or a preserved newline)
};

namespace {
struct ifrag_leaf_s {
    aether_node_s* owner = nullptr;
    std::vector<aether_node_s*> chain;   // enclosing flattened inline elements, outermost first (br: the parents of the br)
    float x0 = 0.f, x1 = 0.f;            // inline slot: border box of a text box, margin box of an atomic box
    float y = 0.f, h = 0.f;              // the rectangle a culled parent unites (font box)
    bool br = false, nl = false, atom = false, dropped = false;
    const aether_layout_box_s* box = nullptr;
};
struct ifrag_info_s {
    BoxStyleSnapshot style;
    layout_font_metrics_s font;
    aether_thicknessf margin{}, border{}, padding{};
    bool margin_may = false, own_boxed = false, valign_set = false;
    int8_t has_block = -1, boxed = -1;
};
struct ifrag_node_s {
    aether_node_s* element = nullptr;
    int parent = -1;
    std::vector<std::pair<bool, int>> kids;   // (is_leaf, index): children in document order
    int first = -1, last = -1;                // first / last valid leaf on the line
    bool has_rect = false;
    aether_rectf rect{};
    aether_thicknessf border{}, padding{};
    bool boxed = false;
};
// gfx::RectF::Union (rect_f.cc:135-144): an empty rectangle (zero width OR height) is replaced by the other one.
struct ifrag_rect_s {
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
    bool empty() const { return w == 0.f || h == 0.f; }
    void unite(const ifrag_rect_s& r) {
        if (empty()) { *this = r; return; }
        if (r.empty()) return;
        const float nx = std::min(x, r.x), ny = std::min(y, r.y);
        const float nr = std::max(x + w, r.x + r.w), nb = std::max(y + h, r.y + r.h);
        x = nx; y = ny; w = nr - nx; h = nb - ny;
    }
};
}

static bool ifrag_length_may_be_nonzero(aether_css_length v) {
    return v.unit == AETHER_CSS_UNIT_AUTO || v.value != 0.f || v.linear_percent != 0.f || v.linear_em != 0.f ||
           v.linear_rem != 0.f || v.linear_vw != 0.f || v.linear_vh != 0.f;
}

class inline_fragment_builder_s {
public:
    inline_fragment_builder_s(const aether_layout_engine_s* engine, const StyleLookup* styles, aether_layout_result_s* result,
                              aether_layout_box_s* root, const BoxStyleSnapshot& root_style, float reference)
        : engine_(engine), styles_(styles), result_(result), root_(root), root_style_(root_style), reference_(reference) {}

    void build(const std::vector<inline_line_record_s>& lines) {
        if (lines.empty()) return;
        std::vector<std::vector<ifrag_leaf_s>> all(lines.size());
        for (size_t k = 0; k < lines.size(); ++k) collect_leaves(lines[k], all[k]);
        // Run anchor: the first text box of the run (never moved on its own), else the first atomic box, else the block.
        const aether_layout_box_s* anchor = nullptr;
        bool anchor_is_leaf = true;
        for (const auto& line : lines) for (const auto* box : line.leaves) if (box->kind == LAYOUT_BOX_TEXT) { anchor = box; break; }
        if (!anchor) for (const auto& line : lines) if (!line.leaves.empty()) { anchor = line.leaves.front(); break; }
        if (!anchor) { anchor = root_; anchor_is_leaf = false; }
        anchor_ = anchor; anchor_is_leaf_ = anchor_is_leaf;
        // first leaf = the first leaf that stays on its line: an open tag followed only by the collapsible space at the end of a line is
        // rewound to the next line (line_breaker.cc:2627-2660 RewindTrailingOpenTags, :4116 HandleOpenTag). last leaf = over ALL leaves,
        // the dropped space included: the close tag stays behind it on that line (:4169 HandleCloseTag).
        for (size_t k = 0; k < all.size(); ++k)
            for (size_t i = 0; i < all[k].size(); ++i)
                for (auto* el : all[k][i].chain) {
                    auto& span = span_[el];
                    if (!span.seen && !all[k][i].dropped) { span.seen = true; span.first_line = k; span.first_leaf = i; }
                    span.last_line = k; span.last_leaf = i;
                }
        for (size_t k = 0; k < lines.size(); ++k) {
            place_break(lines[k], all, k);
            build_line(lines[k], all[k], k);

        }
    }

private:
    struct span_s { bool seen = false; size_t first_line = 0, first_leaf = 0, last_line = 0, last_leaf = 0; };
    const aether_layout_engine_s* engine_;
    const StyleLookup* styles_;
    aether_layout_result_s* result_;
    aether_layout_box_s* root_;
    const BoxStyleSnapshot& root_style_;
    float reference_;
    const aether_layout_box_s* anchor_ = nullptr;
    bool anchor_is_leaf_ = true;
    std::unordered_map<const aether_node_s*, ifrag_info_s> info_;
    std::unordered_map<const aether_node_s*, span_s> span_;

    layout_font_metrics_s font_of(const BoxStyleSnapshot& style, aether_node_s* node) {
        if (!(style.font_size > 0.f)) return {};
        return layout_font_metrics(engine_, style, node);
    }
    ifrag_info_s& info(aether_node_s* el) {
        auto found = info_.find(el);
        if (found != info_.end()) return found->second;
        ifrag_info_s in;
        in.style = get_style(styles_, el);
        in.font = font_of(in.style, el);
        in.margin = resolve_margin_edges(engine_, in.style.margin, reference_, in.style);
        in.border = resolve_border_edges(engine_, in.style, reference_);
        in.padding = resolve_padding_edges(engine_, in.style.padding, reference_, in.style);
        const auto& s = in.style;
        in.margin_may = ifrag_length_may_be_nonzero(s.margin.left) || ifrag_length_may_be_nonzero(s.margin.right) ||
                        ifrag_length_may_be_nonzero(s.margin.top) || ifrag_length_may_be_nonzero(s.margin.bottom);
        const bool padding_may = ifrag_length_may_be_nonzero(s.padding.left) || ifrag_length_may_be_nonzero(s.padding.right) ||
                                 ifrag_length_may_be_nonzero(s.padding.top) || ifrag_length_may_be_nonzero(s.padding.bottom);
        // ComputedStyle::HasBoxDecorationBackground: background, border, box-shadow (appearance does not apply to spans)
        const bool border = in.border.left > 0.f || in.border.top > 0.f || in.border.right > 0.f || in.border.bottom > 0.f;
        const auto view = in.style.view();
        const bool decoration = s.background_color.a > 0.f || !view.background_layers().empty() || !view.box_shadows().empty() || border;
        in.own_boxed = decoration || padding_may || in.margin_may;
        in.valign_set = s.valign_style().kind != VALIGN_BASELINE;
        return info_.emplace(el, std::move(in)).first->second;
    }
    static bool flattened_inline(const BoxStyleSnapshot& s) {
        return s.display == AETHER_DISPLAY_INLINE && !is_out_of_flow(s);
    }
    bool is_atomic_child(aether_node_s* el, const BoxStyleSnapshot& s) const {
        return initial_canvas_for(engine_, el) || is_opaque_single_line_control(el) || is_atomic_inline_style(s);
    }
    // The element has a block-level descendant reachable through flattened inline boxes: Blink's rectangle then contains the
    // anonymous block quads; nothing is published for it.
    bool has_block(aether_node_s* el) {
        auto& in = info(el);
        if (in.has_block >= 0) return in.has_block != 0;
        in.has_block = 0;
        for (auto* child : el->children) {
            if (child->type != AETHER_NODE_ELEMENT) continue;
            const auto cs = get_style(styles_, child);
            if (cs.display == AETHER_DISPLAY_NONE || is_out_of_flow(cs)) continue;
            if (is_block_level_style(cs)) { info(el).has_block = 1; return true; }
            if (cs.display == AETHER_DISPLAY_LINE_BREAK || is_atomic_child(child, cs)) continue;
            if (has_block(child)) { info(el).has_block = 1; return true; }
        }
        return false;
    }
    // BoxInfo::ShouldCreateBoxFragmentForChild (inline_items_builder.cc:250-280): the parent is boxed for a DIRECT child with a
    // margin, a non-baseline vertical-align, or a different rounded font height; a direct atomic child (:1285-1312) boxes it too.
    bool boxed(aether_node_s* el) {
        auto& in = info(el);
        if (in.boxed >= 0) return in.boxed != 0;
        bool result = in.own_boxed;
        for (auto* child : el->children) {
            if (result) break;
            if (child->type != AETHER_NODE_ELEMENT) continue;
            const auto cs = get_style(styles_, child);
            if (cs.display == AETHER_DISPLAY_NONE || is_out_of_flow(cs) || cs.display == AETHER_DISPLAY_LINE_BREAK) continue;
            if (is_atomic_child(child, cs)) { result = true; break; }
            if (!flattened_inline(cs)) continue;
            auto& ci = info(child);
            if (ci.margin_may || ci.valign_set || ci.font.ascent != info(el).font.ascent || ci.font.descent != info(el).font.descent)
                result = true;
        }
        info(el).boxed = result ? 1 : 0;
        return result;
    }
    // Enclosing flattened inline elements of `from`, outermost first. Stops at the block that owns the run.
    std::vector<aether_node_s*> chain_of(aether_node_s* from) {
        std::vector<aether_node_s*> chain;
        for (aether_node_s* n = from; n && n != root_->element; n = n->parent) {
            if (n->type != AETHER_NODE_ELEMENT) continue;
            if (!flattened_inline(info(n).style)) break;
            chain.push_back(n);
        }
        std::reverse(chain.begin(), chain.end());
        return chain;
    }
    static bool collapsible_space_only(const aether_layout_box_s* box) {
        if (box->kind != LAYOUT_BOX_TEXT || box->text.empty() || aether_white_space_preserves_spaces(box->style.white_space)) return false;
        for (const char c : box->text) if (c != ' ' && c != '\t' && c != '\n' && c != '\r') return false;
        return true;
    }
    float cum_of(const inline_line_record_s& line, aether_node_s* el) {
        for (aether_node_s* n = el; n && n != root_->element; n = n->parent)
            for (const auto& shift : line.shifts) if (shift.first == n) return shift.second;
        return 0.f;
    }
    void collect_leaves(const inline_line_record_s& line, std::vector<ifrag_leaf_s>& out) {
        for (size_t index = 0; index < line.leaves.size(); ++index) {
            auto* box = line.leaves[index];
            if (!box->element) continue;
            ifrag_leaf_s leaf;
            leaf.box = box;
            leaf.owner = box->element;
            if (box->kind == LAYOUT_BOX_TEXT) {
                leaf.chain = chain_of(box->element);
                leaf.x0 = line.extents[index].first; leaf.x1 = line.extents[index].second;
                const auto font = font_of(box->style, box->element);
                leaf.y = line.baseline + cum_of(line, box->element) - font.ascent;
                leaf.h = font.ascent + font.descent;
            } else {
                leaf.atom = true;
                leaf.chain = chain_of(box->element->parent);
                const auto margin = normal_flow_margin_box(box);
                leaf.x0 = line.extents[index].first; leaf.x1 = line.extents[index].second;
                leaf.y = margin.y; leaf.h = margin.height;
            }
            out.push_back(std::move(leaf));
        }
        // RemoveTrailingCollapsibleSpace: the LAST item of the line, when it is a collapsible space, takes no room.
        if (!out.empty() && collapsible_space_only(out.back().box)) out.back().dropped = true;
        if (line.br) {
            ifrag_leaf_s leaf;
            leaf.br = true; leaf.owner = line.br;
            leaf.chain = chain_of(line.br->parent);
            out.push_back(std::move(leaf));
        } else if (line.newline_owner) {
            ifrag_leaf_s leaf;
            leaf.nl = true; leaf.owner = line.newline_owner;
            leaf.chain = chain_of(line.newline_owner);
            out.push_back(std::move(leaf));
        }
    }
    float mbp_left(const ifrag_info_s& in) const { return in.margin.left + in.border.left + in.padding.left; }
    float mbp_right(const ifrag_info_s& in) const { return in.margin.right + in.border.right + in.padding.right; }
    // Position and rectangle of the control item: after the last visible content of the line (logical_line_builder.cc:449
    // control items take the enclosing box's text_top / text_height, inline size 0).
    void place_break(const inline_line_record_s& line, std::vector<std::vector<ifrag_leaf_s>>& all, size_t k) {
        auto& leaves = all[k];
        if (leaves.empty() || !(leaves.back().br || leaves.back().nl)) return;
        auto& br = leaves.back();
        float x = line.start_x;
        const ifrag_leaf_s* last = nullptr;
        for (size_t i = 0; i + 1 < leaves.size(); ++i) if (!leaves[i].dropped) last = &leaves[i];
        if (last) {
            x = last->x1;
            // boxes that close between the last content and the break contribute their end edge
            for (auto* el : last->chain) {
                if (std::find(br.chain.begin(), br.chain.end(), el) != br.chain.end()) continue;
                if (boxed(el) && !has_block(el)) x += mbp_right(info(el));
            }
        }
        // boxes that open with the break contribute their start edge (a forced break keeps it: line_breaker.cc:2658)
        const size_t br_index = leaves.size() - 1;
        for (auto* el : br.chain) {
            const auto& sp = span_[el];
            if (sp.first_line == k && sp.first_leaf == br_index && boxed(el) && !has_block(el)) x += mbp_left(info(el));
        }
        br.x0 = br.x1 = x;
        // the enclosing box of a <br> is its parent; a preserved newline sits in the box that owns the text
        aether_node_s* parent = line.br ? line.br->parent : line.newline_owner;
        layout_font_metrics_s font;
        if (parent && parent != root_->element) font = info(parent).font;
        else font = font_of(root_style_, root_->element);
        br.y = line.baseline + (parent ? cum_of(line, parent) : 0.f) - font.ascent;
        br.h = font.ascent + font.descent;
    }
    void store(aether_node_s* el, const ifrag_rect_s& r, const aether_thicknessf& border, const aether_thicknessf& padding,
               uint32_t flags, size_t line) {
        inline_fragment_s f;
        f.anchor = anchor_; f.anchor_is_leaf = anchor_is_leaf_;
        const auto origin = layout_inline_anchor_origin(f);
        f.dx = r.x - origin.x; f.dy = r.y - origin.y; f.width = r.w; f.height = r.h;
        f.border = border; f.padding = padding; f.flags = flags; f.line = static_cast<uint32_t>(line);
        result_->inline_fragments.add(el, f);
    }
    bool is_descendant(const std::vector<ifrag_node_s>& nodes, int node, int ancestor) const {
        for (int n = nodes[static_cast<size_t>(node)].parent; n >= 0; n = nodes[static_cast<size_t>(n)].parent) if (n == ancestor) return true;
        return false;
    }
    void build_line(const inline_line_record_s& line, std::vector<ifrag_leaf_s>& leaves, size_t k) {
        std::vector<ifrag_node_s> nodes;
        std::unordered_map<const aether_node_s*, int> index;
        for (size_t i = 0; i < leaves.size(); ++i) {
            auto& leaf = leaves[i];
            if (leaf.dropped) continue;
            int parent = -1;
            for (auto* el : leaf.chain) {
                auto found = index.find(el);
                int n;
                if (found == index.end()) {
                    n = static_cast<int>(nodes.size());
                    index.emplace(el, n);
                    nodes.emplace_back();
                    nodes.back().element = el; nodes.back().parent = parent;
                    if (parent >= 0) nodes[static_cast<size_t>(parent)].kids.emplace_back(false, n);
                } else n = found->second;
                auto& node = nodes[static_cast<size_t>(n)];
                if (node.first < 0) node.first = static_cast<int>(i);
                node.last = static_cast<int>(i);
                parent = n;
            }
            if (parent >= 0) nodes[static_cast<size_t>(parent)].kids.emplace_back(true, static_cast<int>(i));
        }
        const auto leaf_rect = [&](const ifrag_leaf_s& l) { return ifrag_rect_s{l.x0, l.y, l.x1 - l.x0, l.h}; };
        // children first (a node is created after its parent)
        for (size_t n = nodes.size(); n-- > 0;) {
            auto& node = nodes[n];
            if (has_block(node.element)) continue;
            const auto& in = info(node.element);
            const auto& sp = span_[node.element];
            if (boxed(node.element)) {
                node.boxed = true;
                const bool start = sp.first_line == k, end = sp.last_line == k;
                const auto& first = leaves[static_cast<size_t>(node.first)];
                const auto& last = leaves[static_cast<size_t>(node.last)];
                float right = last.x1;
                // inline_box_state.cc:905-985: left = slot start of the first leaf + the edges of the boxes that opened before this one at
                // that leaf (ancestors) + own margin; slot start = leaf x minus the edges of every box that starts at the leaf
                float sum_all = 0.f, sum_ancestors = 0.f;
                for (size_t d = 0; d < nodes.size(); ++d) {
                    if (!boxed(nodes[d].element) || has_block(nodes[d].element)) continue;
                    const auto& dsp = span_[nodes[d].element];
                    const auto& din = info(nodes[d].element);
                    if (nodes[d].first == node.first && dsp.first_line == k) {
                        sum_all += mbp_left(din);
                        if (d != n && is_descendant(nodes, static_cast<int>(n), static_cast<int>(d))) sum_ancestors += mbp_left(din);
                    }
                    if (d != n && is_descendant(nodes, static_cast<int>(d), static_cast<int>(n)) && nodes[d].last == node.last && dsp.last_line == k)
                        right += mbp_right(din);
                }
                const bool leading_space = first.box && collapsible_space_only(first.box);
                float left = (leading_space ? first.x0 : first.x0 - sum_all) + sum_ancestors;
                if (start) left += in.margin.left;
                if (end) right += mbp_right(in) - in.margin.right;
                const float cum = cum_of(line, node.element);
                node.border = in.border; node.padding = in.padding;
                if (!start) { node.border.left = 0.f; node.padding.left = 0.f; }
                if (!end) { node.border.right = 0.f; node.padding.right = 0.f; }
                node.rect = {left, 0.f, std::max(0.f, right - left), 0.f};
                // inline_box_state.cc:527-583: -ascent - (border + padding over); LineHeight() + border / padding block sums
                node.has_rect = true;
                const float top = line.baseline + cum - in.font.ascent - in.border.top - in.padding.top;
                node.rect.y = top;
                node.rect.height = in.font.ascent + in.font.descent + in.border.top + in.border.bottom + in.padding.top + in.padding.bottom;
            } else {
                ifrag_rect_s u;
                bool any = false;
                for (const auto& kid : node.kids) {
                    if (kid.first) { u.unite(leaf_rect(leaves[static_cast<size_t>(kid.second)])); any = true; }
                    else if (nodes[static_cast<size_t>(kid.second)].has_rect) {
                        const auto& r = nodes[static_cast<size_t>(kid.second)].rect;
                        u.unite({r.x, r.y, r.width, r.height}); any = true;
                    }
                }
                if (!any) continue;
                node.has_rect = true;
                node.rect = {u.x, u.y, u.w, u.h};
            }
        }
        for (const auto& node : nodes) {
            if (!node.has_rect) continue;
            const auto& sp = span_[node.element];
            uint32_t flags = (sp.first_line == k ? INLINE_FRAGMENT_FIRST : 0u) | (sp.last_line == k ? INLINE_FRAGMENT_LAST : 0u) |
                             (node.boxed ? INLINE_FRAGMENT_BOXED : 0u);
            store(node.element, {node.rect.x, node.rect.y, node.rect.width, node.rect.height}, node.border, node.padding, flags, k);
        }
        if (!leaves.empty() && leaves.back().br) {
            const auto& br = leaves.back();
            store(br.owner, {br.x0, br.y, 0.f, br.h}, {}, {}, INLINE_FRAGMENT_BR | INLINE_FRAGMENT_FIRST | INLINE_FRAGMENT_LAST, k);
        }
    }
};

static void build_inline_fragments(const aether_layout_engine_s* engine, const StyleLookup* styles, aether_layout_result_s* result,
                                   aether_layout_box_s* root, const BoxStyleSnapshot& root_style, float reference,
                                   const inline_fragment_recorder_s& recorder) {
    if (!recorder.on || recorder.lines.empty()) return;
    inline_fragment_builder_s builder(engine, styles, result, root, root_style, reference);
    builder.build(recorder.lines);
}

static float layout_resolved_inline_items(
    const aether_layout_engine_s* engine, const StyleLookup* styles,
    aether_layout_box_s* parent_box, const std::pmr::vector<inline_item_s>& items,
    float start_x, float start_y, float available_width, float available_height,
    percentage_height_s containing_height, const BoxStyleSnapshot& parent_style,
    aether_layout_result_s* result, bool source_units = false)
{
    float strut_ascent = NAN;
    const float minimum = std::max(layout_line_strut_pair(engine, parent_box->element, parent_style, strut_ascent), 1.f);
    auto atomic = [&](size_t index, float y) {
        const auto& item = items[index];
        const size_t paint_start = result->paint_order.size();
        auto* box = layout_atomic_inline_box(engine, styles, item.element,
            {start_x, start_y + y, available_width, available_height}, containing_height,
            start_y + y, available_width, result);
        measured_inline_fragment fragment{index, {},
            {box->margin_box.width, box->margin_box.height, 0.f, false, false, item.style.white_space}, box, {}};
        float atom_ascent = 0.f;
        if (layout_baseline_model(engine) && (!box->is_atomic_control || box->checkable_kind != 0) && !box->is_initial_canvas &&
            atomic_inline_baseline(engine, box, atom_ascent)) {
            fragment.metrics.aligned = true;
            fragment.metrics.baseline = atom_ascent;
        }
        // Text prefixes are emitted when their baseline/alignment is known.
        // Keep the public paint-order index in DOM order despite measuring an
        // atom before closing its prefix. The already-built tree is not replayed.
        fragment.atomic_paint_order.assign(result->paint_order.begin() + paint_start, result->paint_order.end());
        result->paint_order.resize(paint_start);
        return fragment;
    };
    const bool ellipsize = text_overflow_applies(engine, parent_style, available_width);
    ellipsis_pass_s ellipsis_pass;
    inline_fragment_recorder_s recorder;
    recorder.on = inline_fragments_enabled(engine, result);
    auto emit = [&](const std::pmr::vector<measured_inline_fragment>& line, const inline_line_summary& summary,
                    float y, inline_line_end end,B2InlineResult* output=nullptr) {
        const int first_child = static_cast<int>(parent_box->children.size());
        float x = start_x;
        const int align = parent_style.text_align;
        if (align == AETHER_TEXT_ALIGN_CENTER)
            x += std::max(0.f, (available_width - summary.alignment_width) / 2.f);
        else if (align == AETHER_TEXT_ALIGN_RIGHT || align == AETHER_TEXT_ALIGN_END)
            x += std::max(0.f, available_width - summary.alignment_width);
        const size_t b2_line=output?output->lines.size():b2_no_index;
        if(output)engine->html_ltr_bridge()->b2_work(B2Work::lines,1);
        if(output)output->lines.push_back({start_y+y+summary.ascent,x,summary.alignment_width,summary.height,start_y+y,
            end==inline_line_end::forced?aether::rendering::html_ltr::B2LineEnd::forced:
            end==inline_line_end::soft?aether::rendering::html_ltr::B2LineEnd::soft:aether::rendering::html_ltr::B2LineEnd::paragraph});
        // LH-02 D2: out-of-flow siblings keep the line-top static position when the line holds a
        // baseline-aligned atom (the text below it is shifted down by the shared baseline).
        const bool line_has_aligned_atom = std::any_of(line.begin(), line.end(),
            [](const measured_inline_fragment& fragment) { return fragment.metrics.aligned; });
        int gaps = 0;
        for (size_t i = summary.justify_begin; i < summary.justify_end; ++i)
            if (line[i].metrics.whitespace) gaps += static_cast<int>(line[i].text.size());
        const float extra = end == inline_line_end::soft && align == AETHER_TEXT_ALIGN_JUSTIFY ?
            aether_text_justify_extra_per_gap(available_width, summary.alignment_width, gaps) : 0.f;
        const double line_left = x;
        double justify_advance = 0.;
        for (size_t i = summary.justify_begin; summary.hanging_width > 0.f && extra != 0.f && i < summary.justify_end; ++i) {
            if (!line[i].metrics.whitespace) continue;
            const float expanded = line[i].metrics.width + extra * static_cast<float>(line[i].text.size());
            justify_advance += double(expanded) - line[i].metrics.width;
        }
        // This is the line's real aligned interval, not the containing width.
        // An overlong word must retain its genuine overflow.
        const double line_right = line_left + summary.alignment_width + justify_advance;
        if (summary.hanging_width > 0.f) {
            aether_check_scroll_coordinate(line_left);
            aether_check_scroll_coordinate(line_right);
            if (line_right < line_left) throw std::invalid_argument("inverted hanging interval");
        }
        for (size_t i = 0; i < line.size(); ++i) {
            const auto& fragment = line[i];
            const auto& item = items[fragment.item_index];
            if(output){engine->html_ltr_bridge()->b2_work(B2Work::placements,1);
                if(!fragment.native_text.run)throw std::logic_error("B2 placement missing run");
                engine->html_ltr_bridge()->b2_work(B2Work::glyphs,fragment.native_text.run->glyphs.size());}
            auto* box = fragment.atomic_box;
            float width = fragment.metrics.width;
            if (i >= summary.justify_begin && i < summary.justify_end && fragment.metrics.whitespace)
                width += extra * static_cast<float>(fragment.text.size());
            if (box) {
                const auto normal = normal_flow_margin_box(box);
                offset_box(box, x - normal.x, start_y + y - normal.y +
                    (fragment.metrics.aligned ? summary.ascent - fragment.metrics.baseline : 0.f));
                if (line_has_aligned_atom) box->inline_line_top = start_y + y;
                result->paint_order.insert(result->paint_order.end(),
                    fragment.atomic_paint_order.begin(), fragment.atomic_paint_order.end());
            } else {
                box = result->create_box();
                box->kind = LAYOUT_BOX_TEXT;
                box->element = item.element;
                box->style = item.style;
                box->presentation_owner = item.element ? item.element->anonymous_flex_owner : nullptr;
                box->text = fragment.text;
                box->native_text = fragment.native_text;
                box->content_box = {x, start_y + y + std::max(0.f, summary.ascent - fragment.metrics.baseline),
                    width, fragment.metrics.height};
                box->padding_box = box->border_box = box->margin_box = box->content_box;
                if (line_has_aligned_atom) box->inline_line_top = start_y + y;
                if (summary.hanging_width > 0.f) {
                    const auto& rect = box->content_box;
                    box->scroll_proxy = {std::clamp(double(rect.x), line_left, line_right),
                        std::clamp(double(rect.x) + rect.width, line_left, line_right),
                        rect.x, true};
                    // Validate before publication, with the same helper used by
                    // both scroll domains. Physical paint/hit geometry is intact.
                    (void)aether_scroll_own_bounds(box);
                }
                if (result->records_boxes) result->paint_order.push_back(box);
            }
            if(output){
                if(!fragment.native_text.run||fragment.source_first_range==b2_no_index)throw std::logic_error("B2 final fragment missing provenance");
                const auto r=box->content_box;const size_t placement=output->placements.size();
                output->placements.push_back({fragment.native_text.run,item.element,item.style.style_owner().get(),
                    fragment.source_token,fragment.source_fragment,fragment.source_group,b2_line,
                    r.x,r.y,r.width,r.height,fragment.native_text.baseline});
                for(size_t k=0;k<fragment.source_range_count;++k){auto& range=output->ranges.at(fragment.source_first_range+k);
                    range.placement=placement;range.line=b2_line;}
            }
            parent_box->add_child(box);
            x += width;
        }
        if (recorder.on) {
            inline_line_record_s record;
            record.leaves.assign(parent_box->children.begin() + first_child, parent_box->children.end());
            record.baseline = start_y + y + summary.ascent;
            record.start_x = x;
            inline_record_extents(record);
            record.br = recorder.pending.br; record.newline_owner = recorder.pending.newline_owner; recorder.pending = {};
            recorder.lines.push_back(std::move(record));
        }
        if (ellipsize)
            (void)apply_text_overflow_line(engine, result, parent_box, parent_style, first_child,
                static_cast<int>(parent_box->children.size()), start_x + available_width, start_y + y, summary.ascent, ellipsis_pass);
    };
    float total_height = 0.f;
    if (source_units)
        total_height = resolve_source_inline_lines(engine, items, parent_style.white_space,
            available_width, minimum, emit,result->records_boxes,parent_box->element,start_x,start_y,strut_ascent,&recorder.pending);
    else
        total_height = resolve_hanging_inline_lines(engine, items, available_width, minimum, atomic, emit, strut_ascent, &recorder.pending);
    build_inline_fragments(engine, styles, result, parent_box, parent_style, available_width, recorder);
    return total_height;
}

/* ── LayoutInlineItems ─────────────────────────────────────────────── */

float layout_inline_items(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_layout_box_s* parent_box,
    const std::pmr::vector<inline_item_s>& items,
    float start_x, float start_y, float available_width,
    float available_height, percentage_height_s containing_height,
    const BoxStyleSnapshot& parent_style,
    aether_layout_result_s* result)
{
    if (uses_source_unit_resolver(engine, items, parent_style))
        return layout_resolved_inline_items(engine, styles, parent_box, items,
            start_x, start_y, available_width, available_height, containing_height, parent_style, result, true);
    if (uses_hanging_line_resolver(engine, items))
        return layout_resolved_inline_items(engine, styles, parent_box, items,
            start_x, start_y, available_width, available_height, containing_height, parent_style, result);
    float cursor_x = start_x;
    float cursor_y = start_y;
    float strut_ascent = NAN;
    const float minimum_line_height = std::max(layout_line_strut_pair(engine, parent_box->element, parent_style, strut_ascent), 1.f);
    const bool baseline_model = layout_baseline_model(engine);
    float line_height = minimum_line_height;
    float prefix_ascent = 0.f, prefix_descent = -std::numeric_limits<float>::infinity();
    int line_start_index = static_cast<int>(parent_box->children.size());
    // LH-02b: struts of the inline boxes that got content on the current line.
    inline_strut_state struts;
    float line_strut_ascent = -std::numeric_limits<float>::infinity(), line_strut_descent = line_strut_ascent;
    const auto strut_extend = [&](float a, float d) {
        line_strut_ascent = std::max(line_strut_ascent, a); line_strut_descent = std::max(line_strut_descent, d); };
    // V1a: content with an active `vertical-align` resolves every line as a tree of box states (Blink InlineBoxState) instead of the flat
    // maximum above; everything else keeps the flat code, byte for byte.
    const bool valign_on = baseline_model && std::isfinite(strut_ascent) && std::any_of(items.begin(), items.end(),
        [](const inline_item_s& item) { return (item.is_atomic || item.strut_event != inline_item_s::strut_event_e::none) && item.style.valign_style().active(); });
    inline_valign_state va;
    std::vector<va_leaf_s> leaves;   // node, baseline and alignment of every child of the current line, in child order
    if (valign_on) va.begin_line(parent_style, parent_box->element, strut_ascent, minimum_line_height);
    const auto apply_struts = [&](bool with_open) { if (valign_on) va.apply(engine, with_open); else struts.apply(strut_extend, with_open); };
    std::vector<line_range> line_widths;
    inline_fragment_recorder_s recorder;   // INL-01b
    recorder.on = baseline_model && inline_fragments_enabled(engine, result);
    // INL-01a: horizontal margin/border/padding of open inline elements. With edge markers present "the line has
    // content" means "has a fragment" (an edge-only advance of the cursor must not count); otherwise the old test.
    inline_edge_state edges;
    const bool edges_on = baseline_model && std::any_of(items.begin(), items.end(),
        [](const inline_item_s& marker) { return marker.marker_edges; });
    const auto line_has_content = [&]() {
        return edges_on ? static_cast<int>(parent_box->children.size()) > line_start_index : cursor_x > start_x; };

    // LH-02: a child that is an atomic inline box with a usable baseline (the aligned model only).
    const auto aligned_atom = [&](const aether_layout_box_s* child, float& atom_ascent) {
        return baseline_model && child->kind == LAYOUT_BOX_ELEMENT && (!child->is_atomic_control || child->checkable_kind != 0) &&
            !child->is_initial_canvas && atomic_inline_baseline(engine, child, atom_ascent);
    };
    // Ascent/descent of the children [line_start_index, end): the strut pair (aligned model) plus
    // every text fragment and every baseline-aligned atom.
    const auto line_extent = [&](int end, float& ascent, float& descent, bool* has_aligned_atom) {
        ascent = 0.f;
        descent = -std::numeric_limits<float>::infinity();
        if (baseline_model && std::isfinite(strut_ascent)) { ascent = strut_ascent; descent = minimum_line_height - strut_ascent; }
        if (std::isfinite(line_strut_ascent)) { ascent = std::max(ascent, line_strut_ascent); descent = std::max(descent, line_strut_descent); }
        for (int index = line_start_index; index < end; ++index) {
            auto* child = parent_box->children[index];
            if (child->kind != LAYOUT_BOX_TEXT) {
                float a = 0.f;
                if (aligned_atom(child, a)) {
                    ascent = std::max(ascent, a);
                    descent = std::max(descent, child->margin_box.height - a);
                    if (has_aligned_atom) *has_aligned_atom = true;
                }
                continue;
            }
            const auto metrics = layout_fragment_metrics(engine, *child);
            ascent = std::max(ascent, metrics.baseline);
            descent = std::max(descent, metrics.height - metrics.baseline);
        }
    };

    auto finish_line = [&](bool force_advance) {
        int end = static_cast<int>(parent_box->children.size());
        float width = std::max(0.f, cursor_x - start_x);
        if (end > line_start_index || force_advance) {
            // CSS inline layout aligns glyph runs to a shared baseline. Top-aligning every run
            // makes smaller inline text float upward beside larger text.
            float ascent = 0.f, descent = 0.f;
            bool has_aligned_atom = false;
            if (valign_on) {
                if (leaves.size() != static_cast<size_t>(end - line_start_index)) throw std::logic_error("V1a: line leaf bookkeeping");
                const auto resolved = va_resolve(engine, va.nodes);
                ascent = resolved.ascent; descent = resolved.descent;
                for (const auto& leaf : leaves) has_aligned_atom |= leaf.aligned && va.nodes[static_cast<size_t>(leaf.node)].cum != 0.f;
                for (int index = line_start_index; index < end; ++index) {
                    const auto& leaf = leaves[static_cast<size_t>(index - line_start_index)];
                    if (leaf.aligned && parent_box->children[index]->kind != LAYOUT_BOX_TEXT) has_aligned_atom = true;
                }
            } else line_extent(end, ascent, descent, &has_aligned_atom);
            line_height = std::max(line_height, ascent + descent);
            if (ascent > 0.f && valign_on) {
                // Blink: a leaf sits at `line ascent + the offset of its box - its own ascent` below the line top.
                for (int index = line_start_index; index < end; ++index) {
                    const auto& leaf = leaves[static_cast<size_t>(index - line_start_index)];
                    if (!leaf.aligned) continue;
                    auto* child = parent_box->children[index];
                    const float offset = va.nodes[static_cast<size_t>(leaf.node)].cum;
                    offset_box(child, 0.f, std::max(0.f, ascent + offset - leaf.baseline));
                    child->inline_baseline_shift = offset;
                }
            } else if (ascent > 0.f) {
                for (int index = line_start_index; index < end; ++index) {
                    auto* child = parent_box->children[index];
                    if (child->kind != LAYOUT_BOX_TEXT) {
                        float atom_ascent = 0.f;
                        if (aligned_atom(child, atom_ascent))
                            offset_box(child, 0.f, std::max(0.f, ascent - atom_ascent));
                        continue;
                    }
                    const auto metrics = layout_fragment_metrics(engine, *child);
                    offset_box(child, 0.f, std::max(0.f, ascent - metrics.baseline));
                }
            }
            if (has_aligned_atom)
                for (int index = line_start_index; index < end; ++index) parent_box->children[index]->inline_line_top = cursor_y;
            if (recorder.on) {
                inline_line_record_s record;
                record.leaves.assign(parent_box->children.begin() + line_start_index, parent_box->children.begin() + end);
                record.baseline = cursor_y + ascent;
                record.start_x = start_x;
                record.br = recorder.pending.br; record.newline_owner = recorder.pending.newline_owner; recorder.pending = {};
                if (valign_on) for (size_t i = 1; i < va.nodes.size(); ++i)
                    if (va.nodes[i].element) record.shifts.emplace_back(va.nodes[i].element, va.nodes[i].cum);
                recorder.lines.push_back(std::move(record));
            }
            line_widths.push_back({line_start_index, end, width, force_advance, cursor_y, ascent});
            cursor_y += line_height;
        }
        cursor_x = start_x;
        line_height = minimum_line_height;
        prefix_ascent = 0.f; prefix_descent = -std::numeric_limits<float>::infinity();
        line_strut_ascent = line_strut_descent = -std::numeric_limits<float>::infinity();
        line_start_index = end;
        if (valign_on) { va.end_line(); va.begin_line(parent_style, parent_box->element, strut_ascent, minimum_line_height); leaves.clear(); }
    };

    bool previous_collapsible_space = false;
    break_pass_s break_pass;
    for (auto& item : items) {
        if (inline_item_skipped(engine, item)) continue;
        if (item.strut_event != inline_item_s::strut_event_e::none) {
            if (valign_on) va.event(item);
            else if (baseline_model && std::isfinite(strut_ascent)) struts.event(engine, item);
            if (item.marker_edges) {
                if (item.strut_event == inline_item_s::strut_event_e::open) edges.open(engine, item, available_width, false);
                else cursor_x += edges.close();
            }
            continue;
        }
        if (item.block_anchor_index != static_cast<size_t>(-1)) {
            const bool has_prefix = static_cast<int>(parent_box->children.size()) > line_start_index;
            // Use only already measured prefix metrics. Later atoms, text or wraps
            // cannot change this hypothetical block insertion point.
            auto& anchor = parent_box->block_static_anchors[item.block_anchor_index];
            float prefix_height = has_prefix ? std::max(line_height, prefix_ascent + prefix_descent) : 0.f;
            if (has_prefix && baseline_model) {
                // LH-02 D2: the line the block follows is as tall as the resolved line (strut
                // pair and baseline-aligned atoms), not just the raw fragment heights.
                float ascent = 0.f, descent = 0.f;
                if (valign_on) {
                    // V1a: the same resolution as the line itself, on a copy (the line is not finished yet).
                    auto peek = va.nodes;
                    const auto resolved = va_resolve(engine, peek);
                    ascent = resolved.ascent; descent = resolved.descent;
                } else line_extent(static_cast<int>(parent_box->children.size()), ascent, descent, nullptr);
                prefix_height = std::max(line_height, ascent + descent);
            }
            anchor.block_offset += cursor_y - start_y + prefix_height;
            if (has_prefix || cursor_y != start_y) anchor.cursor_owner = nullptr;
            continue;
        }
        if (item.is_line_break) {
            cursor_x += edges.take_lead();   // the box that holds the break has started (Blink keeps it, line_breaker.cc:2658)
            apply_struts(true);   // a forced break is content of every open box
            recorder.pending.br = item.element;   // INL-01b
            finish_line(true);
            previous_collapsible_space = false;
            continue;
        }

        if (item.is_atomic) {
            auto* provisional = layout_atomic_inline_box(engine, styles, item.element,
                                              {start_x, cursor_y, available_width, available_height}, containing_height,
                                              cursor_y, available_width, result);
            float w = provisional->margin_box.width;
            // INL-01a: the pending start edge and the end edges closing right after the atom are part of its unit.
            const float atom_glue = edges.pending_lead() + edges.trail_lookahead(engine, items, static_cast<size_t>(&item - items.data()));
            if (line_has_content() && cursor_x - start_x + w + atom_glue > line_fit_limit(available_width)) {
                const float old_y = normal_flow_margin_box(provisional).y;
                finish_line(false);
                offset_box(provisional, 0, cursor_y - old_y);
            }
            cursor_x += edges.take_lead();
            const float dx = cursor_x - normal_flow_margin_box(provisional).x;
            offset_box(provisional, dx, 0);
            parent_box->add_child(provisional);
            apply_struts(true);
            if (valign_on) {
                // Blink PlaceAtomicInline: the atom is its own box state (margin-box metrics) with its own `vertical-align`.
                float atom_ascent = 0.f;
                if (aligned_atom(provisional, atom_ascent)) {
                    va_node_s node;
                    node.kind = va_node_s::kind_e::atom;
                    node.parent = va.leaf_node();
                    node.style = &provisional->style; node.element = provisional->element;
                    node.m = {atom_ascent, provisional->margin_box.height - atom_ascent};
                    node.va = provisional->style.valign_style();
                    va.nodes.push_back(std::move(node));
                    leaves.push_back({static_cast<int>(va.nodes.size()) - 1, atom_ascent, true});
                } else leaves.push_back({va.leaf_node(), 0.f, false});
            }
            cursor_x += provisional->margin_box.width;
            line_height = std::max(line_height, provisional->margin_box.height);
            previous_collapsible_space = false;
            continue;
        }

        // text item
        const auto tokens = aether_tokenize_inline_text(item.text, item.style.white_space);
        for (const auto& token : tokens) {
            if (token.kind == aether_inline_text_token_kind_e::forced_break) {
                cursor_x += edges.take_lead();
                recorder.pending.newline_owner = item.element;   // INL-01b
                finish_line(true);
                previous_collapsible_space = false;
                continue;
            }
            const bool collapsible = token.kind == aether_inline_text_token_kind_e::collapsible_space;
            const bool whitespace = collapsible || token.kind == aether_inline_text_token_kind_e::preserved_space;
            if (collapsible && (!line_has_content() || previous_collapsible_space)) continue;
            const bool allow_wrap = aether_white_space_allows_soft_wrap(item.style.white_space);
            const auto measured = engine_measure_text_transport(engine, token.text.c_str(), &item.style, 0.f, item.element);
            const auto metrics = measured.metrics;
            // P0-06: overflow-wrap / word-break policy of a word that does not fit the room left.
            const auto policy = allow_wrap && token.kind == aether_inline_text_token_kind_e::word ?
                item_break_policy(item) : tb::policy{};
            // INL-01a: a word is glued to the pending start edge before it and, as the last token of its item, to the
            // end edges that close right after it.
            const bool is_word = token.kind == aether_inline_text_token_kind_e::word;
            const float glue_before = is_word ? edges.pending_lead() : 0.f;
            const float glue_after = is_word && &token == &tokens.back() ?
                edges.trail_lookahead(engine, items, static_cast<size_t>(&item - items.data())) : 0.f;
            const float glued_width = metrics.width + glue_before + glue_after;
            const bool overflows_line = cursor_x - start_x + glued_width > line_fit_limit(available_width);
            // P0-06b: a word with line-break opportunities that does not fit is cut at its atoms (no pre-break).
            const bool atom_word = overflows_line && allow_wrap && token.kind == aether_inline_text_token_kind_e::word &&
                !policy.all_opportunity && lbk::has_opportunity(token.text, {policy.keep_all});
            const bool split_word = (policy.active() || atom_word) && overflows_line;
            if (allow_wrap && line_has_content() && overflows_line &&
                !(split_word && policy.all_opportunity) && !atom_word &&
                (!whitespace || token.kind == aether_inline_text_token_kind_e::preserved_space)) {
                finish_line(false);
            }

            const auto place_text = [&](std::string_view text, const aether::rendering::text::Measurement& piece) {
                const auto& piece_metrics = piece.metrics;
                auto* fragment = result->create_box();
                fragment->kind = LAYOUT_BOX_TEXT;
                fragment->element = item.element;
                fragment->style = item.style;
                fragment->presentation_owner = item.element ? item.element->anonymous_flex_owner : nullptr;
                fragment->text = std::string(text);
                fragment->native_text = {piece.run,piece_metrics.baseline};
                if (is_word) cursor_x += edges.take_lead();
                fragment->content_box = { cursor_x, cursor_y, piece_metrics.width, piece_metrics.height };
                fragment->padding_box = fragment->content_box;
                fragment->border_box  = fragment->content_box;
                fragment->margin_box  = fragment->content_box;
                parent_box->add_child(fragment);
                apply_struts(true);
                if (valign_on) {
                    const int owner = va.leaf_node();
                    auto& box_metrics = va.nodes[static_cast<size_t>(owner)].m;
                    box_metrics = va_unite(box_metrics, {piece_metrics.baseline, piece_metrics.height - piece_metrics.baseline});
                    leaves.push_back({owner, piece_metrics.baseline, true});
                }
                if (result->records_boxes) result->paint_order.push_back(fragment);
                cursor_x += piece_metrics.width;
                line_height = std::max(line_height, piece_metrics.height);
                prefix_ascent = std::max(prefix_ascent, piece_metrics.baseline);
                prefix_descent = std::max(prefix_descent, piece_metrics.height - piece_metrics.baseline);
            };
            if (split_word && cursor_x - start_x + glued_width > line_fit_limit(available_width)) {
                split_text_run(engine, item, token.text, measured, break_pass,
                    [&]() { return line_fit_limit(available_width) - (cursor_x - start_x) - edges.pending_lead(); },
                    [&]() { return line_has_content(); },
                    [&](std::string_view text, const aether::rendering::text::Measurement& piece, bool) {
                        place_text(text, piece);
                    },
                    [&]() { finish_line(false); }, glue_after);
            } else {
                place_text(token.text, measured);
            }
            previous_collapsible_space = collapsible;
        }
    }

    if (static_cast<int>(parent_box->children.size()) > line_start_index) {
        apply_struts(false);   // an inline box without content belongs to the last line that has content
        finish_line(false);
    }

    apply_line_alignment(parent_box, line_widths, available_width, parent_style.text_align);
    for (auto& record : recorder.lines) inline_record_extents(record);   // INL-01b: before text-overflow cuts the boxes
    if (text_overflow_applies(engine, parent_style, available_width)) {
        // Reverse order: inserting the ellipsis box shifts only the indices of later lines.
        ellipsis_pass_s ellipsis_pass;
        for (size_t i = line_widths.size(); i-- > 0;)
            (void)apply_text_overflow_line(engine, result, parent_box, parent_style, line_widths[i].start, line_widths[i].end,
                start_x + available_width, line_widths[i].top, line_widths[i].ascent, ellipsis_pass);
    }
    build_inline_fragments(engine, styles, result, parent_box, parent_style, available_width, recorder);
    return line_widths.empty() ? 0.f : std::max(0.f, cursor_y - start_y);
}

/* ── CollectInlineElement ──────────────────────────────────────────── */

static void collect_inline_element(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* element,
    const BoxStyleSnapshot& style,
    std::pmr::vector<inline_item_s>& output, inline_capitalization_context_s& context,
    aether_node_s* enclosing_element, const BoxStyleSnapshot* enclosing_style)
{
    retain_unit_admission(output, element, style, !transparent_unit_inline(style));
    // LH-02b: an inline box whose font / line-height differ from the enclosing box has its own strut
    // (CSS 2.1 10.8.1), also when it holds no text of its own (an icon, nothing, only nested spans).
    const bool own_strut = enclosing_style && layout_baseline_model(engine) && !is_out_of_flow(style) &&
        style.display == AETHER_DISPLAY_INLINE &&
        (style.font_size != enclosing_style->font_size ||
         style.line_height != enclosing_style->line_height ||
         std::memcmp(style.font_family.data(), enclosing_style->font_family.data(), style.font_family.size()) != 0 ||
         std::memcmp(style.font_used_family.data(), enclosing_style->font_used_family.data(), style.font_used_family.size()) != 0 ||
         layout_used_line_height(engine, element, style) != layout_used_line_height(engine, enclosing_element, *enclosing_style));
    // INL-01a: horizontal margin / border / padding of a real inline box take part in line layout (opted-in hosts).
    // A border whose style takes no space and an `auto` margin are zero.
    const auto provably_zero = [](aether_css_length v) {
        return v.unit == AETHER_CSS_UNIT_AUTO ||
            (v.value == 0.f && v.linear_percent == 0.f && v.linear_em == 0.f && v.linear_rem == 0.f &&
             v.linear_vw == 0.f && v.linear_vh == 0.f);
    };
    const bool own_edges = layout_baseline_model(engine) && !is_out_of_flow(style) && style.display == AETHER_DISPLAY_INLINE &&
        (!provably_zero(style.padding.left) || !provably_zero(style.padding.right) ||
         !provably_zero(style.margin.left) || !provably_zero(style.margin.right) ||
         (aether_border_style_occupies_space(style.border_styles.left) && !provably_zero(style.border_width.left)) ||
         (aether_border_style_occupies_space(style.border_styles.right) && !provably_zero(style.border_width.right)));
    // V1a: an element with an ACTIVE `vertical-align` takes part in the per-line box tree of the legacy loop: it always carries a strut
    // (Blink HandleOpenTag computes text metrics for every open tag) and the barrier below forces content with a value onto that loop, so
    // content without one runs the previous code byte for byte.
    const bool valign_active = !is_out_of_flow(style) && style.display == AETHER_DISPLAY_INLINE && style.valign_style().active();
    const bool own_valign = layout_baseline_model(engine) && valign_active;
    if (own_strut || own_edges || own_valign)
        output.push_back(inline_item_s::strut_marker(element, style, inline_item_s::strut_event_e::open,
            output.get_allocator().resource(), own_strut || own_valign, own_edges));
    // Keep this fact before recursive flattening erases the inline boundaries.
    // Values other than a provable zero conservatively select the legacy path.
    const auto nonzero = [](aether_css_length value) { return value.value != 0.f; };
    // V1a: under the html_ltr bridge the model is off and the value would be silently ignored: refuse it like text-overflow (the barrier
    // makes uses_source_unit_resolver reject deterministically when B2 admits the sequence).
    if (own_edges || own_valign || (valign_active && b2_inline_policy(engine)) || nonzero(style.padding.left) || nonzero(style.padding.right) ||
        nonzero(style.border_width.left) || nonzero(style.border_width.right)) {
        auto marker = inline_item_s::text_item(element, style, "",output.get_allocator().resource());
        marker.hanging_barrier = true;
        output.push_back(std::move(marker));
    }
    for (auto* node : element->children) {
        if (b2_inline_policy(engine) && (node->type == AETHER_NODE_COMMENT ||
            (node->type == AETHER_NODE_TEXT && node->text.empty()))) {
            auto marker = inline_item_s::text_item(element, style, "",output.get_allocator().resource());
            marker.source_node = node;
            marker.legacy_ignored = true;
            output.push_back(std::move(marker));
        } else if (node->type == AETHER_NODE_TEXT) {
            collect_text_items(element, style, node->text, output, context, node);
        } else if (node->type == AETHER_NODE_ELEMENT) {
            auto child_style = get_style(styles, node);
            if (child_style.display == AETHER_DISPLAY_NONE) continue;
            const bool isolated = is_out_of_flow(child_style);
            if (isolated || child_style.display == AETHER_DISPLAY_LINE_BREAK)
                retain_unit_admission(output, node, child_style, !transparent_unit_inline(child_style));
            const bool block = is_block_level_style(child_style);
            inline_capitalization_context_s independent;
            auto& child_context = (isolated || block) ? independent : context;
            if (child_style.display == AETHER_DISPLAY_LINE_BREAK) {
                output.push_back(inline_item_s::line_break(node, child_style));
                child_context.starts_word = true;
            } else if (initial_canvas_for(engine,node) || is_opaque_single_line_control(node) || is_atomic_inline_style(child_style)) {
                output.push_back(inline_item_s::atomic(node, child_style));
                child_context.starts_word = true;
            } else {
                // Nested positioned/block content keeps its existing flattened
                // output and geometry; only capitalization is isolated here.
                collect_inline_element(engine, styles, node, child_style, output, child_context, element, &style);
            }
            if (block && !isolated) context.starts_word = true;
        }
    }
    if (own_strut || own_edges || own_valign)
        output.push_back(inline_item_s::strut_marker(element, style, inline_item_s::strut_event_e::close,
            output.get_allocator().resource(), own_strut || own_valign, own_edges));
}

/* ── CollectTextItems ──────────────────────────────────────────────── */

static void collect_text_items(aether_node_s* owner,
                        const BoxStyleSnapshot& style,
                        const std::string& text,
                        std::pmr::vector<inline_item_s>& output, inline_capitalization_context_s& context, aether_node_s* source)
{
    if (!text.empty()) {
        // The text item's element must be the OWNER (for generated content, the
        // pseudo-element) so the paint path re-resolves the fragment's style from
        // the style map correctly. Using style_origin (the host) here made the
        // display-list builder apply the HOST's font-size to ::before/::after text
        // (e.g. a weather-widget degree symbol measured at 40px but painted at the
        // host's 80px). Selector combinators still navigate via style_origin.
        // TT: the transform runs on UTF-8 code points (full Unicode case mapping); the byte edit map for the
        // length-changing code points (sharp s => SS, ...) rides on the item. This is one of the only two call sites
        // (the other is the form control value/placeholder in form_controls.cpp).
        if(style.text_transform==AETHER_TEXT_TRANSFORM_NONE)
            output.push_back(inline_item_s::text_item(owner,style,text,output.get_allocator().resource()));
        else {
            auto mapped = aether_apply_text_transform_mapped(text, style.text_transform, context.starts_word);
            output.push_back(inline_item_s::text_item(owner,style,mapped.text,output.get_allocator().resource()));
            output.back().transform_edits.assign(mapped.edits.begin(), mapped.edits.end());
        }
        output.back().source_node = source;
        output.back().source_end = text.size();
        context.starts_word = aether::presentation_space_byte(static_cast<unsigned char>(output.back().text.back())) != 0;
    }
}

static inline_node_role_e append_inline_node(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* parent,
    const BoxStyleSnapshot& parent_style,
    aether_node_s* node,
    std::pmr::vector<inline_item_s>& output, inline_capitalization_context_s& context)
{
    if (b2_inline_policy(engine) && (node->type == AETHER_NODE_COMMENT ||
        (node->type == AETHER_NODE_TEXT && node->text.empty()))) {
        auto marker = inline_item_s::text_item(parent, parent_style, "",output.get_allocator().resource());
        marker.source_node = node;
        marker.legacy_ignored = true;
        output.push_back(std::move(marker));
        return inline_node_role_e::ignored;
    }
    if (node->type == AETHER_NODE_TEXT) {
        if (!aether_inline_text_has_visible_content(node->text, parent_style.white_space)) {
            if (!node->text.empty()) {
                // These bytes are exclusively presentation whitespace. Retain
                // the raw evidence without introducing a transformation step;
                // capitalization state follows the exact legacy update below.
                auto item = inline_item_s::text_item(parent, parent_style, node->text,output.get_allocator().resource());
                item.source_node = node;
                item.source_end = node->text.size();
                item.legacy_ignored = true;
                output.push_back(std::move(item));
                context.starts_word = aether::presentation_space_byte(static_cast<unsigned char>(node->text.back())) != 0;
            }
            return inline_node_role_e::ignored;
        }
        collect_text_items(parent, parent_style, node->text, output, context, node);
        return inline_node_role_e::inline_content;
    }
    if (node->type != AETHER_NODE_ELEMENT) return inline_node_role_e::ignored;

    const auto child_style = get_style(styles, node);
    if (node->pseudo_element == aether_pseudo_element_t::none &&
        child_style.position == AETHER_POSITION_ABSOLUTE && has_legacy_inline_content(output) &&
        has_block_static_position(child_style)) {
        // The final flow collector emits a block-static anchor here. Its
        // measurement counterpart needs the same sequence-wide admission fact,
        // without installing a geometric anchor or consuming any line space.
        auto marker = inline_item_s::text_item(node, child_style, "",output.get_allocator().resource());
        marker.hanging_barrier = true;
        output.push_back(std::move(marker));
    }
    if (child_style.display == AETHER_DISPLAY_NONE) return inline_node_role_e::ignored;
    if (is_out_of_flow(child_style)) {
        retain_unit_admission(output, node, child_style, true);
        return inline_node_role_e::ignored;
    }
    if (is_block_level_style(child_style)) {
        context.starts_word = true;
        return inline_node_role_e::block_content;
    }
    if (child_style.display == AETHER_DISPLAY_LINE_BREAK) {
        retain_unit_admission(output, node, child_style, !transparent_unit_inline(child_style));
        output.push_back(inline_item_s::line_break(node, child_style));
        context.starts_word = true;
    } else if (initial_canvas_for(engine,node) || is_opaque_single_line_control(node) || is_atomic_inline_style(child_style)) {
        output.push_back(inline_item_s::atomic(node, child_style));
        context.starts_word = true;
    } else {
        collect_inline_element(engine, styles, node, child_style, output, context, parent, &parent_style);
    }
    return inline_node_role_e::inline_content;
}

// This walks exactly the same append/collect path as layout, without measuring.
// The session invokes it after style/catalog freeze and before ANY FontProduct.
void aether_b2_preflight_document(const aether_layout_engine_s* engine,aether_doc_t doc,aether_style_map_t map) {
    if(!b2_inline_policy(engine)||!doc||!map||!map->current)throw std::invalid_argument("B2 preflight inputs");
    auto* root=aether_doc_get_body(doc);if(!root)throw std::invalid_argument("B2 preflight root");
    auto record=map->current->backing()->find_owner(root);if(!record)throw std::invalid_argument("B2 preflight style");
    StyleLookup styles(map->current,nullptr,record->style());
    auto visit=[&](auto&& self,aether_node_s* owner)->void {
        if(!engine->html_ltr_bridge()->b2_inline_owner(owner))return;
        auto style=get_style(&styles,owner);
        if(style.display==AETHER_DISPLAY_NONE)return;
        std::pmr::vector<inline_item_s> items(engine->html_ltr_bridge()->b2_resource());
        inline_capitalization_context_s context;
        auto flush=[&](){if(items.empty())return;
            (void)uses_source_unit_resolver(engine,items,style);
            (void)collect_source_units(engine,items,style.white_space,owner);items.clear();};
        for(auto* child:owner->children){
            const auto role=append_inline_node(engine,&styles,owner,style,child,items,context);
            if(role==inline_node_role_e::block_content){flush();self(self,child);}
        }
        flush();
    };
    visit(visit,root);
}

static intrinsic_widths_s measure_inline_items_intrinsic_widths(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    const std::pmr::vector<inline_item_s>& items,
    const BoxStyleSnapshot& parent_style, float maximum,
    aether_layout_result_s* result,
    intrinsic_width_request_s request)
{
    if (uses_source_unit_resolver(engine, items, parent_style, true)) {
        const auto sizes = measure_source_intrinsic_sizes(engine, items, parent_style.white_space);
        return {sizes.min_content, sizes.max_content};
    }
    std::vector<aether_inline_intrinsic_fragment_s> minimum_fragments, maximum_fragments;
    break_pass_s break_pass;
    // INL-01a: edges of open inline elements; percentages are 0 here (indefinite, Blink inline_node.cc:2333).
    inline_edge_state edges;
    // An end edge belongs to the fragment before it; after a space (or a break) it is a fragment of its own. A
    // negative edge is merged into a fragment (the fragment clamp is at 0, intrinsic_sizing.cpp:24).
    const auto add_tail = [](std::vector<aether_inline_intrinsic_fragment_s>& fragments, float edge) {
        if (!fragments.empty() && (fragments.back().kind == aether_inline_fragment_kind_e::word ||
                                   fragments.back().kind == aether_inline_fragment_kind_e::atomic))
            fragments.back().width += edge;
        else fragments.push_back({aether_inline_fragment_kind_e::word, edge});
    };
    const auto add_edge = [&](float edge) {
        if (edge == 0.f) return;
        if (request.minimum) add_tail(minimum_fragments, edge);
        if (request.maximum) add_tail(maximum_fragments, edge);
    };
    const auto append = [&](aether_inline_fragment_kind_e kind, intrinsic_widths_s widths) {
        if (kind == aether_inline_fragment_kind_e::forced_break) add_edge(edges.take_lead());
        else if (kind != aether_inline_fragment_kind_e::whitespace) {
            const float lead = edges.take_lead();
            widths.min_content += lead; widths.max_content += lead;
        }
        if (request.minimum) minimum_fragments.push_back({kind, widths.min_content});
        if (request.maximum) maximum_fragments.push_back({kind, widths.max_content});
    };
    for (const auto& item : items) {
        if (inline_item_skipped(engine, item)) continue;
        if (item.strut_event != inline_item_s::strut_event_e::none) {
            if (item.marker_edges) {
                if (item.strut_event == inline_item_s::strut_event_e::open) edges.open(engine, item, 0.f, true);
                else add_edge(edges.close());
            }
            continue;
        }
        if (item.is_line_break) {
            append(aether_inline_fragment_kind_e::forced_break, {});
            continue;
        }
        if (item.is_atomic) {
            append(aether_inline_fragment_kind_e::atomic,
                measure_child_natural_widths(engine, styles, item.element, maximum, result, request,
                    child_width_context_e::intrinsic_contribution));
            continue;
        }
        // P0-05: a run that cannot wrap (nowrap, pre) is one unbreakable unit for the min-content size, like
        // the source-unit path already does (`!wrap -> min = max`); fit-content of an atomic box needs it.
        const bool wraps = aether_white_space_allows_soft_wrap(item.style.white_space);
        float unbreakable = 0.f; bool unbreakable_open = false;
        const auto flush_unbreakable = [&]() {
            if (unbreakable_open && request.minimum) minimum_fragments.push_back({aether_inline_fragment_kind_e::word, unbreakable});
            unbreakable = 0.f; unbreakable_open = false;
        };
        for (const auto& token : aether_tokenize_inline_text(item.text, item.style.white_space)) {
            if (token.kind == aether_inline_text_token_kind_e::forced_break) {
                flush_unbreakable();
                append(aether_inline_fragment_kind_e::forced_break, {});
                continue;
            }
            const bool whitespace = token.kind != aether_inline_text_token_kind_e::word;
            float width = engine_measure_text_transport(
                engine, token.text.c_str(), &item.style, 0.f, item.element).metrics.width;
            if (wraps || !request.minimum) {
                // P0-06: a word of a run whose policy lets it break anywhere has a min-content of its widest cluster.
                float minimum_width = width;
                if (wraps && !whitespace && request.minimum) {
                    if (item_break_policy(item).min_breaks) minimum_width = run_widest_cluster(engine, item, token.text, width, break_pass);
                    else minimum_width = run_widest_atom(engine, item, token.text, width, break_pass);   // P0-06b
                }
                append(whitespace ? aether_inline_fragment_kind_e::whitespace : aether_inline_fragment_kind_e::word,
                    {minimum_width, width});
            } else {
                if (!whitespace) width += edges.take_lead();   // nowrap: the start edge joins the unbreakable unit
                if (request.maximum) maximum_fragments.push_back({whitespace ? aether_inline_fragment_kind_e::whitespace
                                                                             : aether_inline_fragment_kind_e::word, width});
                if (!whitespace || unbreakable_open) { unbreakable += width; unbreakable_open = true; }
            }
        }
        flush_unbreakable();
    }
    intrinsic_widths_s widths;
    if (request.minimum) widths.min_content = aether_measure_inline_intrinsic_sizes(minimum_fragments).min_content;
    if (request.maximum) widths.max_content = aether_measure_inline_intrinsic_sizes(maximum_fragments).max_content;
    return widths;
}

/* ── MeasureIntrinsicWidth ─────────────────────────────────────────── */

intrinsic_widths_s measure_intrinsic_widths(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* element,
    const BoxStyleSnapshot& style,
    aether_thicknessf padding, aether_thicknessf border,
    float maximum,
    aether_layout_result_s* result,
    intrinsic_width_request_s request)
{
    if (engine->scrollbar_classic) {
        // SCROLL-GUTTER: intrinsic widths of a scroll container include the bars that exist now (Blink
        // block_layout_algorithm.cc:551 sizes += BorderScrollbarPadding().InlineSum()); convergence is by relayout.
        const auto bar = layout_scrollbar_intrinsic_reserve(engine, result, element, style);
        padding.left += bar.left; padding.right += bar.right;
    }
    const float decoration = aether_thicknessf_horizontal(padding) + aether_thicknessf_horizontal(border);
    if(NativeTextAccess::owns(engine,element)) {
        const float width=NativeTextAccess::measure(engine,element,style).metrics.width+decoration;
        return {width,width};
    }
    if(initial_canvas_for(engine,element)) { const auto size=canvas_size(engine,element,style,padding,border,maximum); return {size.width+decoration,size.width+decoration}; }
    if (aether_form_control_checkable_kind(element) != AETHER_CHECKABLE_NONE) {
        const float preferred = aether_control_checkable_intrinsic_size(!style.appearance_none(), checkable_device_scale(engine, element)) + decoration;
        return {preferred, preferred};
    }
    if (is_opaque_single_line_control(element)) {
        const float preferred = std::min(maximum, 180.f + decoration);
        return {preferred, preferred};
    }
    if (style.display == AETHER_DISPLAY_FLEX) {
        return measure_intrinsic_flex_widths(engine, styles, element, style, padding, border, maximum, result, request);
    }
    if (style.grid) return measure_intrinsic_grid_widths(engine, styles, element, style, padding, border, maximum, result, request);
    if (style.display == AETHER_DISPLAY_TABLE) {
        const auto widths = measure_intrinsic_table_widths(engine, styles, element, maximum, result);
        return {widths.min_content + decoration, widths.max_content + decoration};
    }

    // Use the exact inline-item producer used by layout. Intrinsic sizing must
    // never choose a different DOM traversal from the visible formatter.
    intrinsic_widths_s content;
    const auto include = [&](intrinsic_widths_s child) {
        if (request.minimum) content.min_content = std::max(content.min_content, child.min_content);
        if (request.maximum) content.max_content = std::max(content.max_content, child.max_content);
    };
    std::pmr::vector<inline_item_s> inline_items(b2_inline_policy(engine)?engine->html_ltr_bridge()->b2_resource():std::pmr::get_default_resource());
    inline_capitalization_context_s context;
    const auto flush_inline = [&]() {
        if (inline_items.empty()) return;
        include(measure_inline_items_intrinsic_widths(engine, styles, inline_items, style, maximum, result, request));
        inline_items.clear();
    };

    if (!collect_anonymous_flex_text_items(element, style, inline_items)) {
        for (auto* child : element->children) {
            const auto role = append_inline_node(engine, styles, element, style, child, inline_items, context);
            if (role != inline_node_role_e::block_content) continue;
            flush_inline();
            include(measure_child_natural_widths(engine, styles, child, maximum, result, request,
                child_width_context_e::intrinsic_contribution));
        }
    }
    flush_inline();
    if (request.minimum) content.min_content += decoration;
    if (request.maximum) content.max_content += decoration;
    return content;
}

float resolve_intrinsic_keyword(aether::css::intrinsic_size_keyword keyword,
    const char* property, intrinsic_widths_s raw, float available, float margins,
    bool definite, intrinsic_keyword_phase_e phase) {
    using K = aether::css::intrinsic_size_keyword;
    if (keyword == K::none) return NAN;
    if (!std::isfinite(raw.min_content) || !std::isfinite(raw.max_content))
        throw std::overflow_error("Invalid intrinsic keyword inputs");
    if (keyword == K::min_content) return raw.min_content;
    if (keyword == K::max_content) return raw.max_content;
    if (phase == intrinsic_keyword_phase_e::min_contribution) return raw.min_content;
    if (phase == intrinsic_keyword_phase_e::max_contribution) return raw.max_content;
    if (!definite) {
        if (std::string_view(property) == "min-width") return raw.min_content;
        if (std::string_view(property) == "max-width") return raw.max_content;
        return NAN;
    }
    if (!std::isfinite(available) || !std::isfinite(margins))
        throw std::overflow_error("Invalid intrinsic keyword available width");
    return std::max(raw.min_content, std::min(raw.max_content, std::max(0.f, available - margins)));
}

float measure_keyword_border_width(const aether_layout_engine_s* engine,
    const StyleLookup* styles, aether_node_s* element, const BoxStyleSnapshot& style,
    const char* property, float available, bool definite, aether_layout_result_s* result,
    intrinsic_keyword_phase_e phase, float intrinsic_available_width) {
    const auto measures = layout_measures(styles, element);
    const auto keyword = measures ? measures->intrinsic_keyword(property) : aether::css::intrinsic_size_keyword::none;
    if (keyword == aether::css::intrinsic_size_keyword::none) return NAN;
    const bool cyclic = phase != intrinsic_keyword_phase_e::used;
    const auto padding = resolve_padding_edges(engine, style.padding, cyclic ? 0.f : available, style,
        cyclic ? padding_resolution_phase_e::intrinsic_cyclic : padding_resolution_phase_e::used);
    const auto border = resolve_border_edges(engine, style, available);
    const auto margin = resolve_margin_edges(engine, style.margin, cyclic ? 0.f : available, style);
    // measure_intrinsic_widths observes descendants, not this node's own sizing
    // keyword/constraints, so raw M/X never recursively resolve the same tag.
    const auto raw = measure_intrinsic_widths(engine, styles, element, style, padding, border, available, result, {true,true});
    // OOF fit-content uses the inset-modified available width, while percentages
    // in padding/margins and intrinsic measurements retain the containing block.
    const float fit_available = std::isfinite(intrinsic_available_width) ? intrinsic_available_width : available;
    return resolve_intrinsic_keyword(keyword, property, raw, fit_available, aether_thicknessf_horizontal(margin), definite, phase);
}

float measure_intrinsic_width(
    const aether_layout_engine_s* engine, const StyleLookup* styles,
    aether_node_s* element, const BoxStyleSnapshot& style,
    aether_thicknessf padding, aether_thicknessf border, float maximum,
    aether_layout_result_s* result, aether_intrinsic_size_mode_e mode)
{
    const bool minimum = mode == aether_intrinsic_size_mode_e::min_content;
    const auto widths = measure_intrinsic_widths(engine, styles, element, style, padding, border,
        maximum, result, {minimum, !minimum});
    return minimum ? widths.min_content : widths.max_content;
}

float measure_intrinsic_height(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_layout_result_s* result,
    aether_node_s* element,
    const BoxStyleSnapshot& style,
    aether_thicknessf padding, aether_thicknessf border,
    float available_width)
{
    if (engine->scrollbar_classic) {
        const auto bar = layout_scrollbar_intrinsic_reserve(engine, result, element, style);
        padding.left += bar.left; padding.right += bar.right;
    }
    if(NativeTextAccess::owns(engine,element)) {
        const auto m=NativeTextAccess::measure(engine,element,style);
        return (m.run ? std::max(m.metrics.height,layout_used_line_height(engine,element,style)) : 0.f)
            +aether_thicknessf_vertical(padding)+aether_thicknessf_vertical(border);
    }
    if(initial_canvas_for(engine,element)) return canvas_size(engine,element,style,padding,border,available_width).height+aether_thicknessf_vertical(padding)+aether_thicknessf_vertical(border);
    const float content_width = std::max(0.f, available_width -
        aether_thicknessf_horizontal(padding) - aether_thicknessf_horizontal(border));
    if (is_opaque_single_line_control(element)) {
        return layout_atomic_control(engine, element, style, content_width, NAN, false, padding, border) +
            aether_thicknessf_vertical(padding) + aether_thicknessf_vertical(border);
    }

    if (style.grid) return measure_intrinsic_grid_height(engine, styles, element, style, padding, border, available_width, result);
    const bool flex = style.display == AETHER_DISPLAY_FLEX;
    const auto writing = layout_measures(styles, element);
    const bool row = flex && flex_axis(style.flex_direction, false, writing ? writing->writing_mode() : 0).horizontal;
    float content_height = 0.f;
    const auto add_height = [&](float height) {
        if (row) content_height = std::max(content_height, height);
        else content_height += height;
    };
    const auto measure_child = [&](aether_node_s* child) {
        const auto child_style = get_style(styles, child);
        const auto child_padding = resolve_padding_edges(engine, child_style.padding, content_width, child_style);
        const auto child_border = resolve_border_edges(engine, child_style, content_width);
        const auto child_margin = resolve_margin_edges(engine, child_style.margin, content_width, child_style);
        const bool percentage_height = layout_measure_has_percentage(layout_measures(styles, child), "height", child_style.height);
        float child_height = percentage_height ? NAN : resolve(engine, child_style.height, 0.f, child_style);
        if (std::isfinite(child_height)) {
            if (child_style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX) {
                child_height += aether_thicknessf_vertical(child_padding) + aether_thicknessf_vertical(child_border);
            }
        } else {
            child_height = measure_intrinsic_height(engine, styles, result, child, child_style,
                                                    child_padding, child_border, content_width);
        }
        add_height(child_height + aether_thicknessf_vertical(child_margin));
    };

    if (flex) {
        // Reuse this result's exact item sequence and synthetic overlay. Inline
        // elements, text wrappers and block elements are all real flex items.
        const auto& children = collect_flex_items(styles, result, element, style);
        for (auto* child : children) measure_child(child);
        if (!row && !children.empty()) {
            content_height += (children.size() - 1) * layout_used_gap(styles, element, style, style.flex_direction == AETHER_FLEX_DIRECTION_COLUMN || style.flex_direction == AETHER_FLEX_DIRECTION_COLUMN_REVERSE, 0.f, false);
        }
    } else {
        std::pmr::vector<inline_item_s> inline_items(b2_inline_policy(engine)?engine->html_ltr_bridge()->b2_resource():std::pmr::get_default_resource());
        inline_capitalization_context_s context;
        const auto flush_inline = [&]() {
            if (inline_items.empty()) return;
            add_height(measure_inline_items_height(
                engine, styles, inline_items, content_width, style, result, element));
            inline_items.clear();
        };
        if (!collect_anonymous_flex_text_items(element, style, inline_items)) {
            for (auto* child : element->children) {
                const auto role = append_inline_node(engine, styles, element, style, child, inline_items, context);
                if (role != inline_node_role_e::block_content) continue;
                flush_inline();
                measure_child(child);
            }
        }
        flush_inline();
    }
    return content_height + aether_thicknessf_vertical(padding) + aether_thicknessf_vertical(border);
}

static float measure_inline_items_height(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    const std::pmr::vector<inline_item_s>& items,
    float available_width,
    const BoxStyleSnapshot& parent_style,
    aether_layout_result_s* result, aether_node_s* owner)
{
    const bool source_units = uses_source_unit_resolver(engine, items, parent_style);
    const float line_minimum = std::max(1.f, layout_line_strut(engine, owner, parent_style));
    if (source_units) {
        auto emit = [](const auto&, const inline_line_summary&, float, inline_line_end,B2InlineResult*) {};
        return resolve_source_inline_lines(engine, items, parent_style.white_space,
            available_width, line_minimum, emit);
    }
    if (uses_hanging_line_resolver(engine, items)) {
        auto atomic = [&](size_t index, float) {
            const auto& item = items[index];
            const auto style = get_style(styles, item.element);
            const auto padding = resolve_padding_edges(engine, style.padding, available_width, style);
            const auto border = resolve_border_edges(engine, style, available_width);
            const float width = measure_child_natural_width(engine, styles, item.element,
                available_width, result, aether_intrinsic_size_mode_e::max_content,
                child_width_context_e::inline_height);
            const float height = measure_intrinsic_height(engine, styles, result, item.element,
                style, padding, border, available_width);
            return measured_inline_fragment{index, {}, {width, height, 0.f, false, false, style.white_space}, nullptr, {}};
        };
        auto emit = [](const auto&, const inline_line_summary&, float, inline_line_end) {};
        return resolve_hanging_inline_lines(engine, items, available_width, line_minimum, atomic, emit);
    }
    float line_height = line_minimum;
    float line_ascent = 0.f, line_descent = -std::numeric_limits<float>::infinity();
    float cursor_x = 0.f;
    float total_height = 0.f;
    break_pass_s break_pass;
    bool has_line_content = false;
    bool previous_collapsible_space = false;
    inline_edge_state edges;   // INL-01a: the same edge rules as the final layout

    auto finish_line = [&](bool forced) {
        if (has_line_content || forced)
            total_height += std::max(line_height, line_ascent + line_descent);
        cursor_x = 0.f;
        line_height = line_minimum;
        line_ascent = 0.f; line_descent = -std::numeric_limits<float>::infinity();
        has_line_content = false;
    };
    auto append_fragment = [&](float width, float height, bool whitespace,
                               bool discard_at_line_start, bool allow_wrap, float trail) {
        // Preserved spaces contribute width and metrics even at line start,
        // but retain their whitespace classification for soft wrapping.
        if (discard_at_line_start && !has_line_content) return false;
        const float lead = whitespace ? 0.f : edges.pending_lead();
        if (allow_wrap && !whitespace && has_line_content && cursor_x + lead + width + trail > line_fit_limit(available_width)) finish_line(false);
        if (!whitespace) cursor_x += edges.take_lead();
        cursor_x += width;
        line_height = std::max(line_height, height);
        has_line_content = true;
        return true;
    };

    for (const auto& item : items) {
        if (inline_item_skipped(engine, item)) continue;
        if (item.strut_event != inline_item_s::strut_event_e::none) {
            if (item.marker_edges) {
                if (item.strut_event == inline_item_s::strut_event_e::open) edges.open(engine, item, available_width, false);
                else cursor_x += edges.close();
            }
            continue;
        }
        if (item.is_line_break) {
            (void)edges.take_lead();
            finish_line(true);
            previous_collapsible_space = false;
            continue;
        }
        if (item.is_atomic) {
            const auto style = get_style(styles, item.element);
            const auto padding = resolve_padding_edges(engine, style.padding, available_width, style);
            const auto border = resolve_border_edges(engine, style, available_width);
            const float width = measure_child_natural_width(
                engine, styles, item.element, available_width, result, aether_intrinsic_size_mode_e::max_content,
                child_width_context_e::inline_height);
            const float height = measure_intrinsic_height(
                engine, styles, result, item.element, style, padding, border, available_width);
            append_fragment(width, height, false, false, true,
                edges.trail_lookahead(engine, items, static_cast<size_t>(&item - items.data())));
            previous_collapsible_space = false;
            continue;
        }
        const auto tokens = aether_tokenize_inline_text(item.text, item.style.white_space);
        for (const auto& token : tokens) {
            if (token.kind == aether_inline_text_token_kind_e::forced_break) {
                (void)edges.take_lead();
                finish_line(true);
                previous_collapsible_space = false;
                continue;
            }
            const bool collapsible = token.kind == aether_inline_text_token_kind_e::collapsible_space;
            // Carry collapse state across runs, just as final inline layout does.
            // Skip before measuring: a redundant space must not affect metrics.
            if (collapsible && previous_collapsible_space) continue;
            const bool whitespace = token.kind != aether_inline_text_token_kind_e::word;
            const auto measured = engine_measure_text_transport(engine, token.text.c_str(), &item.style, 0.f, item.element);
            const auto metrics = measured.metrics;
            // P0-06: the same break policy and piece loop as final inline layout.
            const bool allow_wrap = aether_white_space_allows_soft_wrap(item.style.white_space);
            const auto policy = allow_wrap && !whitespace ? item_break_policy(item) : tb::policy{};
            // INL-01a: same glue as the final layout (pending start edge before, end edges after the last token).
            const float glue_before = whitespace ? 0.f : edges.pending_lead();
            const float glue_after = !whitespace && &token == &tokens.back() ?
                edges.trail_lookahead(engine, items, static_cast<size_t>(&item - items.data())) : 0.f;
            const float glued_width = metrics.width + glue_before + glue_after;
            const bool atom_word = allow_wrap && !whitespace && cursor_x + glued_width > line_fit_limit(available_width) &&
                !policy.all_opportunity && lbk::has_opportunity(token.text, {policy.keep_all});
            if ((policy.active() || atom_word) && cursor_x + glued_width > line_fit_limit(available_width)) {
                const auto place_piece = [&](std::string_view, const aether::rendering::text::Measurement& piece, bool) {
                    cursor_x += edges.take_lead();
                    cursor_x += piece.metrics.width;
                    line_height = std::max(line_height, piece.metrics.height);
                    has_line_content = true;
                    line_ascent = std::max(line_ascent, piece.metrics.baseline);
                    line_descent = std::max(line_descent, piece.metrics.height - piece.metrics.baseline);
                };
                if (!policy.all_opportunity && !atom_word && has_line_content) finish_line(false);
                if (cursor_x + glued_width > line_fit_limit(available_width))
                    split_text_run(engine, item, token.text, measured, break_pass,
                        [&]() { return line_fit_limit(available_width) - cursor_x - edges.pending_lead(); }, [&]() { return has_line_content; },
                        place_piece, [&]() { finish_line(false); }, glue_after);
                else place_piece({}, measured, true);
                if (has_line_content) previous_collapsible_space = collapsible;
                continue;
            }
            // Match final inline layout: forced breaks remain unconditional, but
            // soft wrapping belongs to the text run rather than its parent.
            if (append_fragment(metrics.width, metrics.height, whitespace, collapsible,
                                aether_white_space_allows_soft_wrap(item.style.white_space), glue_after)) {
                // Accumulate only accepted text on its post-wrap line, using the
                // same baseline envelope as final layout without remeasurement.
                line_ascent = std::max(line_ascent, metrics.baseline);
                line_descent = std::max(line_descent, metrics.height - metrics.baseline);
            }
            if (has_line_content) previous_collapsible_space = collapsible;
        }
    }
    finish_line(false);
    return total_height;
}

static float checked_intrinsic_width(float value) {
    if (!std::isfinite(value))
        throw std::overflow_error("Non-finite intrinsic width contribution");
    return value;
}

struct intrinsic_child_width_s {
    intrinsic_widths_s border_box;
    float margins;
    // Reuse an already measured raw minimum. A specified width does not provide
    // this suggestion, even if its generic contribution happens to be smaller.
    float raw_min_content = NAN;
    aether_thicknessf padding;
    aether_thicknessf border;
};

static intrinsic_child_width_s measure_child_intrinsic_width_parts(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* child, float maximum,
    aether_layout_result_s* result,
    intrinsic_width_request_s request,
    child_width_context_e context)
{
    auto child_style = get_style(styles, child);
    const bool table_box = child_style.display == AETHER_DISPLAY_TABLE ||
        child_style.display == AETHER_DISPLAY_TABLE_ROW ||
        child_style.display == AETHER_DISPLAY_TABLE_CELL;
    // A descendant's percentage margins/padding are cyclic while calculating
    // its intrinsic contribution. Resolve against zero, preserving absolute
    // calc terms and signed margins. Keep maximum for all other measurements.
    // Table boxes retain their existing local policy, not their descendants'.
    const float edge_reference = context == child_width_context_e::intrinsic_contribution && !table_box
        ? 0.f : maximum;
    auto child_margin = resolve_margin_edges(engine, child_style.margin, edge_reference, child_style);
    const auto measures = layout_measures(styles, child);
    // A percentage width is indefinite while this intrinsic contribution is
    // calculated. CSS Sizing therefore treats it as auto at this stage.
    const bool percentage_dependent_width =
        layout_measure_has_percentage(measures, "width", child_style.width);
    const auto keyword = [&](const char* name) { return measures ? measures->intrinsic_keyword(name) : aether::css::intrinsic_size_keyword::none; };
    const bool intrinsic_keyword = keyword("width") != aether::css::intrinsic_size_keyword::none || keyword("min-width") != aether::css::intrinsic_size_keyword::none || keyword("max-width") != aether::css::intrinsic_size_keyword::none;
    const float specified = percentage_dependent_width || keyword("width") != aether::css::intrinsic_size_keyword::none
        ? NAN
        : resolve(engine, child_style.width, maximum, child_style);
    auto child_padding = resolve_padding_edges(engine, child_style.padding, edge_reference, child_style,
        context == child_width_context_e::intrinsic_contribution && !table_box
            ? padding_resolution_phase_e::intrinsic_cyclic : padding_resolution_phase_e::used);
    auto child_border  = resolve_border_edges(engine, child_style, maximum);
    if (child_style.display == AETHER_DISPLAY_TABLE) table_prepare_collapsed_borders(engine, styles, child, result);
    if (table_collapsed_border_override(result, child, child_border) && child_style.display == AETHER_DISPLAY_TABLE)
        child_padding = {};
    const float decorations = aether_thicknessf_horizontal(child_padding) +
                              aether_thicknessf_horizontal(child_border);
    const auto checked = checked_intrinsic_width;
    checked(decorations);

    // A constraint keyword needs independent raw sizes even with a definite
    // width. Never derive M/X from the already constrained contribution.
    intrinsic_widths_s raw;
    if (intrinsic_keyword) raw = measure_intrinsic_widths(engine, styles, child, child_style,
        child_padding, child_border, maximum, result, {true,true});
    const bool used_phase = context == child_width_context_e::inline_height;
    const auto phase_for = [&](bool minimum) { return used_phase ? intrinsic_keyword_phase_e::used : minimum ? intrinsic_keyword_phase_e::min_contribution : intrinsic_keyword_phase_e::max_contribution; };
    intrinsic_widths_s widths;
    float raw_min_content = NAN;
    if (std::isfinite(specified)) {
        const float width = (child_style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX)
            ? specified + aether_thicknessf_horizontal(child_padding) + aether_thicknessf_horizontal(child_border)
            : specified;
        widths = {width, width};
    } else {
        widths = intrinsic_keyword ? raw : measure_intrinsic_widths(engine, styles, child, child_style,
                                         child_padding, child_border, maximum, result, request);
        if (keyword("width") != aether::css::intrinsic_size_keyword::none) {
            if (request.minimum) widths.min_content = resolve_intrinsic_keyword(keyword("width"), "width", raw, maximum, aether_thicknessf_horizontal(child_margin), used_phase, phase_for(true));
            if (request.maximum) widths.max_content = resolve_intrinsic_keyword(keyword("width"), "width", raw, maximum, aether_thicknessf_horizontal(child_margin), used_phase, phase_for(false));
        }
        if (request.minimum) raw_min_content = widths.min_content;
    }
    // Validate before clamping: a finite max must not disguise overflow in the
    // preferred/intrinsic size or its conversion to a border-box contribution.
    if (request.minimum) checked(widths.min_content);
    if (request.maximum) checked(widths.max_content);
    // TABLES T2: a TABLE (not its rows / cells) now takes part in the min-width / max-width clamp like any block and then keeps its
    // min-content (GRIDMIN) as a floor (Blink length_utils.cc:799 "Tables can't shrink below their min-intrinsic size": Chrome 159
    // table{min-width:300px} contributes 300, table{max-width:80px} still contributes its 230 min-content).
    const bool table_element = child_style.display == AETHER_DISPLAY_TABLE;
    if (!table_box || table_element) {
        // This is a descendant's contribution, not the raw intrinsic size of
        // the flex root. Table boxes retain their existing sizing policy; the
        // exclusion is local, after recursively measuring their descendants.
        // Ordinary inline descendants are flattened by the inline collector;
        // inline elements reaching here as flex items are blockified for sizing.
        const auto border_limit = [&](float value) {
            return checked(value + (child_style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX
                ? decorations : 0.f));
        };
        // Intrinsic percentage bases are indefinite. A percentage maximum
        // remains unbounded, including calc(0% + Xpx) recorded in the metadata.
        // A percentage minimum uses zero, retaining calc's absolute component.
        const float max_width = keyword("max-width") != aether::css::intrinsic_size_keyword::none ||
            layout_measure_has_percentage(measures, "max-width", child_style.max_width)
            ? NAN : resolve(engine, child_style.max_width, 0.f, child_style);
        const float min_width = keyword("min-width") != aether::css::intrinsic_size_keyword::none
            ? NAN : resolve(engine, child_style.min_width, 0.f, child_style);
        const float max_border = std::isfinite(max_width) ? border_limit(max_width) : NAN;
        const float min_border = std::isfinite(min_width) ? border_limit(min_width) : NAN;
        const auto clamp = [&](float width, intrinsic_keyword_phase_e phase) {
            const float upper = keyword("max-width") != aether::css::intrinsic_size_keyword::none
                ? resolve_intrinsic_keyword(keyword("max-width"), "max-width", raw, maximum, aether_thicknessf_horizontal(child_margin), used_phase, phase) : max_border;
            const float lower = keyword("min-width") != aether::css::intrinsic_size_keyword::none
                ? resolve_intrinsic_keyword(keyword("min-width"), "min-width", raw, maximum, aether_thicknessf_horizontal(child_margin), used_phase, phase) : min_border;
            if (std::isfinite(upper)) width = std::min(width, upper);
            if (std::isfinite(lower)) width = std::max(width, lower);
            return std::max(decorations, width);
        };
        if (request.minimum) widths.min_content = clamp(widths.min_content, phase_for(true));
        if (request.maximum) widths.max_content = clamp(widths.max_content, phase_for(false));
        if (table_element) {
            const auto grid = measure_table_grid(engine, styles, child, maximum, decorations, false, result);
            if (request.minimum) widths.min_content = std::max(widths.min_content, grid.min_content);
            if (request.maximum) widths.max_content = std::max(widths.max_content, grid.min_content);
        }
    }
    return {widths, checked(aether_thicknessf_horizontal(child_margin)), raw_min_content,
            child_padding, child_border};
}

intrinsic_widths_s measure_child_natural_widths(
    const aether_layout_engine_s* engine, const StyleLookup* styles,
    aether_node_s* child, float maximum, aether_layout_result_s* result,
    intrinsic_width_request_s request, child_width_context_e context) {
    const auto natural = measure_child_intrinsic_width_parts(
        engine, styles, child, maximum, result, request, context);
    intrinsic_widths_s widths;
    // Signed margins contribute once, outside the size constraints.
    if (request.minimum) widths.min_content = checked_intrinsic_width(natural.border_box.min_content + natural.margins);
    if (request.maximum) widths.max_content = checked_intrinsic_width(natural.border_box.max_content + natural.margins);
    return widths;
}

float measure_child_natural_width(
    const aether_layout_engine_s* engine, const StyleLookup* styles,
    aether_node_s* child, float maximum, aether_layout_result_s* result,
    aether_intrinsic_size_mode_e mode, child_width_context_e context) {
    const bool minimum = mode == aether_intrinsic_size_mode_e::min_content;
    const auto widths = measure_child_natural_widths(engine, styles, child, maximum,
        result, {minimum, !minimum}, context);
    return minimum ? widths.min_content : widths.max_content;
}

static float select_intrinsic_flex_item_width(
    const aether_layout_engine_s* engine, const StyleLookup* styles,
    aether_node_s* child, float maximum, aether_layout_result_s* result,
    float contribution, intrinsic_child_width_s& natural, intrinsic_keyword_phase_e phase) {
    const auto child_style = get_style(styles, child);
    const bool table_box = child_style.display == AETHER_DISPLAY_TABLE ||
        child_style.display == AETHER_DISPLAY_TABLE_ROW || child_style.display == AETHER_DISPLAY_TABLE_CELL;
    // Tables retain their individual natural contribution. Signed margins are
    // added by the caller exactly once, after C/H selection.
    if (table_box) return contribution;

    const auto measures = layout_measures(styles, child);
    aether_css_length basis_length;
    const char* basis_property;
    if (child_style.flex_basis.kind == AETHER_FLEX_BASIS_LENGTH) {
        basis_length = child_style.flex_basis.length;
        basis_property = "flex-basis";
    } else if (child_style.flex_basis.kind == AETHER_FLEX_BASIS_AUTO) {
        basis_length = child_style.width;
        basis_property = "width";
    } else {
        return contribution;
    }
    const auto keyword = [&](const char* property) { return measures ? measures->intrinsic_keyword(property) : aether::css::intrinsic_size_keyword::none; };
    const bool keyword_basis = keyword(basis_property) != aether::css::intrinsic_size_keyword::none;
    // A probing maximum never makes a percentage basis definite, even when
    // calc simplification removed a zero-percent term from the scalar value.
    if ((!keyword_basis && basis_length.unit == AETHER_CSS_UNIT_AUTO) ||
        layout_measure_has_percentage(measures, basis_property, basis_length))
        return contribution;

    // Reuse the exact edges used by C: percentage padding is cyclic, while
    // borders retain the existing natural-contribution resolution policy.
    const auto padding = natural.padding;
    const auto border = natural.border;
    const float decoration = checked_intrinsic_width(
        aether_thicknessf_horizontal(padding) + aether_thicknessf_horizontal(border));
    const auto border_size = [&](aether_css_length length, const char* property = nullptr) {
        // Ciclo 16 (n1 B4): el bypass contextual (resolve_contextual_math, abajo)
        // no aplica dpi_scale a los literales px — ver resolve_padding_edges.
        if (property && keyword(property) != aether::css::intrinsic_size_keyword::none)
            return measure_keyword_border_width(engine, styles, child, child_style, property, maximum, false, result, phase);
        float used;
        const auto tree = measures && property ? measures->contextual_tree(property) : aether::css::math_tree{};
        if (tree) {
            double value = 0.;
            if (!aether::css::resolve_contextual_math(tree, 0., value) ||
                !std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max())
                throw std::overflow_error("Invalid intrinsic contextual flex basis");
            used = static_cast<float>(value);
        } else used = resolve(engine, length, 0.f, child_style);
        if (length.unit == AETHER_CSS_UNIT_AUTO) return NAN;
        return checked_intrinsic_width(std::max(0.f, used) +
            (child_style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX ? decoration : 0.f));
    };
    const float base = border_size(basis_length, basis_property);
    if (!aether_intrinsic_flex_needs_hypothetical(contribution, base, true,
            child_style.flex_grow, child_style.flex_shrink))
        return contribution;

    // Only a selected replacement needs H or a raw min-content walk. Do not
    // measure the generic contribution again: its min/max clamps are not the
    // automatic minimum's content-size suggestion.
    aether_flex_item_input_s item{};
    item.main_decoration_size = decoration;
    item.min_main_size = border_size(child_style.min_width, "min-width");
    item.max_main_size = layout_measure_has_percentage(measures, "max-width", child_style.max_width)
        ? NAN : border_size(child_style.max_width, "max-width");
    if (child_style.min_width.unit == AETHER_CSS_UNIT_AUTO && keyword("min-width") == aether::css::intrinsic_size_keyword::none) {
        item.automatic_minimum.is_scroll_container =
            flex_automatic_minimum_is_zero_for_overflow(child_style.overflow_x);
        if (!item.automatic_minimum.is_scroll_container) {
            if (!std::isfinite(natural.raw_min_content)) {
                natural.raw_min_content = checked_intrinsic_width(measure_intrinsic_width(
                    engine, styles, child, child_style, padding, border, maximum, result,
                    aether_intrinsic_size_mode_e::min_content));
            }
            item.automatic_minimum.content_size_suggestion = natural.raw_min_content;
            item.automatic_minimum.specified_size_suggestion =
                layout_measure_has_percentage(measures, "width", child_style.width)
                    ? NAN : border_size(child_style.width, "width");
            item.automatic_minimum.max_main_size = item.max_main_size;
        }
    }
    return aether_flex_resolve_hypothetical_size(base, item);
}

static intrinsic_widths_s measure_intrinsic_flex_widths(
    const aether_layout_engine_s* engine, const StyleLookup* styles,
    aether_node_s* element, const BoxStyleSnapshot& style,
    aether_thicknessf padding, aether_thicknessf border, float maximum,
    aether_layout_result_s* result, intrinsic_width_request_s request)
{
    const auto writing = layout_measures(styles, element);
    const bool column = !flex_axis(style.flex_direction, false, writing ? writing->writing_mode() : 0).horizontal;
    const bool wrap_row = !column && style.flex_wrap;
    // A wrapping maximum has an independent, natural min-content floor. Never
    // derive that floor from H, or run a second recursive walk at each level.
    if (wrap_row && request.maximum) request.minimum = true;
    const auto& children = collect_flex_items(styles, result, element, style);
    std::vector<float> minimums, maximums;
    if (request.minimum) minimums.reserve(children.size());
    if (request.maximum) maximums.reserve(children.size());
    for (auto* child : children) {
        auto natural = measure_child_intrinsic_width_parts(engine, styles, child, maximum,
            result, request, child_width_context_e::intrinsic_contribution);
        if (request.minimum) {
            const float width = !column && !wrap_row
                ? select_intrinsic_flex_item_width(engine, styles, child, maximum, result,
                    natural.border_box.min_content, natural, intrinsic_keyword_phase_e::min_contribution)
                : natural.border_box.min_content;
            minimums.push_back(checked_intrinsic_width(width + natural.margins));
        }
        if (request.maximum) {
            const float width = !column
                ? select_intrinsic_flex_item_width(engine, styles, child, maximum, result,
                    natural.border_box.max_content, natural, intrinsic_keyword_phase_e::max_contribution)
                : natural.border_box.max_content;
            maximums.push_back(checked_intrinsic_width(width + natural.margins));
        }
    }
    intrinsic_widths_s widths;
    const float gap = layout_used_gap(styles, element, style, style.flex_direction == AETHER_FLEX_DIRECTION_COLUMN || style.flex_direction == AETHER_FLEX_DIRECTION_COLUMN_REVERSE, 0.f, false);
    if (request.minimum) widths.min_content = aether_intrinsic_flex_main_contribution(
        minimums, column, style.flex_wrap, gap, aether_intrinsic_size_mode_e::min_content);
    if (request.maximum) widths.max_content = aether_intrinsic_flex_main_contribution(
        maximums, column, style.flex_wrap, gap, aether_intrinsic_size_mode_e::max_content,
        wrap_row ? widths.min_content : 0.f);
    // Decoration belongs to the root once, after the content minimum floor.
    // Validate before a caller's finite max-width could disguise overflow.
    const float decoration = checked_intrinsic_width(
        aether_thicknessf_horizontal(padding) + aether_thicknessf_horizontal(border));
    if (request.minimum) widths.min_content = checked_intrinsic_width(widths.min_content + decoration);
    if (request.maximum) widths.max_content = checked_intrinsic_width(widths.max_content + decoration);
    return widths;
}

/* ══════════════════════════════════════════════════════════════════════
   C ABI implementation
   ══════════════════════════════════════════════════════════════════════ */

static void validate_used_geometry(const aether_layout_result_s* result) {
    const auto rect_valid = [](aether_rectf r, bool sized) {
        return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.width) && std::isfinite(r.height) &&
            (!sized || (r.width >= 0.f && r.height >= 0.f));
    };
    for (const auto* box : result->allocated_boxes) {
        if (!rect_valid(box->border_box, true) || !rect_valid(box->padding_box, true) ||
            !rect_valid(box->content_box, true) || !rect_valid(box->margin_box, false))
            throw std::overflow_error("Invalid used box geometry");
        for (const auto value : {box->scroll.scrollable_overflow_x, box->scroll.scrollable_overflow_y,
             box->scroll.scroll_offset_x, box->scroll.scroll_offset_y, box->visual_opacity,
             box->used_border.left, box->used_border.top, box->used_border.right, box->used_border.bottom})
            if (!std::isfinite(value)) throw std::overflow_error("Non-finite used visual geometry");
        if (box->visual_sample_valid) {
            const auto& m = box->visual_transform;
            for (const auto value : {m.m11,m.m12,m.m21,m.m22,m.dx,m.dy})
                if (!std::isfinite(value)) throw std::overflow_error("Non-finite visual transform");
        }
    }
}

static std::unordered_set<aether_node_s*> effective_fixed_containers(
    const StyleLookup* styles, const std::unordered_set<aether_node_s*>& active) {
    std::unordered_set<aether_node_s*> effective;
    const auto version = styles ? styles->selected_version() : aether::style::MapVersionRef{};
    if (version) for (const auto& entry : version->backing()->entries()) {
        const auto& record = entry.second;
        auto* node = record->node();
        const auto& identity = record->node_lifetime();
        if (identity && (identity->owner != node || !identity->alive || !identity->attached)) continue;
        const auto style = record->style_view();
        if (node && node->type == AETHER_NODE_ELEMENT && !node->anonymous_flex_owner &&
            (!style.transforms().empty() || !style.backdrop_filters().empty() || active.count(node)))
            effective.insert(node);
    }
    return effective;
}

extern "C" {

AETHER_API aether_status_t aether_layout_create(
    aether_text_measurer_fn text_measurer, void* text_measurer_data,
    aether_layout_engine_t* out_engine)
{
    if (!out_engine) return AETHER_ERROR_NULL_ARG;
    auto* e = new(std::nothrow) aether_layout_engine_s();
    if (!e) return AETHER_ERROR_OUT_OF_MEMORY;
    e->text_measurer = text_measurer;
    e->text_measurer_data = text_measurer_data;
    *out_engine = e;
    return AETHER_OK;
}

AETHER_API void aether_layout_destroy(aether_layout_engine_t engine) {
    delete engine;
}

AETHER_API aether_status_t aether_layout_prepare_transition_context(
    aether_layout_engine_t engine, aether_transition_runtime_t runtime,
    aether_style_map_t current_styles, aether_layout_result_t previous_layout,
    aether_bool_t* out_changed) {
    if (out_changed) *out_changed = AETHER_FALSE;
    if (!engine || !current_styles || !out_changed) return AETHER_ERROR_NULL_ARG;
    try {
        auto active = aether_active_transform_owners(runtime);
        const StyleLookup lookup(aether::style::pin_style_map(current_styles), nullptr, {});
        const auto effective = effective_fixed_containers(&lookup, active);
        *out_changed = !previous_layout || !previous_layout->effective_context_enabled ||
            effective != previous_layout->effective_fixed_container_nodes;
        engine->prepared_active_nodes = std::move(active);
        engine->transition_context_prepared = true;
        return AETHER_OK;
    } catch (const aether::layout::b2::LimitExceeded&) { return AETHER_ERROR_LIMIT_EXCEEDED; }
    catch (const std::bad_alloc&) { return AETHER_ERROR_OUT_OF_MEMORY; }
}

AETHER_API aether_status_t aether_layout_layout(
    aether_layout_engine_t engine, aether_doc_t doc, aether_style_map_t source_styles,
    float viewport_width, float viewport_height,
    aether_scroll_offset_fn scroll_fn, void* scroll_data,
    aether_layout_result_t* out_result)
{
    if (!engine) return AETHER_ERROR_NULL_ARG;
    if (engine->layout_in_progress) return AETHER_ERROR_INVALID_STATE;
    engine->layout_in_progress = true;
    engine->font_metrics_cache.clear();   // V1a: one host answer per distinct font and layout call
    g_atom_memo.metrics.clear();
    struct layout_scope_s { aether_layout_engine_s* e; ~layout_scope_s() { e->layout_in_progress = false; } } layout_scope{engine};
    const bool prepared = std::exchange(engine->transition_context_prepared, false);
    auto active = std::move(engine->prepared_active_nodes);
    engine->prepared_active_nodes.clear();
    if (!out_result || !doc) return AETHER_ERROR_NULL_ARG;
    const auto version = aether::style::pin_style_map(source_styles);
    if (!aether::style::structure_valid(version.get()) || !aether::style::inputs_current(version.get())) return AETHER_ERROR_INVALID_STATE;
    if (version && version->contextual() && (version->document_lifetime() != doc->identity || version->document_identity() != aether_node_identity(doc))) return AETHER_ERROR_INVALID_STATE;
    const auto document_identity = doc->identity;
    const auto document_structure_epoch = document_identity->structure_epoch;
    const CallbackEpochGuard operation_guard(document_identity);
    if (!std::isfinite(viewport_width) || !std::isfinite(viewport_height) || viewport_width <= 0 || viewport_height <= 0) return AETHER_ERROR_INVALID_STATE;

    engine->scroll_offset_fn = scroll_fn;
    engine->scroll_offset_data = scroll_data;
    engine->viewport_width = viewport_width;
    engine->viewport_height = viewport_height;

    auto* result = new(std::nothrow) aether_layout_result_s();
    if (!result) return AETHER_ERROR_OUT_OF_MEMORY;
    result->viewport = {viewport_width, viewport_height};
    result->scale_quarters = engine->scale_quarters;
    result->scrollbar_classic = engine->scrollbar_classic;
    result->abandoned = true;
    struct measure_scope_s { aether_layout_engine_s* e; ~measure_scope_s() { g_atom_memo.metrics.clear(); NativeTextAccess::clear(e); e->measure_styles = nullptr; e->measure_document.reset(); } } measure_scope{engine};
    try {
    const auto text_selection = engine->text_selection();
    if(text_selection && ((text_selection->mode==aether::rendering::text::MeasurementMode::native &&
        (!text_selection->provider || !text_selection->font || engine->text_measurer || engine->contextual_text_measurer)) ||
        (text_selection->mode==aether::rendering::text::MeasurementMode::legacy &&
        (text_selection->provider || text_selection->font))))
        throw std::invalid_argument("invalid text measurement selection");
    aether::style::FrozenStyleRef defaults;
    const auto default_flat = aether_computed_style_default();
    const auto default_status = aether::style::freeze_style(default_flat, defaults);
    if (default_status == AETHER_ERROR_OUT_OF_MEMORY) throw std::bad_alloc();
    if (default_status != AETHER_OK) throw std::runtime_error("Invalid default style");
    result->build_overlay = std::make_unique<aether::layout::MutableLayoutOverlay>();
    result->assets = std::make_shared<const aether::layout::LayoutAssets>(version, nullptr, defaults, document_identity, document_structure_epoch);
    const StyleLookup build_lookup(version, result->build_overlay.get(), defaults);
    const auto* styles = &build_lookup;
    engine->measure_styles = styles;
    engine->measure_document = document_identity;
    NativeTextAccess::begin(engine,doc,*styles);
    prepare_initial_canvas(engine,doc);
    if (version && version->contextual()) {
        for (const auto& entry : version->backing()->entries()) {
            if (!entry.second->measures()) continue;
            const auto& document = entry.second->measures()->document().values();
            if (document.viewport_width != viewport_width || document.viewport_height != viewport_height)
                throw std::runtime_error("Layout viewport differs from style document");
            break;
        }
    }
    const auto freeze_assets = [&]() {
        auto assets = std::make_shared<const aether::layout::LayoutAssets>(version, result->build_overlay->freeze(), defaults, document_identity, document_structure_epoch);
        result->assets = std::move(assets);
        result->build_overlay.reset();
    };
    result->effective_context_enabled = prepared || (version && version->contextual());
    if (result->effective_context_enabled) {
        try { result->effective_fixed_container_nodes = effective_fixed_containers(styles, active); }
        catch (const aether::layout::b2::LimitExceeded&) { delete result; return AETHER_ERROR_LIMIT_EXCEEDED; }
        catch (const std::bad_alloc&) { delete result; return AETHER_ERROR_OUT_OF_MEMORY; }
    }

    // Find root element (using C API from document_node.cpp)
    aether_node_s* root_el = aether_doc_get_body(doc);
    if (!root_el) root_el = aether_doc_get_document_element(doc);
    if (!root_el) { freeze_assets(); result->abandoned = false; *out_result = result; return AETHER_OK; } // empty doc

    auto root_style = get_style(styles, root_el);
    engine->root_font_size = get_style(styles, aether_doc_get_document_element(doc)).font_size;
    result->root_font_size = engine->root_font_size;

    // CSS Overflow 3.3 viewport propagation. The root (html) overflow applies
    // to the viewport; when html is visible in both axes and a body child is
    // laid out, the body's overflow propagates instead. The propagated element
    // keeps its own used overflow for paint, and visible on the viewport is
    // interpreted as auto — so a page with no overflow rule scrolls by default.
    aether_node_s* html_el = aether_doc_get_document_element(doc);
    aether_node_s* overflow_source = root_el;
    if (html_el && html_el != root_el) {
        const auto html_style = get_style(styles, html_el);
        const bool html_visible =
            html_style.overflow_x == AETHER_OVERFLOW_VISIBLE &&
            html_style.overflow_y == AETHER_OVERFLOW_VISIBLE;
        if (!html_visible) {
            overflow_source = html_el;
        } else if (root_style.display == AETHER_DISPLAY_NONE) {
            overflow_source = html_el;
        }
    }
    const auto source_style = get_style(styles, overflow_source);
    result->viewport_overflow_x = source_style.overflow_x;
    result->viewport_overflow_y = source_style.overflow_y;
    if (result->viewport_overflow_x == AETHER_OVERFLOW_VISIBLE)
        result->viewport_overflow_x = AETHER_OVERFLOW_AUTO;
    if (result->viewport_overflow_y == AETHER_OVERFLOW_VISIBLE)
        result->viewport_overflow_y = AETHER_OVERFLOW_AUTO;

    struct translation_scope_s {
        aether_layout_result_s* result;
        aether::rendering::html_ltr::B2TranslationSink* sink;
        translation_scope_s(aether_layout_result_s* r, aether::rendering::html_ltr::B2TranslationSink* s)
            : result(r), sink(s) { if(sink) { sink->begin(result); result->b2_translation_sink=sink; } }
        void close() noexcept { if(sink) { result->b2_translation_sink=nullptr; sink->end(result); sink=nullptr; } }
        ~translation_scope_s() { close(); }
    } translation_scope{result, engine->html_ltr_bridge() ? engine->html_ltr_bridge()->b2_translation_sink() : nullptr};
    // [2]: the root element's own overflow is the one that propagated to the viewport.
    const int32_t viewport_overflow[3] = {result->viewport_overflow_x, result->viewport_overflow_y,
                                          overflow_source == root_el ? 1 : 0};
    // SCROLL-GUTTER: the viewport's own scrollbars (classic model). The overflow source (html, else body) decides the bars
    // (visible -> auto already applied above); the bars shrink the initial containing block, `vw`/`innerWidth` keep the bar
    // (Chrome: body 763 at innerWidth 778). Blink LayoutView::HypotheticalScrollbarThickness + the same relayout loop.
    // Only the vertical bar is modelled on the viewport (a horizontal one would also change the viewport height).
    scrollbar_plan_s viewport_plan;
    scrollbar_reserve_s viewport_reserve;
    if (engine->scrollbar_classic) {
        // overflow comes from the viewport-defining element; scrollbar-width / -gutter / -color / ::-webkit-scrollbar and the
        // direction propagate from the root element (Blink StyleResolver::PropagateStyleToViewport).
        // A fragment document (markup without <html>) has no root element in that sense: fall back to the overflow source.
        auto source = get_style(styles, html_el && html_el->tag_name == "html" ? html_el : overflow_source);
        source.overflow_x = result->viewport_overflow_x;
        source.overflow_y = result->viewport_overflow_y;
        viewport_plan = layout_scrollbar_plan(engine, source);
        if (viewport_plan.possible) {
            viewport_reserve = viewport_plan.static_reserve;
            viewport_reserve.inset.bottom = 0.f; // see above
            viewport_reserve.bars &= ~uint8_t(2);
        }
    }
    aether_layout_box_s* root_box = nullptr;
    for (int attempt = 0;; ++attempt) {
        const float vp_width = std::max(0.f, viewport_width - viewport_reserve.inset.left - viewport_reserve.inset.right);
        root_box = layout_element(engine, styles, root_el,
                                  {viewport_reserve.inset.left, 0, vp_width, viewport_height}, viewport_height,
                                  0, true,
                                  0, false, 0, forced_height_kind_e::none, false, result,
                                  viewport_overflow);
        result->root = root_box;
        // G5b: the body's margin collapses with its first/last in-flow child (html is the root BFC and does not collapse
        // with it). layout_element placed the body border box at its own margin; move it to the collapsed margin and make
        // the document extent contain the collapsed top and bottom margins.
        // (The root's own relative offset is a visual translation and must survive: use the normal-flow margin box.)
        if (normal_flow_margin_box(root_box).y != 0.f) offset_root_box(root_box, -normal_flow_margin_box(root_box).y);
        if (root_box->scroll_completion_flags & LAYOUT_SCROLL_VALID) {
            const auto flow_margin_box = normal_flow_margin_box(root_box);
            const float document_bottom = flow_margin_box.y + flow_margin_box.height;
            const float content_top = root_box->content_box.y;
            if (std::isfinite(document_bottom) && std::isfinite(root_box->scroll_base_height)) {
                root_box->scroll_flow_height = std::max(root_box->scroll_flow_height, document_bottom - content_top);
                root_box->scroll_base_height = viewport_height - content_top;
                layout_recompute_saved_scroll(root_box);
            }
        }
        // round(scroll extent) > round(client extent) (paint_layer_scrollable_area.cc:1401): the viewport is integral.
        const bool need_v = viewport_plan.possible && viewport_plan.auto_y && viewport_plan.thick_v > 0.f &&
            !(viewport_reserve.bars & 1) && root_box->scroll.scrollable_overflow_y >= .5f;
        if (!need_v || attempt >= 1) break;
        result->discard_box_tree(root_box);
        layout_scrollbar_add_bar(viewport_plan, viewport_reserve, true);
    }
    result->viewport_reserve = viewport_reserve.inset;
    result->viewport_bars = viewport_reserve.bars;
    layout_finalize_fixed_containers(engine, styles, result);
    if (!aether::style::structure_valid(version.get()) || !operation_guard.valid()) {
        translation_scope.close(); delete result; return AETHER_ERROR_INVALID_STATE;
    }
    NativeTextAccess::finish(engine);
    NativeTextAccess::clear(engine);
    freeze_assets();
    if (version && version->contextual()) {
        const auto status = aether_contextual_transition_finalize_layout(result, nullptr);
        if (status != AETHER_OK) { translation_scope.close(); delete result; return status; }
    }
    validate_used_geometry(result);
    translation_scope.close();
    result->build_hit_order_cache();
    result->abandoned = false;
    *out_result = result;
    return AETHER_OK;
    } catch (const aether::layout::b2::LimitExceeded&) {
        result->abandoned=true;delete result;return AETHER_ERROR_LIMIT_EXCEEDED;
    } catch (const aether::layout::b2::InvalidLedger&) {
        result->abandoned=true;delete result;return AETHER_ERROR_INTERNAL;
    } catch (const std::bad_alloc&) {
        result->abandoned = true; delete result; return AETHER_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        result->abandoned = true; delete result; return AETHER_ERROR_INVALID_STATE;
    }
}

AETHER_API aether_status_t aether_layout_set_scrollbar_model(aether_layout_engine_t engine, const aether_scrollbar_model_t* model) {
    if (!engine || !model) return AETHER_ERROR_NULL_ARG;
    if (engine->layout_in_progress) return AETHER_ERROR_INVALID_STATE;
    if (model->size < sizeof(aether_scrollbar_model_t) || (model->classic != 0 && model->classic != 1) ||
        !std::isfinite(model->auto_px) || model->auto_px < 0.f || model->auto_px > 64.f)
        return AETHER_ERROR_INVALID_ARGUMENT;
    engine->scrollbar_classic = model->classic == 1;
    engine->scrollbar_auto_px = model->auto_px;
    return AETHER_OK;
}
AETHER_API aether_status_t aether_layout_set_font_metrics(aether_layout_engine_t engine, aether_font_metrics_fn fn, void* user_data) {
    if (!engine) return AETHER_ERROR_NULL_ARG;
    if (engine->layout_in_progress) return AETHER_ERROR_INVALID_STATE;
    engine->font_metrics_fn = fn;
    engine->font_metrics_data = fn ? user_data : nullptr;
    engine->font_metrics_cache.clear();
    return AETHER_OK;
}
AETHER_API void aether_layout_set_text_measure_options(aether_layout_engine_t engine, uint32_t options) {
    if (!engine || engine->layout_in_progress) return;
    engine->text_measure_options = options & AETHER_TEXT_MEASURE_OPTIONS_KNOWN;
}
AETHER_API void aether_layout_set_contextual_text_measurer(aether_layout_engine_t engine,
    aether_text_measurer_contextual_fn callback, void* data) {
    if (!engine) return;
    if (engine->layout_in_progress && engine->text_selection() &&
        engine->text_selection()->mode==aether::rendering::text::MeasurementMode::native) return;
    engine->contextual_text_measurer = callback;
    engine->contextual_text_measurer_data = data;
}

AETHER_API void aether_layout_result_destroy(aether_layout_result_t result) {
    if (result && --result->references == 0) delete result;
}

AETHER_API aether_layout_box_t aether_layout_result_get_root(aether_layout_result_t result) {
    if (!result) return nullptr;
    return result->root;
}

AETHER_API int32_t aether_layout_result_get_viewport_overflow_x(aether_layout_result_t result) {
    return result ? result->viewport_overflow_x : AETHER_OVERFLOW_VISIBLE;
}

AETHER_API int32_t aether_layout_result_get_viewport_overflow_y(aether_layout_result_t result) {
    return result ? result->viewport_overflow_y : AETHER_OVERFLOW_VISIBLE;
}

AETHER_API aether_layout_box_t aether_layout_result_find_primary_box(aether_layout_result_t result, aether_node_t element) {
    if (!result || !element) return nullptr;
    return result->find_primary_box(element);
}

// INL-01b: one record per (inline element, line), resolved against the CURRENT position of the anchor leaf box of its run.
AETHER_API int32_t aether_layout_result_get_inline_fragment_count(aether_layout_result_t result, aether_node_t element) {
    if (!result || !element) return 0;
    return static_cast<int32_t>(result->inline_fragments.count(element));
}
AETHER_API aether_status_t aether_layout_result_get_inline_fragment(aether_layout_result_t result, aether_node_t element, int32_t index, aether_inline_fragment_t* out) {
    if (!result || !element || !out) return AETHER_ERROR_NULL_ARG;
    if (out->size < sizeof(aether_inline_fragment_t)) return AETHER_ERROR_INVALID_ARGUMENT;
    inline_fragment_view_s view;
    if (index < 0 || !result->inline_fragments.get(element, static_cast<size_t>(index), view)) return AETHER_ERROR_INVALID_ARGUMENT;
    out->border_box = view.border_box; out->border = view.border; out->padding = view.padding;
    out->flags = view.flags; out->line = view.line;
    return AETHER_OK;
}

// The operation owns geometry and immutable versions independently from caller handles.
struct input_callback_context_s {
    const StyleLookup& lookup;
    aether_scroll_offset_fn callback;
    void* data;
    CallbackEpochGuard epochs;
    CallbackEpochGuard provenance_epochs;
    bool valid() const noexcept { return epochs.valid() && provenance_epochs.valid(); }
    input_callback_context_s(const StyleLookup& styles, aether_scroll_offset_fn fn, void* user_data)
        : lookup(styles), callback(fn), data(user_data), epochs(styles.document_lifetime()), provenance_epochs(styles.base_version()) {}
};
static bool input_record_alive(const aether::style::FrozenNodeRecord* record, const aether_node_s* node) {
    if (!record || !record->node_lifetime()) return true;
    const auto& identity = record->node_lifetime();
    return identity->owner == node && identity->alive && identity->attached;
}
static aether_scroll_offset_t checked_input_offsets(aether_node_t node, void* data) {
    auto& context = *static_cast<input_callback_context_s*>(data);
    // Historical input guards use base provenance, even for an external paint override.
    const auto& base = context.lookup.base_version();
    const auto record = base ? base->backing()->find_owner(node) : aether::style::FrozenNodeRef{};
    if (!input_record_alive(record.get(), node)) throw std::invalid_argument("retired input node");
    const auto offset = context.callback(node, context.data);
    if (!context.valid() || !input_record_alive(record.get(), node))
        throw std::invalid_argument("input callback changed document");
    return offset;
}
static bool live_input_owner(const StyleLookup& lookup, aether_node_t node) {
    if (!node) return true;
    const auto& base = lookup.base_version();
    if (!base || !base->contextual()) return true;
    const auto* record = base->backing()->find(node);
    return record && record->node_lifetime() && input_record_alive(record, node);
}
static aether_node_t hit_with_pin(aether_layout_result_t result, aether_style_map_t styles,
    float x, float y, aether_scroll_offset_fn offsets, void* user_data) {
    if (!result) return nullptr;
    LayoutOperationPin geometry(result);
    StyleOperationPin pin(result->assets, aether::style::pin_style_map(styles), styles != nullptr);
    if (!pin.structure_valid() || !pin.accepts_override()) return nullptr;
    const auto policy = styles ? BoxStylePolicy::effective_map : BoxStylePolicy::snapshot;
    input_callback_context_s context(pin.lookup(), offsets, user_data);
    auto* hit = geometry.geometry()->hit_test(x, y, pin.lookup(), policy,
        offsets ? checked_input_offsets : nullptr, offsets ? &context : user_data);
    return pin.structure_valid() && context.valid() && live_input_owner(pin.lookup(), hit) ? hit : nullptr;
}
AETHER_API aether_node_t aether_layout_result_hit_test(aether_layout_result_t result, float x, float y) {
    try { return hit_with_pin(result, nullptr, x, y, nullptr, nullptr); } catch (...) { return nullptr; }
}
AETHER_API aether_node_t aether_layout_result_hit_test_with_scroll_offsets(
    aether_layout_result_t result, float x, float y,
    aether_scroll_offset_fn offsets, void* user_data) {
    try { return hit_with_pin(result, nullptr, x, y, offsets, user_data); } catch (...) { return nullptr; }
}
AETHER_API aether_node_t aether_layout_result_hit_test_with_styles_and_scroll_offsets(
    aether_layout_result_t result, aether_style_map_t styles, float x, float y,
    aether_scroll_offset_fn offsets, void* user_data) {
    try { return hit_with_pin(result, styles, x, y, offsets, user_data); } catch (...) { return nullptr; }
}
AETHER_API aether_status_t aether_layout_result_hit_test_input(
    aether_layout_result_t result, aether_style_map_t current_styles, float x, float y,
    aether_scroll_offset_fn offsets, void* user_data,
    aether_input_hit_part_t* out_part, aether_node_t* out_owner) {
    if (out_part) *out_part = AETHER_INPUT_HIT_NONE;
    if (out_owner) *out_owner = nullptr;
    if (!result || !out_part || !out_owner) return AETHER_ERROR_NULL_ARG;
    LayoutOperationPin geometry(result);
    StyleOperationPin pin(result->assets, aether::style::pin_style_map(current_styles), current_styles != nullptr);
    if (!pin.structure_valid() || !pin.accepts_override()) return AETHER_ERROR_INVALID_STATE;
    try {
        const auto policy = current_styles ? BoxStylePolicy::effective_map : BoxStylePolicy::snapshot;
        input_callback_context_s context(pin.lookup(), offsets, user_data);
        const auto hit = layout_hit_test_input(geometry.geometry(), geometry.geometry()->root, pin.lookup(), policy, x, y,
            offsets ? checked_input_offsets : nullptr, offsets ? &context : user_data);
        if (!pin.structure_valid() || !context.valid() || !live_input_owner(pin.lookup(), hit.owner))
            return AETHER_ERROR_INVALID_STATE;
        *out_part = hit.part;
        *out_owner = hit.owner;
        return AETHER_OK;
    } catch (const aether::layout::b2::LimitExceeded&) { return AETHER_ERROR_LIMIT_EXCEEDED; }
    catch (const std::bad_alloc&) { return AETHER_ERROR_OUT_OF_MEMORY; }
    catch (...) { return AETHER_ERROR_INVALID_STATE; }
}

AETHER_API int32_t aether_layout_result_get_paint_order_count(aether_layout_result_t result) {
    return result ? static_cast<int32_t>(result->paint_order.size()) : 0;
}

AETHER_API aether_layout_box_t aether_layout_result_get_paint_order_box(aether_layout_result_t result, int32_t index) {
    if (!result || index < 0 || index >= static_cast<int32_t>(result->paint_order.size())) return nullptr;
    return result->paint_order[index];
}

/* ── LayoutBox queries ─────────────────────────────────────────────── */

AETHER_API int32_t aether_layout_box_get_kind(aether_layout_box_t box) {
    return box ? static_cast<int32_t>(box->kind) : -1;
}

AETHER_API float aether_layout_box_get_x(aether_layout_box_t box) {
    return box ? box->border_box.x : 0;
}
AETHER_API float aether_layout_box_get_y(aether_layout_box_t box) {
    return box ? box->border_box.y : 0;
}
AETHER_API float aether_layout_box_get_width(aether_layout_box_t box) {
    return box ? box->border_box.width : 0;
}
AETHER_API float aether_layout_box_get_height(aether_layout_box_t box) {
    return box ? box->border_box.height : 0;
}
AETHER_API aether_rectf aether_layout_box_get_margin_box(aether_layout_box_t box) {
    return box ? box->margin_box : aether_rectf{};
}
AETHER_API aether_rectf aether_layout_box_get_border_box(aether_layout_box_t box) {
    return box ? box->border_box : aether_rectf{};
}
AETHER_API aether_rectf aether_layout_box_get_padding_box(aether_layout_box_t box) {
    return box ? box->padding_box : aether_rectf{};
}
AETHER_API aether_rectf aether_layout_box_get_content_box(aether_layout_box_t box) {
    return box ? box->content_box : aether_rectf{};
}
AETHER_API aether_bool_t aether_layout_box_is_atomic(aether_layout_box_t box) {
    return box && box->is_atomic_control ? AETHER_TRUE : AETHER_FALSE;
}

AETHER_API char* aether_layout_box_get_text(aether_layout_box_t box) {
    if (!box || box->text.empty()) return nullptr;
    return aether::strdup(box->text.c_str());
}

AETHER_API aether_scroll_metrics_t aether_layout_box_get_scroll_metrics(aether_layout_box_t box) {
    return box ? box->scroll : aether_scroll_metrics_t{};
}
AETHER_API aether_scrollbar_geometry_t aether_layout_box_get_scrollbar_geometry(aether_layout_box_t box) {
    return box ? aether_resolve_scrollbar_geometry(*box) : aether_scrollbar_geometry_t{};
}
AETHER_API aether_scrollbar_geometry_t aether_layout_box_get_scrollbar_geometry_at_offset(
    aether_layout_box_t box,
    aether_scroll_offset_t offset) {
    return box ? aether_resolve_scrollbar_geometry(*box, offset) : aether_scrollbar_geometry_t{};
}
AETHER_API float aether_layout_box_get_scrollable_overflow_x(aether_layout_box_t box) {
    return box ? box->scroll.scrollable_overflow_x : 0;
}
AETHER_API float aether_layout_box_get_scrollable_overflow_y(aether_layout_box_t box) {
    return box ? box->scroll.scrollable_overflow_y : 0;
}
AETHER_API float aether_layout_box_get_scroll_offset_x(aether_layout_box_t box) {
    return box ? box->scroll.scroll_offset_x : 0;
}
AETHER_API float aether_layout_box_get_scroll_offset_y(aether_layout_box_t box) {
    return box ? box->scroll.scroll_offset_y : 0;
}
AETHER_API aether_node_t aether_layout_box_get_element(aether_layout_box_t box) {
    return box ? box->element : nullptr;
}
AETHER_API int32_t aether_layout_box_get_child_count(aether_layout_box_t box) {
    return box ? static_cast<int32_t>(box->children.size()) : 0;
}
AETHER_API aether_layout_box_t aether_layout_box_get_child(aether_layout_box_t box, int32_t index) {
    if (!box || index < 0 || index >= static_cast<int32_t>(box->children.size())) return nullptr;
    return box->children[index];
}

} // extern "C"
