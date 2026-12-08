/* ── Layout engine internal API ──────────────────────────────────────
   Shared declarations across the layout_*.cpp translation units.
   PRIVATE: never installed, never part of the public ABI. */

#pragma once

#include "layout_types.h"
#include "scrollbar_geometry.h"
#include "../abi/aether_abi.h"
#include "../dom/dom_types.h"
#include "../css/css_types.h"
#include "../css/grid_style.h"
#include "../css/border_utils.h"
#include "../css/text_transform.h"
#include "box_model.h"
#include "form_controls.h"
#include "inline_text.h"
#include "flex_resolver.h"
#include "flex_axis.h"
#include "intrinsic_sizing.h"
#include "../css/intrinsic_size_keyword.h"
#include "margin_adjacency.h"
#include "text_justify.h"
#include "table_layout.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <vector>

/* Internal to the layout engine. */
class detached_layout_scope_s {
public:
    explicit detached_layout_scope_s(aether_layout_result_s* result)
        : result_(result), previous_(result->records_boxes) {
        result_->records_boxes = false;
    }

    ~detached_layout_scope_s() { result_->records_boxes = previous_; }

    detached_layout_scope_s(const detached_layout_scope_s&) = delete;
    detached_layout_scope_s& operator=(const detached_layout_scope_s&) = delete;

private:
    aether_layout_result_s* result_;
    bool previous_;
};

/* Entry points and cross-file helpers. Definitions live in the concern
   modules; linkage is ordinary external (hidden by the shared-library
   visibility preset). */

// Available space remains numeric; percentage heights preserve initial definiteness.
using percentage_height_s = std::optional<float>;
enum class forced_height_kind_e { none, definite, indefinite };
bool length_depends_on_percentage(aether_css_length value);

// A content measurement changes sizing inputs only for this root and physical
// axis. Never mutate the stored style or inherit the exception into children.
// The same root may itself be a flex row, where height is its cross axis.
enum class intrinsic_axis_e { width, height };
struct intrinsic_measurement_s {
    const aether_node_s* root;
    intrinsic_axis_e axis;

    bool ignores(const aether_node_s* node, intrinsic_axis_e physical_axis) const {
        return root == node && axis == physical_axis;
    }
};

// Construction-only plan: boxes are owned by the result/parent, source items
// by this result's collector. Move existing vectors; never copy or reverse the
// tree. Placement waits for the same final content box used by completion.
struct flex_placement_plan_s {
    const std::vector<aether_node_s*>* children = nullptr;
    std::vector<aether_layout_box_s*> boxes;
    std::vector<aether_flex_line_s> lines;
    std::vector<float> cross_extents;
    // P0-05b: baseline alignment (empty when inactive). item_ascent[i] is NaN for items that do not participate;
    // line_max_ascent[l] is the largest participant ascent of line l (NaN when the line has none).
    std::vector<float> item_ascent;
    std::vector<float> line_max_ascent;
    // P0-05b: align-content for a wrapping container, from the grid sidecar (0 = normal/stretch).
    aether::css::grid_align align_content = aether::css::grid_align::normal;
    float gap = 0.f, cross_gap = 0.f;
};

// A row-owned continuation, never an owner or a cross-layout cache. Natural
// in-flow children remain attached; only the completion tail is deferred.
struct element_completion_s {
    aether_layout_box_s* box = nullptr;
    aether_thicknessf margin{}, padding{}, border{};
    aether_rectf containing_block{};
    percentage_height_s containing_height;
    flex_placement_plan_s flex_placement;
    // SCROLL-GUTTER: bars reserved between border and padding (zero in the overlay model).
    aether_thicknessf scrollbar_inset{};
    uint8_t scrollbar_bars = 0;
};
void layout_complete_element(const aether_layout_engine_s* engine,
    const StyleLookup* styles, const element_completion_s& completion,
    aether_rectf final_border, aether_layout_result_s* result,
    bool table_allocation = false);
void layout_recompute_saved_scroll(aether_layout_box_s* box);

aether_layout_box_s* layout_element(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* element,
    aether_rectf containing_block,
    percentage_height_s containing_height,
    float normal_flow_y,
    bool force_available_width,
    float forced_border_width,
    bool has_forced_border_width,
    float forced_border_height,
    forced_height_kind_e forced_height_kind,
    bool is_independent_layout_item,
    aether_layout_result_s* result,
    /* CSS Overflow 3.3: propagated viewport overflow used ONLY for the root
       box's scroll metrics. Null for every non-root element; the root's own
       computed overflow stays untouched (paint keeps the used value). */
    const int32_t* viewport_overflow_override = nullptr,
    element_completion_s* deferred_completion = nullptr,
    const intrinsic_measurement_s* intrinsic_measurement = nullptr,
    // OOF inset span for intrinsic keywords only; percentages use containing_block.
    float intrinsic_available_width = NAN);

// G5: what the block flow loop knows about the vertical margins at the two content edges of a block container.
// Filled only when `valid` (the ordinary block-flow path); the text-owner and anonymous-flex early returns leave it invalid.
struct flow_margin_result_s {
    bool valid = false;
    // Signed content extent from the content top to the end of the flow, including the margin that still trails the
    // last block (unclamped: parent/child collapsing subtracts lead/trail and clamps once).
    float extent = 0.f;
    // Collapsed margin set between the parent's content top and the first separator (first non-through block or
    // first non-empty line), including leading margin-through blocks. 0 when the first content is a line.
    float lead = 0.f;
    margin_set_s lead_set;
    // Collapsed margin set trailing the last block (0 when the flow ends with a line).
    float trail = 0.f;
    margin_set_s trail_set;
    // True when no separator exists at all: every in-flow child is a margin-through block (or there is none).
    bool through = false;
    // Collapsed margin set of the through chain (valid when `through`).
    float through_margin = 0.f;
    margin_set_s through_set;
    // The first/last separator is a block-level box that does not take part in parent/child collapsing (table, ...).
    bool lead_blocked = false;
    bool trail_blocked = false;
    // block_static_anchors recorded before the first separator keep their position (their static position is the
    // parent's content edge); only the later ones move with the lead.
    size_t lead_anchor_count = 0;
};

float layout_flow_children(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_layout_box_s* parent_box,
    aether_node_s* parent,
    aether_rectf content,
    percentage_height_s containing_height,
    const BoxStyleSnapshot& parent_style,
    aether_layout_result_s* result,
    flow_margin_result_s* margins = nullptr);

float layout_inline_items(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_layout_box_s* parent_box,
    const std::pmr::vector<inline_item_s>& items,
    float start_x, float start_y, float available_width,
    float available_height, percentage_height_s containing_height,
    const BoxStyleSnapshot& parent_style,
    aether_layout_result_s* result);

// Shared min/max-height resolution. reference is the containing block's
// semantic percentage height, never a flex container's numeric auto minimum.
float clamp_border_height(const aether_layout_engine_s* engine,
    const BoxStyleSnapshot& style, float height, float reference, float decorations,
    bool semantic_reference, aether_node_s* element);

// Keep the content-box round trip ordered: subtract/add padding and border
// separately. Grouping decorations changes observable float geometry/scroll.
inline float explicit_height_from_forced_border(const BoxStyleSnapshot& style,
    float height, float padding, float border) {
    return style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX
        ? std::max(0.f, height - padding - border) : height;
}

inline float border_height_from_explicit(const BoxStyleSnapshot& style,
    float height, float padding, float border) {
    return style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX
        ? height + padding + border : height;
}

void place_flex_children(const StyleLookup* styles,
    aether_layout_box_s* parent_box, const flex_placement_plan_s& plan,
    aether_rectf final_content);

float layout_flex_children(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_layout_box_s* parent_box,
    aether_node_s* parent,
    aether_rectf content,
    percentage_height_s containing_height,
    const BoxStyleSnapshot& style,
    bool has_definite_height,
    percentage_height_s container_height_reference,
    float height_decorations,
    flex_placement_plan_s& placement,
    aether_layout_result_s* result,
    const intrinsic_measurement_s* intrinsic_measurement = nullptr);

// P0-04: CSS grid. Items are laid out directly at their final position (no deferred placement plan).
// content.height is NaN when the container height is indefinite.
float layout_grid_children(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_layout_box_s* parent_box,
    aether_node_s* parent,
    aether_rectf content,
    const BoxStyleSnapshot& style,
    aether_layout_result_s* result,
    // Content-box min-height / max-height of the container (NaN: none). They make the free space of fr and stretching
    // rows definite when the height is auto.
    float min_content_height = NAN, float max_content_height = NAN);
// Shared flex/grid auto-margin helpers (layout_flex.cpp).
void layout_add_auto_margin_space(aether_layout_box_s* box, float left, float top, float right, float bottom);
// Fit-content (shrink-to-fit) border width of a box with width:auto; NAN when the box sizes itself.
float atomic_inline_fit_width(const aether_layout_engine_s* engine, const StyleLookup* styles,
                              aether_node_s* element, float available_width, aether_layout_result_s* result);
// P0-05b: first baseline of a laid-out flex item as the distance below its margin-box top (false: none derivable).
bool layout_flex_item_baseline(const aether_layout_engine_s* engine, const aether_layout_box_s* item, float& ascent);
// T3a: first baseline (absolute y) of a table cell's in-flow content; false = no line box (use the content-edge fallback).
bool layout_table_cell_first_baseline(const aether_layout_engine_s* engine, const aether_layout_box_s* cell, float& y);

float layout_table_children(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_layout_box_s* parent_box,
    aether_node_s* table,
    aether_rectf content,
    percentage_height_s containing_height,
    aether_layout_result_s* result);

// Positioning block owns sizing/insets; final parent content owns flex static alignment.
void layout_positioned_children(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_layout_box_s* parent_box,
    aether_node_s* parent,
    aether_rectf positioning_block,
    aether_rectf parent_content_box,
    aether_layout_result_s* result, aether_node_s* only_node = nullptr,
    const aether_rectf* retained_static_anchor = nullptr);
void layout_finalize_fixed_containers(const aether_layout_engine_s* engine,
    const StyleLookup* styles, aether_layout_result_s* result);

// A call-local pair, never retained in a result or style snapshot. Only requested
// members are valid. Request both when a wrapping maximum needs the independent
// natural minimum; descendants and text tokens are then measured in one walk.
struct intrinsic_width_request_s {
    bool minimum;
    bool maximum;
};
struct intrinsic_widths_s {
    float min_content = 0.f;
    float max_content = 0.f;
};
intrinsic_widths_s measure_intrinsic_widths(
    const aether_layout_engine_s* engine, const StyleLookup* styles,
    aether_node_s* element, const BoxStyleSnapshot& style,
    aether_thicknessf padding, aether_thicknessf border, float maximum,
    aether_layout_result_s* result, intrinsic_width_request_s request);

intrinsic_widths_s measure_intrinsic_grid_widths(
    const aether_layout_engine_s* engine, const StyleLookup* styles,
    aether_node_s* element, const BoxStyleSnapshot& style,
    aether_thicknessf padding, aether_thicknessf border, float maximum,
    aether_layout_result_s* result, intrinsic_width_request_s request);
float measure_intrinsic_grid_height(
    const aether_layout_engine_s* engine, const StyleLookup* styles,
    aether_node_s* element, const BoxStyleSnapshot& style,
    aether_thicknessf padding, aether_thicknessf border, float available_width,
    aether_layout_result_s* result);

// All keyword inputs/outputs are border-box. Indefinite is represented by NaN
// only at this private geometry boundary, never encoded in a public CSS length.
enum class intrinsic_keyword_phase_e { used, min_contribution, max_contribution };
float resolve_intrinsic_keyword(aether::css::intrinsic_size_keyword keyword,
    const char* property, intrinsic_widths_s raw, float available, float margins,
    bool definite, intrinsic_keyword_phase_e phase);
float measure_keyword_border_width(const aether_layout_engine_s* engine,
    const StyleLookup* styles, aether_node_s* element, const BoxStyleSnapshot& style,
    const char* property, float available, bool definite, aether_layout_result_s* result,
    intrinsic_keyword_phase_e phase = intrinsic_keyword_phase_e::used,
    float intrinsic_available_width = NAN);

float measure_intrinsic_width(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* element,
    const BoxStyleSnapshot& style,
    aether_thicknessf padding, aether_thicknessf border,
    float maximum,
    aether_layout_result_s* result,
    aether_intrinsic_size_mode_e mode = aether_intrinsic_size_mode_e::max_content);

float measure_intrinsic_height(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_layout_result_s* result,
    aether_node_s* element,
    const BoxStyleSnapshot& style,
    aether_thicknessf padding, aether_thicknessf border,
    float available_width);

// Only the measured child's own percentage edges use this context. Recursing
// into its intrinsic content always measures new intrinsic contributions.
enum class child_width_context_e { intrinsic_contribution, inline_height };

bool flex_automatic_minimum_is_zero_for_overflow(int32_t overflow);

float measure_child_natural_width(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* child, float maximum,
    aether_layout_result_s* result,
    aether_intrinsic_size_mode_e mode,
    child_width_context_e context);

intrinsic_widths_s measure_child_natural_widths(
    const aether_layout_engine_s* engine, const StyleLookup* styles,
    aether_node_s* child, float maximum, aether_layout_result_s* result,
    intrinsic_width_request_s request, child_width_context_e context);

// TABLES T2: GRIDMIN / GRIDMAX of a table (Blink ComputeGridInlineMinMax, table_layout_utils.cc:1746), `decoration` = table border +
// padding included. layout_pass selects the used-width computation (percentage columns allowed) over a contribution measurement.
intrinsic_widths_s measure_table_grid(const aether_layout_engine_s* engine, const StyleLookup* styles, aether_node_s* table,
                                      float maximum, float decoration, bool layout_pass, aether_layout_result_s* result);

intrinsic_widths_s measure_intrinsic_table_widths(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* table,
    float maximum,
    aether_layout_result_s* result);

BoxStyleSnapshot get_style(const StyleLookup* styles, aether_node_s* el);
// Style as cascaded (display:contents not demoted); used by the contents profile predicate.
BoxStyleSnapshot get_style_raw(const StyleLookup* styles, aether_node_s* el);

float resolve(const aether_layout_engine_s* e,
              aether_css_length value, float reference,
              const BoxStyleSnapshot& style);

enum class padding_resolution_phase_e { used, intrinsic_cyclic, indefinite };

aether_thicknessf resolve_padding_edges(const aether_layout_engine_s* e,
                                        aether_css_edges edges, float reference,
                                        const BoxStyleSnapshot& style,
                                        padding_resolution_phase_e phase = padding_resolution_phase_e::used);

aether_thicknessf resolve_margin_edges(const aether_layout_engine_s* e,
                                       aether_css_edges edges, float reference,
                                       const BoxStyleSnapshot& style);

aether_thicknessf resolve_border_edges(const aether_layout_engine_s* e,
                                       const BoxStyleSnapshot& style,
                                       float reference);

// TABLES T1b (layout_table.cpp): resolves the collapsed-border grid of a border-collapse:collapse table once per layout result and
// records the HALF widths of the table and of every cell in result->collapsed_borders; the override replaces a resolved border by
// them (Blink TableBorders::GetCellBorders / UpdateTableBorder, table_borders.cc:335-398).
void table_prepare_collapsed_borders(const aether_layout_engine_s* engine, const StyleLookup* styles,
                                     aether_node_s* table, aether_layout_result_s* result);
bool table_collapsed_border_override(const aether_layout_result_s* result, const aether_node_s* node,
                                     aether_thicknessf& border);

// Copies in the current parent coordinate space, excluding only the box's own inset.
aether_rectf normal_flow_border_box(const aether_layout_box_s* box);
aether_rectf normal_flow_margin_box(const aether_layout_box_s* box);

// Logical placement always moves the requested root. Prepared results filter
// definite axes at descendant ELEMENT fixed barriers outside a fixed container
// local to this moved subtree. Auto axes retain their static-position delta.
// Legacy results retain full propagation; relative visual offsets are separate.
void offset_box(aether_layout_box_s* box, float dx, float dy);
// T3a: like offset_box, with the prepared-result rule applied to a legacy result too: a fixed descendant with a definite inset on
// the moved axis stays at its viewport position (the content of a table cell moves, a viewport-fixed box inside it must not).
void offset_box_filter_fixed(aether_layout_box_s* box, float dx, float dy);
// G5b: moves the root element's subtree down/up by dy after its collapsed top margin is known. Absolute and fixed
// descendants whose containing block is the viewport and that have a vertical inset keep their position.
void offset_root_box(aether_layout_box_s* box, float dy);

bool is_auto_margin(aether_css_length value);

bool is_out_of_flow(const BoxStyleSnapshot& style);
// UA-CB (BLK-01 5b): an out-of-flow box takes the BLOCK-level static position (block anchor: block_layout_algorithm.cc:1675-1717,
// inline_layout_algorithm.cc:851-869) only when its ORIGINAL display was not inline-level, i.e. Blink IsOriginalDisplayInlineType
// (style_resolver.cc:2113) is false. Its computed display is already blockified, so display alone cannot decide.
inline bool has_block_static_position(const BoxStyleSnapshot& style) {
    return (style.display == AETHER_DISPLAY_BLOCK || style.display == AETHER_DISPLAY_FLEX ||
            style.display == AETHER_DISPLAY_TABLE) && !style.blockified_from_inline();
}

bool aether_overflow_is_scroll_container(int32_t overflow);
bool aether_overflow_allows_user_scroll(int32_t overflow);
bool aether_overflow_is_clip(int32_t overflow);

void accumulate_scrollable_descendant_extent(const aether_layout_box_s* parent,
                                             bool include_x,
                                             bool include_y,
                                             float& right,
                                             float& bottom);

const std::vector<aether_node_s*>& collect_flex_items(
    const StyleLookup* styles,
    aether_layout_result_s* result,
    aether_node_s* parent,
    const BoxStyleSnapshot& parent_style);

void register_box(aether_layout_result_s* result, aether_layout_box_s* box);

int32_t flex_cross_alignment(const BoxStyleSnapshot& container,
                             const BoxStyleSnapshot& item);

inline std::optional<aether::style::MeasuresReadView> layout_measures(const StyleLookup* styles, aether_node_s* element) {
    return styles ? styles->lookup_measures(element) : std::nullopt;
}
inline bool layout_measure_has_percentage(const std::optional<aether::style::MeasuresReadView>& measures,
    const std::string& property, aether_css_length value) {
    return aether::style::measure_has_percentage(measures ? &*measures : nullptr, property, value);
}
inline float layout_used_line_height(const aether_layout_engine_s* engine, aether_node_s* element,
                                    const BoxStyleSnapshot& style) {
    const auto measures = layout_measures(engine ? engine->measure_styles : nullptr, element);
    const float used = aether::style::measure_used_line_height(measures ? &*measures : nullptr, style.scalars());
    if (!std::isfinite(used)) throw std::overflow_error("Non-finite used line height");
    return used;
}
inline float layout_line_strut(const aether_layout_engine_s* engine, aether_node_s* element,
                               const BoxStyleSnapshot& style) {
    const auto measures = layout_measures(engine ? engine->measure_styles : nullptr, element);
    if (engine && !engine->html_ltr_bridge() && engine->contextual_text_measurer &&
        (engine->text_measure_options & AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE) && measures &&
        measures->line_height().kind == measure_line_height_kind_e::normal)
        return engine_measure_text(engine, "", &style, 0.f, element).height;
    return layout_used_line_height(engine, element, style);
}
// LH-02: the Chrome-style inline model (strut as ascent/descent pair, baseline-aligned atomic
// inline boxes) is only used when the contextual measurer opted into Chrome line metrics.
inline bool layout_baseline_model(const aether_layout_engine_s* engine) {
    return engine && !engine->html_ltr_bridge() && engine->contextual_text_measurer &&
        (engine->text_measure_options & AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
}
// Returns the strut height; ascent receives the strut ascent (NaN when the model is off).
inline float layout_line_strut_pair(const aether_layout_engine_s* engine, aether_node_s* element,
                                    const BoxStyleSnapshot& style, float& ascent) {
    ascent = NAN;
    if (!layout_baseline_model(engine)) return layout_line_strut(engine, element, style);
    const auto m = engine_measure_text(engine, "", &style, 0.f, element);
    ascent = m.baseline;
    return m.height;
}
inline float layout_used_gap(const StyleLookup* styles, aether_node_s* element,
    const BoxStyleSnapshot& style, bool row, float basis, bool definite) {
    const auto measures = layout_measures(styles, element);
    if (!measures) return std::max(0.f, style.gap);
    // P0-04b: a gap math tree (min()/max()/clamp()/calc() with a percentage) resolves against the content box;
    // an indefinite basis contributes 0 to the percent term (the rest of the expression is still evaluated). Any
    // failure acts as 0: a style value never fails the layout call.
    if (const auto tree = measures->contextual_tree(row ? "row-gap" : "column-gap")) {
        double used = 0.;
        if (!aether::css::resolve_contextual_math(tree, (definite && std::isfinite(basis)) ? basis : 0.f, used) ||
            !std::isfinite(used) || used > std::numeric_limits<float>::max()) return 0.f;
        return std::max(0.f, static_cast<float>(used));
    }
    const auto value = row ? measures->row_gap() : measures->column_gap();
    // GRID-FLEX-01: a non-finite basis is indefinite (grid row measurement): 0 * NaN made the used gap invalid.
    auto result = measure_resolve_used_length(value, std::isfinite(basis) ? basis : 0.f, definite && std::isfinite(basis),
        layout_measure_has_percentage(measures, row ? "row-gap" : "column-gap", value));
    if (result.kind == measure_used_kind_e::deferred_percentage)
        result = measure_resolve_used_length(value, 0.f, true);
    if (result.kind == measure_used_kind_e::invalid) throw std::overflow_error("Invalid used gap");
    return result.kind == measure_used_kind_e::resolved ? std::max(0.f, result.px) : 0.f;
}

// H18 bounded box-tree promotion; DOM parents and style inheritance stay unchanged. LAY-01: per-node predicate,
// never throws for a style value (display:contents outside the profile is demoted to block by get_style).
bool contents_in_profile(const StyleLookup* styles, aether_node_s* node);

// B2 common-collector document preflight. Does not measure or build boxes.
// The installed bridge authenticates the frozen catalog and applies quotas.
void aether_b2_preflight_document(const aether_layout_engine_s*,aether_doc_t,aether_style_map_t);
