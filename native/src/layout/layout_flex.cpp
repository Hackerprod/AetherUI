/* ── Flex layout — anonymous items, §9 resolution, lines and alignment ─ */
#include "layout_internal.h"
#include "layout_scrollbar.h"

#include <algorithm>
#include "../primitives/presentation_text.h"
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

static std::string normalize_whitespace(const std::string& value) {
    std::string result;
    bool prev_space = true; // start true so leading spaces are skipped
    for (char c : value) {
        if (aether::presentation_space_byte(static_cast<unsigned char>(c))) {
            if (!prev_space) {
                result += ' ';
                prev_space = true;
            }
        } else {
            result += c;
            prev_space = false;
        }
    }
    if (!result.empty() && result.back() == ' ')
        result.pop_back();
    return result;
}

// Flexbox §4 wraps each contiguous run of direct in-flow text in an anonymous
// flex item.  The node is layout-owned, while its text children remain the
// authored DOM nodes; this preserves DOM order without exposing a synthetic
// element through the public DOM ABI.
static aether_node_s* create_anonymous_flex_item(
    const StyleLookup* styles,
    aether_layout_result_s* result,
    aether_node_s* parent,
    const BoxStyleSnapshot& parent_style,
    const std::vector<aether_node_s*>& text_nodes)
{
    bool has_non_collapsible_content = false;
    for (auto* node : text_nodes) {
        if (node && node->type == AETHER_NODE_TEXT &&
            !normalize_whitespace(node->text).empty()) {
            has_non_collapsible_content = true;
            break;
        }
    }
    // A whitespace-only anonymous flex item is discarded by Flexbox §4.
    if (!has_non_collapsible_content || !styles || !result) return nullptr;

    using namespace aether::style;
    auto anonymous_owner = std::make_shared<aether_node_s>();
    auto* anonymous = anonymous_owner.get();
    anonymous->type = AETHER_NODE_ELEMENT;
    anonymous->parent = parent;
    anonymous->tag_name = "aether-anonymous-flex-item";
    anonymous->style_origin = parent;
    anonymous->anonymous_flex_owner = parent;
    anonymous->children = text_nodes;

    // Fresh scalar values and only the inherited shadow payload, never box decoration.
    auto scalars = styles->default_style().scalars();
    scalars.color = parent_style.color;
    std::strncpy(scalars.font_family.data(), parent_style.font_family.data(), scalars.font_family.size() - 1);
    // The anonymous item's text is measured with the parent's used family too (ABI 0.42).
    std::strncpy(scalars.font_used_family.data(), parent_style.font_used_family.data(), scalars.font_used_family.size() - 1);
    scalars.font_size = parent_style.font_size;
    scalars.font_weight = parent_style.font_weight;
    scalars.line_height = parent_style.line_height;
    scalars.text_align = parent_style.text_align;
    scalars.text_transform = parent_style.text_transform;
    scalars.letter_spacing = parent_style.letter_spacing;
    scalars.white_space = parent_style.white_space;
    scalars.cursor = parent_style.cursor;
    scalars.visible = parent_style.visible;
    scalars.pointer_events = parent_style.pointer_events;
    scalars.display = AETHER_DISPLAY_BLOCK;
    const auto shadows = parent_style.view().text_shadows();
    auto payload = std::make_shared<const FrozenStylePayload>(ImmutableArray<FrozenBackgroundLayer>{},
        ImmutableArray<aether_backdrop_filter>{}, FrozenGradient{}, ImmutableArray<aether_transform_operation>{},
        ImmutableArray<aether_shadow>::generate(shadows.size(), [&](size_t i) { return shadows[i]; }),
        ImmutableArray<aether_shadow>{});
    auto frozen_style = std::make_shared<const FrozenStyle>(scalars, std::move(payload));
    FrozenMeasuresRef frozen_measures;
    if (const auto parent_measures = styles->lookup_measures_owner(parent)) {
        auto values = parent_measures->scalars();
        values.row_gap = values.column_gap = aether_css_length_zero();
        values.flex_order = 0; // Anonymous flex items do not inherit order.
        values.box_flags = 0; // UA-CB: non-inherited; the anonymous item is neither blockified nor appearance:none.
        values.valign_style = {}; // V1a: vertical-align is non-inherited; a blockified (flex) item ignores it anyway.
        values.text_overflow = 0; // P0-07: non-inherited; the anonymous item is overflow:visible anyway.
        // TABLES S0: table_style (border-collapse / border-spacing) is INHERITED, so the anonymous item keeps the parent value;
        // TABLES T2: table-layout is not inherited.
        values.table_style.table_layout = 0;
        const auto positions = parent_measures->background_positions();
        const auto sizes = parent_measures->background_sizes();
        const auto dependencies = parent_measures->property_dependencies();
        frozen_measures = std::make_shared<const FrozenMeasures>(values, parent_measures->document_owner(),
            ImmutableArray<MeasureBackgroundPosition>::generate(positions.size(), [&](size_t i) { return positions[i]; }),
            ImmutableArray<MeasureBackgroundSize>::generate(sizes.size(), [&](size_t i) { return sizes[i]; }),
            ImmutableArray<FrozenPropertyDependency>::generate(dependencies.size(), [&](size_t i) {
                const auto name = dependencies[i].name();
                return FrozenPropertyDependency({std::string_view(name.c_str(), name.size()), dependencies[i].flags()});
            }));
    }
    result->build_overlay->insert(std::move(anonymous_owner), std::move(frozen_style), std::move(frozen_measures));
    return anonymous;
}

namespace {
constexpr size_t contents_depth_limit = 64;
constexpr size_t contents_node_limit = 50000;
bool contents_html_wrapper(const aether_node_s* n) {
    // HTML only. Replaced, table, SVG/XML and custom/unknown semantics are
    // deliberately not promoted by this first bounded profile.
    for (const char* tag : {"div", "span", "section", "article", "main", "aside",
                            "nav", "header", "footer", "figure", "figcaption"})
        if (n->tag_name == tag) return true;
    return false;
}
bool contents_plain_context(const BoxStyleSnapshot& s) {
    return s.position == AETHER_POSITION_STATIC && s.opacity == 1.f &&
        s.overflow_x == AETHER_OVERFLOW_VISIBLE && s.overflow_y == AETHER_OVERFLOW_VISIBLE &&
        s.view().transforms().empty() && s.view().backdrop_filters().empty() &&
        s.transition_properties == 0;
}
}

// LAY-01: display:contents inside the bounded profile (plain HTML wrapper whose effective parent is a flex container)
// is expanded into that container's items. Any other display:contents is demoted to display:block by
// layout_element (the child boxes are still produced); it never fails the layout.
bool contents_in_profile(const StyleLookup* styles, aether_node_s* n) {
    aether_node_s* effective_parent = nullptr;
    size_t depth = 0;
    for (auto* p = n->parent; p && p->type != AETHER_NODE_DOCUMENT; p = p->parent) {
        if (++depth > contents_depth_limit) throw std::length_error("CONTENTS_EXPANSION_LIMIT");
        const auto ps = get_style_raw(styles,p);
        if (ps.display == AETHER_DISPLAY_NONE) return true;   // no boxes are generated below display:none
        if (!effective_parent && ps.display != AETHER_DISPLAY_CONTENTS) effective_parent = p;
    }
    if (!contents_html_wrapper(n) || n->is_generated || n->anonymous_flex_owner || !effective_parent ||
        get_style_raw(styles,effective_parent).display != AETHER_DISPLAY_FLEX || !contents_plain_context(get_style_raw(styles,n)))
        return false;
    for (auto* child : n->children) {
        if (child->type == AETHER_NODE_COMMENT) continue;
        if (child->type == AETHER_NODE_TEXT) {
            for (unsigned char c : child->text)
                if (!aether::presentation_space_byte(c)) return false;
            continue;
        }
        if (child->type != AETHER_NODE_ELEMENT) return false;
        const auto cs = get_style_raw(styles,child);
        if (cs.display == AETHER_DISPLAY_NONE) continue;
        if (child->is_generated || child->anonymous_flex_owner || !contents_html_wrapper(child) || !contents_plain_context(cs) ||
            (cs.display != AETHER_DISPLAY_BLOCK && cs.display != AETHER_DISPLAY_FLEX && cs.display != AETHER_DISPLAY_INLINE &&
             cs.display != AETHER_DISPLAY_INLINE_BLOCK && cs.display != AETHER_DISPLAY_CONTENTS))
            return false;
    }
    return true;
}

const std::vector<aether_node_s*>& collect_flex_items(
    const StyleLookup* styles,
    aether_layout_result_s* result,
    aether_node_s* parent,
    const BoxStyleSnapshot& parent_style)
{
    static const std::vector<aether_node_s*> empty;
    if (!parent || !result) return empty;
    const auto existing = result->anonymous_flex_items.find(parent);
    if (existing != result->anonymous_flex_items.end()) return existing->second;

    auto [entry, inserted] = result->anonymous_flex_items.emplace(parent, std::vector<aether_node_s*>{});
    (void)inserted;
    auto& items = entry->second;
    std::vector<aether_node_s*> direct_text_run;
    const auto flush_direct_text = [&]() {
        if (auto* anonymous = create_anonymous_flex_item(
                styles, result, parent, parent_style, direct_text_run)) {
            items.push_back(anonymous);
        }
        direct_text_run.clear();
    };

    // Expand only box-less wrappers, never mutate DOM links. The resulting
    // item sequence creates parent_box children below, so painting, snapshots
    // and hit testing consume this same effective box tree.
    struct cursor { aether_node_s* owner; size_t next; size_t depth; };
    std::vector<cursor> traversal{{parent,0,0}};
    size_t visited = 0;
    while (!traversal.empty()) {
        auto& cursor = traversal.back();
        if (cursor.next == cursor.owner->children.size()) { traversal.pop_back(); continue; }
        auto* node = cursor.owner->children[cursor.next++];
        if (++visited > contents_node_limit) throw std::length_error("CONTENTS_EXPANSION_LIMIT");
        if (node->type == AETHER_NODE_TEXT) {
            direct_text_run.push_back(node);
            continue;
        }
        if (node->type != AETHER_NODE_ELEMENT) continue;
        const auto child_style = get_style(styles, node);
        if (child_style.display == AETHER_DISPLAY_NONE) continue;
        if (child_style.display == AETHER_DISPLAY_CONTENTS) {
            if (cursor.depth == contents_depth_limit) throw std::length_error("CONTENTS_EXPANSION_LIMIT");
            traversal.push_back({node,0,cursor.depth+1});
            continue;
        }
        flush_direct_text();
        const bool out_of_flow = child_style.position == AETHER_POSITION_ABSOLUTE ||
            child_style.position == AETHER_POSITION_FIXED;
        if (!out_of_flow) items.push_back(node);
    }
    flush_direct_text();
    // CSS order-modified document order. Only the layout-owned item sequence
    // changes: DOM siblings, selector positions and text extraction stay intact.
    std::stable_sort(items.begin(), items.end(), [styles](auto* a, auto* b) {
        const auto am = layout_measures(styles, a), bm = layout_measures(styles, b);
        return (am ? am->flex_order() : 0) < (bm ? bm->flex_order() : 0);
    });
    return items;
}

static void add_auto_margin_space(aether_layout_box_s* box,
                                  float left, float top, float right, float bottom) {
    if (left != 0.f || top != 0.f) offset_box(box, left, top);
    box->margin_box.x -= left;
    box->margin_box.y -= top;
    box->margin_box.width += left + right;
    box->margin_box.height += top + bottom;
}
void layout_add_auto_margin_space(aether_layout_box_s* box, float left, float top, float right, float bottom) {
    add_auto_margin_space(box, left, top, right, bottom);
}

static int auto_margin_count(const BoxStyleSnapshot& style, bool horizontal) {
    return horizontal
        ? static_cast<int>(is_auto_margin(style.margin.left)) + static_cast<int>(is_auto_margin(style.margin.right))
        : static_cast<int>(is_auto_margin(style.margin.top)) + static_cast<int>(is_auto_margin(style.margin.bottom));
}

static bool consume_flex_cross_auto_margins(aether_layout_box_s* box,
                                             const BoxStyleSnapshot& style,
                                             bool horizontal_cross_axis,
                                             float available_cross_size) {
    const bool before_auto = horizontal_cross_axis ? is_auto_margin(style.margin.left) : is_auto_margin(style.margin.top);
    const bool after_auto = horizontal_cross_axis ? is_auto_margin(style.margin.right) : is_auto_margin(style.margin.bottom);
    const float used_size = horizontal_cross_axis ? box->margin_box.width : box->margin_box.height;
    const auto resolved = aether_resolve_auto_margin_pair(
        available_cross_size, used_size, 0.f, 0.f, before_auto, after_auto);
    if (!before_auto && !after_auto) return false;
    // Auto margins override cross alignment by presence, even during overflow.
    if (horizontal_cross_axis) add_auto_margin_space(box, resolved.before, 0.f, resolved.after, 0.f);
    else add_auto_margin_space(box, 0.f, resolved.before, 0.f, resolved.after);
    return true;
}

int32_t flex_cross_alignment(const BoxStyleSnapshot& container,
                             const BoxStyleSnapshot& item) {
    return item.align_self == AETHER_ALIGN_SELF_AUTO
        ? container.align_items
        : item.align_self;
}

struct resolved_flex_children_s {
    std::vector<aether_layout_box_s*> boxes;
    aether_flex_resolve_result_s resolution;
    std::vector<bool> definite_main_heights;
    // A null slot is valid only while this explicit state is pending. The
    // final tree is built in the existing stretch phase, preserving the public
    // registration/paint order of mixed stretched and non-stretched siblings.
    struct pending_stretch_s {
        bool pending = false;
        float main_size = 0.f;
    };
    std::vector<pending_stretch_s> pending_stretch;
};

static bool flex_length_is_definite(aether_css_length length, bool main_size_is_definite,
    const std::optional<aether::style::MeasuresReadView>& measures, const char* property) {
    if (measures && measures->intrinsic_keyword(property) != aether::css::intrinsic_size_keyword::none) return false;
    if (layout_measure_has_percentage(measures, property, length)) return main_size_is_definite;
    return length.unit != AETHER_CSS_UNIT_AUTO;
}

static float resolve_flex_main_border_size(const aether_layout_engine_s* engine,
                                           const BoxStyleSnapshot& style,
                                           const aether_rectf& content,
                                           bool horizontal, bool main_size_is_definite,
                                           aether_css_length length, const std::optional<aether::style::MeasuresReadView>& measures, const char* property,
                                           const StyleLookup* styles, aether_node_s* element, aether_layout_result_s* result) {
    if (measures && measures->intrinsic_keyword(property) != aether::css::intrinsic_size_keyword::none) {
        // LAY-01: block-axis intrinsic keywords compute to `content` (Chrome): content-based basis, never a failure.
        if (!horizontal) return NAN;
        return measure_keyword_border_width(engine, styles, element, style, property, content.width, main_size_is_definite, result);
    }
    if (!flex_length_is_definite(length, main_size_is_definite, measures, property)) return NAN;
    float reference = horizontal ? content.width : content.height;
    if (!std::isfinite(reference)) {
        // GRID-FLEX-01: indefinite main size (grid row content measurement). A percentage term is content-based;
        // any other length does not depend on the reference, so 0 is used instead of NaN (0 * NaN threw).
        if (layout_measure_has_percentage(measures, property, length)) return NAN;
        reference = 0.f;
    }
    float value;
    // Ciclo 16 (n1 B4): el bypass contextual (resolve_contextual_math, abajo) no
    // aplica dpi_scale a los literales px — ver resolve_padding_edges. flex-basis
    // ni siquiera está listado en las puertas de admisión de ambas rutas.
    if (const auto tree = measures ? measures->contextual_tree(property) : aether::css::math_tree{}) {
        double used = 0.;
        if (!aether::css::resolve_contextual_math(tree, reference, used) ||
            !std::isfinite(used) || std::abs(used) > std::numeric_limits<float>::max())
            throw std::overflow_error("Invalid contextual flex basis");
        value = static_cast<float>(used);
    } else value = resolve(engine, length, reference, style);
    if (!std::isfinite(value)) return NAN;
    const auto padding = resolve_padding_edges(engine, style.padding, content.width, style);
    const auto border = resolve_border_edges(engine, style, content.width);
    const float decorations = horizontal
        ? aether_thicknessf_horizontal(padding) + aether_thicknessf_horizontal(border)
        : aether_thicknessf_vertical(padding) + aether_thicknessf_vertical(border);
    return style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX
        ? std::max(0.f, value) + decorations
        : std::max(0.f, value);
}

static float flex_box_main_size(const aether_layout_box_s* box, bool horizontal) {
    return horizontal ? box->border_box.width : box->border_box.height;
}

static float flex_box_outer_main_size(const aether_layout_box_s* box, bool horizontal) {
    return horizontal ? box->margin_box.width : box->margin_box.height;
}

static float flex_box_cross_size(const aether_layout_box_s* box, bool horizontal) {
    return horizontal ? box->margin_box.height : box->margin_box.width;
}

static float flex_box_border_cross_size(const aether_layout_box_s* box, bool horizontal) {
    return horizontal ? box->border_box.height : box->border_box.width;
}

static bool flex_cross_margins_are_auto(const BoxStyleSnapshot& style, bool horizontal) {
    return horizontal
        ? is_auto_margin(style.margin.top) || is_auto_margin(style.margin.bottom)
        : is_auto_margin(style.margin.left) || is_auto_margin(style.margin.right);
}

// CSS Flexbox §4.5 uses a zero automatic minimum for scrollable overflow.
// Keep this classification separate from the engine's actual scrolling paths:
// overflow:hidden participates here even though it never creates scroll offsets.
// Enumerating the values deliberately keeps a future overflow:clip out of this
// category until that value has its own CSS Overflow semantics implemented.
bool flex_automatic_minimum_is_zero_for_overflow(int32_t overflow) {
    switch (overflow) {
        case AETHER_OVERFLOW_HIDDEN:
        case AETHER_OVERFLOW_AUTO:
        case AETHER_OVERFLOW_SCROLL:
            return true;
        case AETHER_OVERFLOW_VISIBLE:
        default:
            return false;
    }
}

static bool flex_item_stretches_on_cross_axis(const BoxStyleSnapshot& container,
                                               const BoxStyleSnapshot& item,
                                               bool horizontal) {
    if (flex_cross_alignment(container, item) != AETHER_ALIGN_STRETCH ||
        flex_cross_margins_are_auto(item, horizontal)) {
        return false;
    }
    return horizontal ? item.height.unit == AETHER_CSS_UNIT_AUTO
                      : item.width.unit == AETHER_CSS_UNIT_AUTO;
}

static std::optional<float> deferred_column_stretch_main_size(
    const aether_layout_engine_s* engine, aether_node_s* child,
    const BoxStyleSnapshot& style, float target, float containing_width,
    percentage_height_s containing_height) {
    const auto margin = resolve_margin_edges(engine, style.margin, containing_width, style);
    // The ordinary stretch pass subtracts border width from outer width. Even
    // opposite nonzero margins can round differently, so neither is eligible.
    if (margin.left != 0.f || margin.right != 0.f || !std::isfinite(target))
        return std::nullopt;
    const auto padding = resolve_padding_edges(engine, style.padding, containing_width, style);
    const auto border = resolve_border_edges(engine, style, containing_width);
    const float p = aether_thicknessf_vertical(padding);
    const float b = aether_thicknessf_vertical(border);
    const float decorations = p + b;
    const float explicit_height = explicit_height_from_forced_border(style, target, p, b);
    const float natural_height = border_height_from_explicit(style, explicit_height, p, b);
    if (!std::isfinite(decorations) || !std::isfinite(explicit_height) ||
        !std::isfinite(natural_height) ||
        !std::isfinite(aether_thicknessf_horizontal(padding) + aether_thicknessf_horizontal(border)))
        return std::nullopt;
    // The skipped natural tree never receives intrinsic_measurement. Keep its
    // ordinary clamp, even when the enclosing flex container is intrinsic.
    const float clamped = clamp_border_height(engine, style, natural_height,
        containing_height.value_or(NAN), decorations, true, child);
    return std::isfinite(clamped) ? std::optional<float>(clamped) : std::nullopt;
}

static resolved_flex_children_s resolve_flex_children(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    const std::vector<aether_node_s*>& children,
    aether_node_s* parent, const aether_rectf& content,
    percentage_height_s containing_height,
    const BoxStyleSnapshot& parent_style,
    bool horizontal, bool main_size_is_definite, bool cross_size_is_definite,
    bool defer_stretched_items,
    aether_layout_result_s* result) {
    resolved_flex_children_s output{};
    output.boxes.reserve(children.size());
    std::vector<aether_layout_box_s*> base_boxes;
    base_boxes.reserve(children.size());
    std::vector<aether_flex_item_input_s> inputs;
    inputs.reserve(children.size());

    // CSS Flexbox §9.2.3: a single-line stretched item with an automatic
    // cross-size measures its flex base size against the container's definite
    // cross-size. Every other item retains its natural cross-size until §9.4.
    const bool single_line_container = !parent_style.flex_wrap;
    // FCF: the auto inline size of a COLUMN flex item that does not stretch is fit-content,
    // min(max-content, max(min-content, available - margins)) (Blink length_utils.cc:560-575 resolves width:auto to
    // Length::FitContent() unless kStretchExplicit is set; flex_layout_algorithm.cc:790-798 sets it only for stretch;
    // the keyword is evaluated at length_utils.cc:115-160; ResolvedAlignSelf flex_layout_algorithm.cc:278-291 turns an
    // auto cross margin into flex-start). NaN: the item sizes itself (row, indefinite width, single-line stretch,
    // own width/keyword, control, canvas, table) and keeps the historical path. Multi-line stretch items also compute
    // the fit here (wasted work) and are re-laid by stretch_flex_line_items. Known gap: in a multi-line column Blink
    // lays the item against the line cross size (flex_layout_algorithm.cc:1914-1918), we use the container width.
    const auto column_fit_width = [&](aether_node_s* child, const BoxStyleSnapshot& child_style) -> float {
        if (horizontal || !std::isfinite(content.width)) return NAN;
        if (single_line_container && flex_item_stretches_on_cross_axis(parent_style, child_style, horizontal)) return NAN;
        if (child_style.display == AETHER_DISPLAY_TABLE || child_style.display == AETHER_DISPLAY_TABLE_ROW ||
            child_style.display == AETHER_DISPLAY_TABLE_CELL) return NAN;
        return atomic_inline_fit_width(engine, styles, child, content.width, result);
    };
    {
        // Base-size measurement is an implementation detail of flex resolution.
        // Its boxes must neither be visible through the final result nor outlive
        // this function.
        detached_layout_scope_s detached(result);
        for (auto* child : children) {
            const auto child_style = get_style(styles, child);
            const auto measures = layout_measures(styles, child);
            aether_flex_item_input_s item{};
            item.basis.kind = child_style.flex_basis.kind;
            item.basis.specified_main_size = resolve_flex_main_border_size(
                engine, child_style, content, horizontal, main_size_is_definite,
                horizontal ? child_style.width : child_style.height, measures, horizontal ? "width" : "height", styles, child, result);
            item.basis.resolved_length = resolve_flex_main_border_size(
                engine, child_style, content, horizontal, main_size_is_definite,
                child_style.flex_basis.length, measures, "flex-basis", styles, child, result);
            item.basis.length_is_definite = child_style.flex_basis.kind == AETHER_FLEX_BASIS_LENGTH &&
                flex_length_is_definite(child_style.flex_basis.length, main_size_is_definite, measures, "flex-basis");
            // A resolved intrinsic basis is usable geometry, not a definite CSS
            // length for descendant percentage resolution.
            if (measures && measures->intrinsic_keyword("flex-basis") != aether::css::intrinsic_size_keyword::none)
                item.basis.length_is_definite = std::isfinite(item.basis.resolved_length);
            const bool uses_content_basis = item.basis.kind == AETHER_FLEX_BASIS_CONTENT ||
                (item.basis.kind == AETHER_FLEX_BASIS_LENGTH
                    ? !(item.basis.length_is_definite && std::isfinite(item.basis.resolved_length))
                    : !std::isfinite(item.basis.specified_main_size));
            item.min_main_size = resolve_flex_main_border_size(
                engine, child_style, content, horizontal, main_size_is_definite,
                horizontal ? child_style.min_width : child_style.min_height, measures,
                horizontal ? "min-width" : "min-height", styles, child, result);
            const int32_t main_axis_overflow = horizontal ? child_style.overflow_x : child_style.overflow_y;
            item.automatic_minimum.is_scroll_container =
                flex_automatic_minimum_is_zero_for_overflow(main_axis_overflow);
            // A column also consumes the provisional block-size for a genuine
            // automatic minimum. Resolve its inputs once so eligibility and the
            // content-suggestion decision below cannot disagree. Rows measure
            // their minimum inline-size separately and retain their fast path.
            const bool needs_column_content_minimum = !horizontal &&
                !std::isfinite(item.min_main_size) &&
                !item.automatic_minimum.is_scroll_container;
            const intrinsic_measurement_s measurement{child,
                horizontal ? intrinsic_axis_e::width : intrinsic_axis_e::height};
            const bool stretch_base_cross = single_line_container && cross_size_is_definite &&
                flex_item_stretches_on_cross_axis(parent_style, child_style, horizontal);
            const auto margin = resolve_margin_edges(engine, child_style.margin, content.width, child_style);
            // The measured column path obtains margins by subtracting the
            // border size from its outer size. Direct addition can round
            // differently for nonzero margins, changing line/scroll thresholds.
            // Preserve that path even when the signed margins cancel each other.
            const bool stable_main_margins = horizontal || (margin.top == 0.f && margin.bottom == 0.f);
            const bool table_item = child_style.display == AETHER_DISPLAY_TABLE ||
                child_style.display == AETHER_DISPLAY_TABLE_ROW ||
                child_style.display == AETHER_DISPLAY_TABLE_CELL;
            if (!uses_content_basis && !table_item && !needs_column_content_minimum && stable_main_margins) {
                item.basis.content_main_size = 0.f;
                item.outer_main_size = horizontal
                    ? aether_thicknessf_horizontal(margin) : aether_thicknessf_vertical(margin);
                // Keep indices aligned with children/inputs. Only retained
                // measurement paths may dereference a base box below.
                base_boxes.push_back(nullptr);
                inputs.push_back(item);
                continue;
            }
            const float forced_border_cross = std::max(0.f,
                (horizontal ? content.height : content.width) -
                (horizontal ? aether_thicknessf_vertical(margin) : aether_thicknessf_horizontal(margin)));
            const float fit_cross = stretch_base_cross ? NAN : column_fit_width(child, child_style);
            base_boxes.push_back(layout_element(engine, styles, child,
                {content.x, content.y, content.width, content.height}, containing_height, content.y,
                false,
                horizontal ? 0.f : std::isfinite(fit_cross) ? fit_cross : forced_border_cross,
                (stretch_base_cross || std::isfinite(fit_cross)) && !horizontal,
                horizontal ? forced_border_cross : 0.f, stretch_base_cross && horizontal
                    ? forced_height_kind_e::definite : forced_height_kind_e::none,
                true, result, nullptr, nullptr,
                uses_content_basis || !horizontal ? &measurement : nullptr));
            item.basis.content_main_size = flex_box_main_size(base_boxes.back(), horizontal);
            inputs.push_back(item);
        }
    }

    for (size_t index = 0; index < children.size(); ++index) {
        const auto child_style = get_style(styles, children[index]);
        const auto measures = layout_measures(styles, children[index]);
        const char* main_property = horizontal ? "width" : "height";
        const auto* base_box = base_boxes[index];
        auto& item = inputs[index];
        // Follow the used basis: auto can transfer a definite specified main size;
        // content and unresolved percentage bases remain content-dependent.
        const auto semantic_main_is_definite = [&](aether_css_length length, float resolved, const char* property) {
            return std::isfinite(resolved) &&
                !(measures && measures->intrinsic_keyword(property) != aether::css::intrinsic_size_keyword::none) &&
                (!layout_measure_has_percentage(measures, property, length) || horizontal || containing_height.has_value());
        };
        const bool used_basis_is_definite =
            (item.basis.kind == AETHER_FLEX_BASIS_LENGTH &&
             semantic_main_is_definite(child_style.flex_basis.length, item.basis.resolved_length, "flex-basis")) ||
            (item.basis.kind == AETHER_FLEX_BASIS_AUTO &&
             semantic_main_is_definite(horizontal ? child_style.width : child_style.height,
                                       item.basis.specified_main_size, main_property));
        output.definite_main_heights.push_back(!horizontal &&
            (containing_height.has_value() || used_basis_is_definite));
        item.max_main_size = resolve_flex_main_border_size(
            engine, child_style, content, horizontal, main_size_is_definite,
            horizontal ? child_style.max_width : child_style.max_height, measures, horizontal ? "max-width" : "max-height", styles, children[index], result);
        const auto child_padding = resolve_padding_edges(engine, child_style.padding, content.width, child_style);
        const auto child_border = resolve_border_edges(engine, child_style, content.width);
        // Keep the raw border-box flex base, decoration and margins distinct.
        // In either axis percentage padding uses the containing inline size,
        // exactly as it does in the final layout_element box construction.
        item.main_decoration_size = horizontal
            ? aether_thicknessf_horizontal(child_padding) + aether_thicknessf_horizontal(child_border)
            : aether_thicknessf_vertical(child_padding) + aether_thicknessf_vertical(child_border);
        // The automatic minimum on a row's main axis is a min-content inline-size.
        // On a column's main axis it is a block-size at the item's resolved cross-size.
        // The base layout has already established that cross-size (including nested flex
        // allocation, controls and real line breaking), so it is the authoritative source
        // for the latter. Re-measuring through a parallel intrinsic-height walk loses the
        // horizontal constraints of nested rows and can let a column shrink an item below
        // its painted descendant extent.
        const bool zero_automatic_minimum = item.automatic_minimum.is_scroll_container;
        // An explicit minimum or scrollable overflow never consumes the content
        // suggestion. Keep the unused value finite for the resolver's validation.
        float content_size_suggestion = 0.f;
        if (!std::isfinite(item.min_main_size) && !zero_automatic_minimum) {
            content_size_suggestion = horizontal
                ? measure_intrinsic_width(engine, styles, children[index], child_style,
                                          child_padding, child_border, content.width, result,
                                          aether_intrinsic_size_mode_e::min_content)
                : flex_box_main_size(base_box, false);
        }
        item.automatic_minimum = {
            zero_automatic_minimum,
            content_size_suggestion, item.basis.specified_main_size, NAN, item.max_main_size
        };
        // Unlike every other flex input, explicit margins are signed.  A
        // negative margin reduces the item's outer main size and must take
        // part in line formation and free-space resolution (Flexbox §9.7).
        // Auto margins are still zero here and consumed in their later phase.
        if (base_box) {
            item.outer_main_size =
                flex_box_outer_main_size(base_box, horizontal) - flex_box_main_size(base_box, horizontal);
        }
        item.flex_grow = child_style.flex_grow;
        item.flex_shrink = child_style.flex_shrink;
    }

    const float available_main_size = main_size_is_definite
        ? (horizontal ? content.width : content.height)
        : NAN;
    output.resolution = aether_resolve_flexible_lengths({
        &inputs, available_main_size, layout_used_gap(styles, parent, parent_style,
            parent_style.flex_direction == AETHER_FLEX_DIRECTION_COLUMN || parent_style.flex_direction == AETHER_FLEX_DIRECTION_COLUMN_REVERSE, horizontal ? content.width : content.height, horizontal || containing_height.has_value()),
        parent_style.flex_wrap && main_size_is_definite
    });

    for (auto* base_box : base_boxes) delete base_box;
    base_boxes.clear();

    for (size_t index = 0; index < children.size(); ++index) {
        const auto child_style = get_style(styles, children[index]);
        const bool table_item = child_style.display == AETHER_DISPLAY_TABLE ||
            child_style.display == AETHER_DISPLAY_TABLE_ROW ||
            child_style.display == AETHER_DISPLAY_TABLE_CELL;
        const float target_main_size = output.resolution.items[index].target_main_size;
        if (defer_stretched_items && !table_item &&
            flex_item_stretches_on_cross_axis(parent_style, child_style, horizontal)) {
            const auto main_size = horizontal ? std::optional<float>(target_main_size)
                : deferred_column_stretch_main_size(engine, children[index], child_style,
                    target_main_size, content.width, containing_height);
            if (main_size) {
                // The final line cross-size is certified. Preserve the natural
                // scalar height without building its discarded tree. Defer the
                // final tree to stretch to retain public registration order.
                if (output.pending_stretch.empty()) output.pending_stretch.resize(children.size());
                output.pending_stretch[index] = {true, *main_size};
                output.boxes.push_back(nullptr);
                continue;
            }
        }
        const float fit_cross = column_fit_width(children[index], child_style);
        output.boxes.push_back(layout_element(engine, styles, children[index],
            {content.x, content.y, content.width, content.height}, containing_height, content.y,
            false,
            horizontal ? target_main_size : std::isfinite(fit_cross) ? fit_cross : 0.f,
            horizontal || std::isfinite(fit_cross),
            horizontal ? 0.f : target_main_size,
            horizontal ? forced_height_kind_e::none : output.definite_main_heights[index]
                ? forced_height_kind_e::definite : forced_height_kind_e::indefinite,
            true, result));
    }
    return output;
}

static float flex_line_used_main_size(const std::vector<aether_layout_box_s*>& boxes,
                                      const aether_flex_line_s& line,
                                      bool horizontal, float gap) {
    float used = gap * static_cast<float>(line.item_indices.empty() ? 0 : line.item_indices.size() - 1);
    for (const size_t index : line.item_indices) used += flex_box_outer_main_size(boxes[index], horizontal);
    return used;
}

// P0-05b: with `ascent` (baseline alignment active; NaN entries do not participate) the participants form one
// group whose extent is the largest ascent plus the largest descent below the shared baseline (Flexbox 9.4 step 8).
static float flex_line_cross_size(const std::vector<aether_layout_box_s*>& boxes,
                                  const aether_flex_line_s& line, bool horizontal,
                                  const std::vector<float>* ascent = nullptr) {
    float size = 0.f;
    float max_ascent = -INFINITY, max_below = 0.f;
    for (const size_t index : line.item_indices) {
        const float cross = flex_box_cross_size(boxes[index], horizontal);
        if (ascent && !ascent->empty() && std::isfinite((*ascent)[index])) {
            max_ascent = std::max(max_ascent, (*ascent)[index]);
            max_below = std::max(max_below, cross - (*ascent)[index]);
            continue;
        }
        size = std::max(size, cross);
    }
    if (std::isfinite(max_ascent)) size = std::max(size, max_ascent + max_below);
    return size;
}

/* Once line sizes are final, stretch only eligible items. Constraints can make
   an item overflow its line, but cannot grow that line or re-stretch siblings. */
static void stretch_flex_line_items(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    const std::vector<aether_node_s*>& children,
    resolved_flex_children_s& resolved,
    const aether_flex_line_s& line,
    const aether_rectf& content,
    percentage_height_s containing_height,
    const BoxStyleSnapshot& container_style,
    bool horizontal, float target_cross_size,
    aether_layout_result_s* result) {
    for (const size_t index : line.item_indices) {
        const auto child_style = get_style(styles, children[index]);
        if (!flex_item_stretches_on_cross_axis(container_style, child_style, horizontal)) continue;

        auto* previous = resolved.boxes[index];
        const bool pending = !resolved.pending_stretch.empty() && resolved.pending_stretch[index].pending;
        // Rows retain the idempotent width clamp. Columns retain the exact
        // natural content-box round trip and height clamp in the saved scalar.
        const float main_size = pending ? resolved.pending_stretch[index].main_size
                                        : flex_box_main_size(previous, horizontal);
        // The outer-minus-border difference is the signed margin sum. Negative
        // fixed margins enlarge the stretched border box; auto margins are zero.
        const float cross_margins = pending
            ? horizontal ? aether_thicknessf_vertical(resolve_margin_edges(
                engine, child_style.margin, content.width, child_style)) : 0.f
            : flex_box_cross_size(previous, horizontal) - flex_box_border_cross_size(previous, horizontal);
        const float available_border_cross_size = target_cross_size - cross_margins;
        if (pending && (!std::isfinite(cross_margins) || !std::isfinite(available_border_cross_size)))
            throw std::overflow_error("Non-finite deferred flex stretch size");
        const float forced_border_cross_size = std::max(0.f, available_border_cross_size);
        delete previous;

        resolved.boxes[index] = layout_element(engine, styles, children[index],
            {content.x, content.y, content.width, content.height}, containing_height, content.y,
            false,
            horizontal ? main_size : forced_border_cross_size, true,
            horizontal ? forced_border_cross_size : main_size,
            horizontal || resolved.definite_main_heights[index]
                ? forced_height_kind_e::definite : forced_height_kind_e::indefinite,
            true, result);
        if (pending) resolved.pending_stretch[index].pending = false;
    }
}

static void consume_flex_main_auto_margins(const std::vector<aether_layout_box_s*>& boxes,
                                           const std::vector<aether_node_s*>& children,
                                           const StyleLookup* styles,
                                           const aether_flex_line_s& line,
                                           bool horizontal, float available_main_size,
                                           float& used_main_size) {
    const float free = available_main_size - used_main_size;
    if (free <= 0.f) return;
    int auto_sides = 0;
    for (const size_t index : line.item_indices) {
        auto_sides += auto_margin_count(get_style(styles, children[index]), horizontal);
    }
    if (auto_sides == 0) return;
    const float share = free / static_cast<float>(auto_sides);
    for (const size_t index : line.item_indices) {
        const auto child_style = get_style(styles, children[index]);
        if (horizontal) {
            add_auto_margin_space(boxes[index],
                is_auto_margin(child_style.margin.left) ? share : 0.f, 0.f,
                is_auto_margin(child_style.margin.right) ? share : 0.f, 0.f);
        } else {
            add_auto_margin_space(boxes[index], 0.f,
                is_auto_margin(child_style.margin.top) ? share : 0.f, 0.f,
                is_auto_margin(child_style.margin.bottom) ? share : 0.f);
        }
    }
    used_main_size += free;
}

/* ── LayoutFlexChildren ────────────────────────────────────────────── */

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
    const intrinsic_measurement_s* intrinsic_measurement)
{
    const auto& children = collect_flex_items(styles, result, parent, style);

    // The collector is authoritative, including suppression of whitespace-only
    // sequences. Never reconstruct discarded text through an inline fallback.
    if (children.empty()) return 0.f;

    const auto writing = styles ? styles->lookup_measures(parent) : std::nullopt;
    const bool horizontal = flex_axis(style.flex_direction, writing && writing->direction_rtl(),
        writing ? writing->writing_mode() : 0).horizontal;
    const bool column = style.flex_direction == AETHER_FLEX_DIRECTION_COLUMN ||
        style.flex_direction == AETHER_FLEX_DIRECTION_COLUMN_REVERSE;
    const bool main_size_is_definite = horizontal || has_definite_height;
    const bool cross_size_is_definite = !horizontal || containing_height.has_value();
    const bool intrinsic_height = intrinsic_measurement &&
        intrinsic_measurement->ignores(parent, intrinsic_axis_e::height);
    // Use one formula for the certified line and the ordinary post-measurement
    // result. A numeric auto/min-height is not a percentage-height proof, nor
    // does flex-wrap become a single-line container merely by fitting one line.
    const auto used_cross_size_for_height = [&](float height) {
        return horizontal
            ? intrinsic_height ? height
                : clamp_border_height(engine, style, height + height_decorations,
                    container_height_reference.value_or(NAN), height_decorations, true, parent) - height_decorations
            : content.width;
    };
    const std::optional<float> definite_line_cross_size =
        !style.flex_wrap && !horizontal && std::isfinite(content.width)
            ? std::optional<float>(content.width)
            : horizontal && !style.flex_wrap && has_definite_height && containing_height.has_value()
                ? std::optional<float>(used_cross_size_for_height(content.height)) : std::nullopt;
    // SCROLL-GUTTER: Blink records every item's scrollbars when it is measured (flex_layout_algorithm.cc:1189
    // initial_scrollbars) and, when an item ends up with other bars, restarts the container ONCE with the bars that exist
    // now (:2815-2835 kNeedsRelayoutWithNoChildScrollbarChanges; :2837 the second run must be stable).
    std::vector<float> initial_bar_width;
    if (engine->scrollbar_classic) {
        initial_bar_width.reserve(children.size());
        for (auto* child : children)
            initial_bar_width.push_back(layout_scrollbar_horizontal_reserve(engine, result, child, get_style(styles, child)));
    }
    auto resolved = resolve_flex_children(engine, styles, children, parent, content, containing_height, style,
        horizontal, main_size_is_definite, cross_size_is_definite, definite_line_cross_size.has_value(), result);
    if (engine->scrollbar_classic) {
        bool restart = false;
        for (size_t index = 0; index < children.size() && !restart; ++index)
            restart = std::fabs(layout_scrollbar_horizontal_reserve(engine, result, children[index], get_style(styles, children[index])) -
                initial_bar_width[index]) > .001f;
        if (restart) {
            for (auto* box : resolved.boxes) if (box) result->discard_box_tree(box);
            resolved = resolve_flex_children(engine, styles, children, parent, content, containing_height, style,
                horizontal, main_size_is_definite, cross_size_is_definite, definite_line_cross_size.has_value(), result);
        }
    }
    const float gap = layout_used_gap(styles, parent, style, column,
        horizontal ? content.width : content.height, horizontal || containing_height.has_value());
    const float cross_gap = layout_used_gap(styles, parent, style, !column,
        horizontal ? content.height : content.width, !horizontal || containing_height.has_value());

    // Measure all natural line sizes before any box consumes auto margins or
    // is reconstructed for stretch. Lines own disjoint item indices, so the
    // second pass can reread each untouched line without temporary allocation.
    const auto& lines = resolved.resolution.lines;
    // P0-05b: first-baseline alignment. Only horizontal-tb rows and only when the host opted into Chrome line
    // metrics (same gate as the inline baseline model); anywhere else `baseline` behaves as start. Items with an
    // auto cross margin are excluded (Chrome 159), baseline-less items synthesise one from their border box.
    std::vector<float> item_ascent;
    if (layout_baseline_model(engine) && horizontal && !column && (!writing || writing->writing_mode() == 0)) {
        item_ascent.assign(children.size(), NAN);
        bool any = false;
        for (size_t index = 0; index < children.size(); ++index) {
            const auto child_style = get_style(styles, children[index]);
            if (flex_cross_alignment(style, child_style) != AETHER_ALIGN_BASELINE ||
                flex_cross_margins_are_auto(child_style, horizontal) || !resolved.boxes[index]) continue;
            float ascent = 0.f;
            if (layout_flex_item_baseline(engine, resolved.boxes[index], ascent)) { item_ascent[index] = ascent; any = true; }
        }
        if (!any) item_ascent.clear();
    }
    // P0-05b: align-content of a wrapping container (grid sidecar). `normal`/`stretch` keep the equal line stretch.
    const auto grid_sidecar = writing ? writing->grid() : aether::css::grid_style_ref{};
    const auto align_content = style.flex_wrap && grid_sidecar ? grid_sidecar->align_content : aether::css::grid_align::normal;
    const bool stretch_lines = align_content == aether::css::grid_align::normal || align_content == aether::css::grid_align::stretch;
    float natural_cross_size = cross_gap * static_cast<float>(lines.empty() ? 0 : lines.size() - 1);
    if (!definite_line_cross_size) {
        for (const auto& line : lines) {
            natural_cross_size += flex_line_cross_size(resolved.boxes, line, horizontal, &item_ascent);
        }
    }
    const float natural_cross_height = has_definite_height ? content.height : natural_cross_size;
    const float used_cross_size = definite_line_cross_size
        ? *definite_line_cross_size : used_cross_size_for_height(natural_cross_height);
    // Only the effective initial/stretch policy is represented by the style.
    // A wrapping container keeps natural lines on overflow, even for one line.
    const float line_stretch = style.flex_wrap && stretch_lines
        ? std::max(0.f, used_cross_size - natural_cross_size) / static_cast<float>(lines.empty() ? 1 : lines.size())
        : 0.f;

    float total_main_size = 0.f;
    placement.cross_extents.reserve(lines.size());
    placement.align_content = align_content;
    for (const auto& line : lines) {
        const float cross_extent = style.flex_wrap
            ? flex_line_cross_size(resolved.boxes, line, horizontal, &item_ascent) + line_stretch
            : used_cross_size;
        stretch_flex_line_items(engine, styles, children, resolved, line,
            content, containing_height, style, horizontal, cross_extent, result);
        placement.cross_extents.push_back(cross_extent);
        if (!item_ascent.empty()) {
            float line_max = NAN;
            for (const size_t index : line.item_indices)
                if (std::isfinite(item_ascent[index])) line_max = std::isfinite(line_max) ? std::max(line_max, item_ascent[index]) : item_ascent[index];
            placement.line_max_ascent.push_back(line_max);
            // Only the first line decides the container's own baseline (Flexbox 8.5).
            if (&line == &lines.front())
                for (const size_t index : line.item_indices)
                    if (std::isfinite(item_ascent[index])) resolved.boxes[index]->flex_baseline_item = true;
        }
        total_main_size = std::max(total_main_size,
            flex_line_used_main_size(resolved.boxes, line, horizontal, gap));
        for (const size_t index : line.item_indices) parent_box->add_child(resolved.boxes[index]);
    }
    placement.children = &children;
    placement.item_ascent = std::move(item_ascent);
    placement.boxes = std::move(resolved.boxes);
    placement.lines = std::move(resolved.resolution.lines);
    placement.gap = gap;
    placement.cross_gap = cross_gap;
    // Row sizing returns the already-clamped used size, not overflow extent.
    // Descendant overflow is still collected separately by layout_element.
    if (horizontal) return used_cross_size;
    return has_definite_height ? std::max(total_main_size, content.height) : total_main_size;
}

void place_flex_children(const StyleLookup* styles,
    aether_layout_box_s* parent_box, const flex_placement_plan_s& plan,
    aether_rectf final_content) {
    if (!plan.children) return;
    const auto& children = *plan.children;
    const auto& style = parent_box->style;
    const auto direction = styles ? styles->lookup_measures(parent_box->element) : std::nullopt;
    const auto axis = flex_axis(style.flex_direction, direction && direction->direction_rtl(), direction ? direction->writing_mode() : 0);
    const bool horizontal = axis.horizontal;
    // A numeric final size is enough for placement/auto margins. It is never
    // fed back into percentage or basis definiteness during item sizing.
    const float main_extent = horizontal ? final_content.width : final_content.height;
    const float main_origin = horizontal ? final_content.x : final_content.y;
    const float cross_origin = horizontal ? final_content.y : final_content.x;
    const float total_cross_extent = horizontal ? final_content.height : final_content.width;
    float cross_distance = 0.f;
    // P0-05b: align-content for a wrapping container. Free space is measured against the final content cross size
    // (an auto-height container has none). center/end are unsafe (may overflow at the start, Chrome 159); the
    // distributing values fall back to start when the free space is negative.
    float line_spacing = 0.f;
    if (style.flex_wrap && !plan.lines.empty()) {
        using aether::css::grid_align;
        const float lines_count = static_cast<float>(plan.lines.size());
        float used = plan.cross_gap * (lines_count - 1.f);
        for (const float extent : plan.cross_extents) used += extent;
        const float cross_free = total_cross_extent - used;
        switch (plan.align_content) {
        case grid_align::end: cross_distance = cross_free; break;
        case grid_align::center: cross_distance = cross_free / 2.f; break;
        case grid_align::space_between:
            if (cross_free > 0.f && lines_count > 1.f) line_spacing = cross_free / (lines_count - 1.f);
            break;
        case grid_align::space_around:
            if (cross_free > 0.f) { line_spacing = cross_free / lines_count; cross_distance = line_spacing / 2.f; }
            break;
        case grid_align::space_evenly:
            if (cross_free > 0.f) { line_spacing = cross_free / (lines_count + 1.f); cross_distance = line_spacing; }
            break;
        default: break;   // normal/stretch (lines already stretched) and start
        }
    }
    for (size_t line_index = 0; line_index < plan.lines.size(); ++line_index) {
        const auto& line = plan.lines[line_index];
        const float cross_extent = plan.cross_extents[line_index];
        float used_main_size = flex_line_used_main_size(plan.boxes, line, horizontal, plan.gap);
        consume_flex_main_auto_margins(plan.boxes, children, styles, line, horizontal,
            main_extent, used_main_size);
        const float free = main_extent - used_main_size;
        float spacing = plan.gap;
        float distance = flex_main_alignment_offset(style.justify_content, free, axis.logical_reverse);
        if (style.justify_content == AETHER_JUSTIFY_SPACE_BETWEEN && line.item_indices.size() > 1) {
            spacing += std::max(0.f, free) / static_cast<float>(line.item_indices.size() - 1);
        } else if (free > 0.f && line.item_indices.size() > 1 &&
                   (style.justify_content == AETHER_JUSTIFY_SPACE_AROUND || style.justify_content == AETHER_JUSTIFY_SPACE_EVENLY)) {
            // P0-05b: a lone item or negative free space keeps the `safe center` / start fallback of the offset function.
            const float count = static_cast<float>(line.item_indices.size());
            const float share = style.justify_content == AETHER_JUSTIFY_SPACE_AROUND ? free / count : free / (count + 1.f);
            distance = style.justify_content == AETHER_JUSTIFY_SPACE_AROUND ? share / 2.f : share;
            spacing += share;
        }
        for (const size_t index : line.item_indices) {
            auto* child_box = plan.boxes[index];
            const auto child_style = get_style(styles, children[index]);
            const bool has_cross_auto_margins = consume_flex_cross_auto_margins(
                child_box, child_style, !horizontal, cross_extent);
            float item_cross_distance = 0.f;
            if (!has_cross_auto_margins) {
                const float cross_free = cross_extent - flex_box_cross_size(child_box, horizontal);
                const int32_t alignment = flex_cross_alignment(style, child_style);
                if (alignment == AETHER_ALIGN_CENTER) item_cross_distance += cross_free / 2.f;
                else if (alignment == AETHER_ALIGN_END) item_cross_distance += cross_free;
                else if (alignment == AETHER_ALIGN_BASELINE && !plan.item_ascent.empty() &&
                         std::isfinite(plan.item_ascent[index]) && std::isfinite(plan.line_max_ascent[line_index]))
                    item_cross_distance += plan.line_max_ascent[line_index] - plan.item_ascent[index];
            }
            const float cross_position = flex_main_position(cross_origin, total_cross_extent,
                cross_distance + item_cross_distance, flex_box_cross_size(child_box, horizontal), axis.cross_reverse);
            // Reflect the margin box, retaining physical margins and the
            // item's own relative translation. Descendants translate, not mirror.
            const float outer_main = flex_box_outer_main_size(child_box, horizontal);
            const float main_position = flex_main_position(main_origin, main_extent,
                distance, outer_main, axis.reverse);
            const auto flow_margin = normal_flow_margin_box(child_box);
            offset_box(child_box,
                (horizontal ? main_position : cross_position) - flow_margin.x,
                (horizontal ? cross_position : main_position) - flow_margin.y);
            distance += outer_main + spacing;
        }
        cross_distance += cross_extent + plan.cross_gap + line_spacing;
    }
}
