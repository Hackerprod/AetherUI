#pragma once
namespace aether::rendering::html_ltr { class B0SourceSession; }
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>
#include <map>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include "../css/style_map_types.h"
#include "operation_pin.h"
#include "../css/style_c_export.h"
using aether::layout::BoxStyleSnapshot;
using aether::layout::StyleLookup;
using aether::layout::BoxStylePolicy;
using aether::layout::StyleOperationPin;
using aether::layout::LayoutOperationPin;
using aether::layout::CallbackEpochGuard;
#include "../css/measure_state.h"
#include "../css/text_offset_map.h"
#include "text_spacing.h"
#include "../dom/dom_types.h"
#include "../rendering/stacking.h"
#include "../rendering/text/shaped_run.h"
#include "../rendering/text/measurement_provider.h"
#include "synthetic_text_policy.h"
#include "../rendering/html_ltr/measure_bridge.h"

/* ── Internal layout types (mirrors C# LayoutBox/LayoutResult) ──── */

enum layout_box_kind_t : int32_t {
    LAYOUT_BOX_ROOT = 0,
    LAYOUT_BOX_ELEMENT,
    LAYOUT_BOX_TEXT,
};

// Construction-only facts for table-related effective-fixed overflow repair.
// Text boxes keep these invalid. No style pointers or callback samples are retained.
enum layout_scroll_completion_flag : uint8_t {
    LAYOUT_SCROLL_VALID = 1,
    LAYOUT_SCROLL_X = 2,
    LAYOUT_SCROLL_Y = 4,
    LAYOUT_SCROLL_TABLE_CELL = 8,
    // Viewport root (laid out with viewport_overflow_override): keeps the viewport height as base.
    LAYOUT_SCROLL_VIEWPORT = 16,
};

struct aether_layout_result_s;
// TABLES T1b: one resolved collapsed edge segment (side: aether_border_side_t value of the winning source side).
struct table_collapsed_edge_s {
    aether_rectf rect{};
    int32_t side = 0, style = 0;
    aether_color_rgba color{};
};
struct table_border_grid_s;
struct table_model_s;   // TABLES T2: sections / rows / placed cells / column constraints of one table (layout_table.cpp)
struct aether_style_map_s;
struct aether_layout_box_s;

// Allocation ownership is independent of the tree and published paint indexes.
// This view has no allocating operations; only the result can change membership.
class LayoutBoxRegistry {
public:
    class iterator {
    public:
        aether_layout_box_s* operator*() const noexcept { return box_; }
        iterator& operator++() noexcept;
        bool operator==(iterator other) const noexcept { return box_ == other.box_; }
        bool operator!=(iterator other) const noexcept { return !(*this == other); }
    private:
        friend class LayoutBoxRegistry;
        explicit iterator(aether_layout_box_s* box) noexcept : box_(box) {}
        aether_layout_box_s* box_;
    };
    LayoutBoxRegistry() noexcept = default;
    LayoutBoxRegistry(const LayoutBoxRegistry&) = delete;
    LayoutBoxRegistry& operator=(const LayoutBoxRegistry&) = delete;
    LayoutBoxRegistry(LayoutBoxRegistry&&) = delete;
    LayoutBoxRegistry& operator=(LayoutBoxRegistry&&) = delete;
    iterator begin() const noexcept { return iterator(head_); }
    iterator end() const noexcept { return iterator(nullptr); }
    bool empty() const noexcept { return head_ == nullptr; }
private:
    friend struct aether_layout_result_s;
    void link(aether_layout_box_s* box) noexcept;
    void unlink(aether_layout_box_s* box) noexcept;
    aether_layout_box_s* head_ = nullptr;
};

// Flow-construction state only: offsets refer to the explicit flow content origin.
// Node identities are pinned by the result assets; never retain a box/style pointer.
// A set of adjoining vertical margins: the largest positive and the most negative member. Collapsing a set is
// pos + neg (CSS 2.1 8.3.1); keeping both members makes collapsing associative over partitions, which a single
// pre-collapsed float is not for mixed signs ({30,-10} then -4 is 20, not 16).
struct margin_set_s {
    float pos = 0.f, neg = 0.f;
    margin_set_s() = default;
    explicit margin_set_s(float value) : pos(value > 0.f ? value : 0.f), neg(value < 0.f ? value : 0.f) {}
    void add(float value) { if (value > pos) pos = value; if (value < neg) neg = value; }
    void add(const margin_set_s& other) { add(other.pos); add(other.neg); }
    float collapsed() const { return pos + neg; }
};

struct block_static_anchor_s {
    aether_node_s* node = nullptr;
    aether_node_s* cursor_owner = nullptr;
    float inline_offset = 0.f;
    float block_offset = 0.f;
};

// Own horizontal scroll contribution only. Keep the original x origin rather
// than a delta from a distant fragment, preserving a small hanging edge.
// Vertical bounds always come from current physical content geometry: storing
// a distant y origin would lose height when a large placement cancels to zero.
struct layout_scroll_proxy_s {
    double left = 0., right = 0.;
    float reference_content_x = 0.f;
    bool valid = false;
};

struct aether_layout_box_s {
    aether_layout_result_s* owner = nullptr;
    layout_box_kind_t kind = LAYOUT_BOX_ELEMENT;
    aether_node_s*    element = nullptr;
    BoxStyleSnapshot style{};
    aether_node_s* presentation_owner = nullptr;
    std::vector<aether_layout_box_s*> children;
    // Cleared by positioned completion, including deferred table-cell completion.
    // Published snapshots and clones never contain logical construction records.
    std::vector<block_static_anchor_s> block_static_anchors;
    std::string text;
    aether::rendering::text::Placement native_text;
    aether::rendering::html_ltr::AtomicControlPlacement atomic_control;
    bool  is_atomic_control = false;
    bool is_initial_canvas = false;
    std::string control_display_text;
    bool control_shows_placeholder = false;
    // UA-CB: native checkbox/radio (kind 0 none, 1 checkbox, 2 radio). `native` is false for appearance:none, which is a normal box.
    // Captured at layout like control_display_text: painting never reads the live DOM.
    uint8_t checkable_kind = 0;
    bool checkable_checked = false, checkable_disabled = false, checkable_native = false;
    float checkable_scale = 1.f;   // device scale the theme part is painted at (13 css px intrinsic, 1 px border, 2 px radius, ...)
    aether_scroll_metrics_t scroll{};
    bool visual_sample_valid = false;
    bool visual_has_transform = false;
    aether_transform_matrix visual_transform{1,0,0,1,0,0};
    float visual_opacity = 1.f;
    int64_t visual_timestamp = 0;
    std::weak_ptr<node_identity_s> visual_identity;

    // Used vertical margins visible to the enclosing block formatting context.
    // They begin as the specified margins and may be collapsed through children.
    float collapsed_margin_before = 0.f;
    float collapsed_margin_after = 0.f;
    // G5: the margin sets behind the two floats above (flow loop only).
    margin_set_s margin_before_set, margin_after_set;
    // G5: an empty block whose top and bottom margins adjoin (and adjoin its children's, which are all such
    // blocks themselves): its margins collapse through it with the surrounding sibling margins.
    bool margins_collapse_through = false;

    // Only this box's relative inset; ancestor and placement translations are excluded.
    float own_relative_dx = 0.f;
    float own_relative_dy = 0.f;
    // LH-02: top of the line box this fragment/atom sits on, set only on lines that hold a baseline-aligned
    // atomic inline box (NaN otherwise). Translates with the box geometry; used as the static position of
    // out-of-flow siblings, which stay at the line top while the in-flow content shifts to the baseline.
    float inline_line_top = NAN;
    // V1a: vertical offset (down positive) of the baseline of this fragment / atomic box from the baseline of the line it sits on, set by
    // `vertical-align` (its own shift plus its ancestors'). Container baselines (inline-block, flex item) subtract it: Blink takes the baseline
    // of the LAST LINE, not of a shifted box in it. Translates with nothing (an offset, not a position).
    float inline_baseline_shift = 0.f;
    // P0-05b: a flex item of the FIRST line of a horizontal-tb row container that participates in baseline
    // alignment (the container's own baseline then comes from it, CSS Flexbox 8.5). Never set for grid/column.
    bool flex_baseline_item = false;
    // P0-07: a box (text fragment or atomic inline box with its whole subtree) cut off by `text-overflow: ellipsis`.
    // It keeps its real geometry (scrollable extent and DOM-like enumeration still see the full line) but is never
    // painted and never hit-tested. Internal: not part of any public header.
    bool ellipsis_hidden = false;

    aether_thicknessf used_border{};
    aether_rectf margin_box{};
    aether_rectf border_box{};
    aether_rectf padding_box{};
    aether_rectf content_box{};
    layout_scroll_proxy_s scroll_proxy{};
    float scroll_flow_height = 0.f;
    float scroll_base_height = NAN;
    uint8_t scroll_completion_flags = 0;
    // SCROLL-GUTTER (ABI 0.47): classic scrollbars. `scrollbar_inset` is the space reserved between the border and the
    // padding (it is part of padding_box, not of the client box); `scrollbar_bars` says which tracks are painted/hit
    // (bit0 vertical, bit1 horizontal, bit2 vertical track on the left). All zero in the default overlay model.
    aether_thicknessf scrollbar_inset{};
    uint8_t scrollbar_bars = 0;
    // TABLES T1a: 1 = table row group, 2 = table row. Blink paints their background INTO the cells (never over the spacing between
    // cells): paint/table_painters.cc:731 TableSectionPainter::PaintBoxDecorationBackground -> :812 PaintTablePartBackgroundIntoCells
    // -> :883 TableCellPainter::PaintBackgroundForTablePart. The display list builder reads this flag.
    uint8_t table_part = 0;
    // TABLES T1b: a cell / table of a border-collapse:collapse table. `used_border` then holds the HALF collapsed widths (they
    // size the box, like Blink GetCellBorders table_borders.cc:335) and the box does NOT paint its own border: the table paints
    // every collapsed edge (paint/table_painters.cc:518 PaintCollapsedBorders).
    bool border_painted_by_table = false;
    // The collapsed edge rectangles of a table box, RELATIVE to the table content box origin (they survive offset_box).
    std::vector<table_collapsed_edge_s> collapsed_edges;
    // padding box minus the reserved bars: the scrollport / containing block of positioned descendants.
    aether_rectf client_box() const noexcept {
        return {padding_box.x + scrollbar_inset.left, padding_box.y + scrollbar_inset.top,
            std::max(0.f, padding_box.width - scrollbar_inset.left - scrollbar_inset.right),
            std::max(0.f, padding_box.height - scrollbar_inset.top - scrollbar_inset.bottom)};
    }

    aether_layout_box_s() = default;
    aether_layout_box_s(const aether_layout_box_s&) = delete;
    aether_layout_box_s& operator=(const aether_layout_box_s&) = delete;
    aether_layout_box_s(aether_layout_box_s&&) = delete;
    aether_layout_box_s& operator=(aether_layout_box_s&&) = delete;
    ~aether_layout_box_s() noexcept;

    void add_child(aether_layout_box_s* child) { children.push_back(child); }

    /* recursive descendant+self count (matches C# DescendantsAndSelf) */
    int descendants_and_self() const {
        int n = 1;
        for (auto* c : children) n += c->descendants_and_self();
        return n;
    }
private:
    friend class LayoutBoxRegistry;
    aether_layout_box_s* registry_prev_ = nullptr;
    aether_layout_box_s* registry_next_ = nullptr;
};

// ── INL-01b: inline box fragments (result-level side table) ──────────────────────────────────────────────────
// A non-atomic inline element has no layout box (its text is flattened into text boxes of the block). Blink gives it one
// fragment per line (getClientRects / getBoundingClientRect, core/dom/element.cc:3642, layout/layout_inline.cc:404-475).
// The engine keeps the same facts here. A fragment is stored RELATIVE to an anchor leaf box of its inline run (the origin of
// the anchor's content box) and resolved against the anchor's CURRENT position when it is read: the engine shifts the children
// of a block one by one after the lines are built (button centring, table cells, flex / grid items, margin collapsing), so an
// absolute rectangle would go stale. The table is keyed by element for queries and by anchor for erasure; boxes that die
// (re-layout, discarded provisional passes) erase their entries, clones remap the anchors.
enum inline_fragment_flag_e : uint32_t {
    INLINE_FRAGMENT_FIRST = 1,   // the first fragment of the element (carries the start edge)
    INLINE_FRAGMENT_LAST = 2,    // the last fragment of the element (carries the end edge)
    INLINE_FRAGMENT_BOXED = 4,   // Blink creates a box fragment (own font box + border / padding); otherwise culled: union of the children
    INLINE_FRAGMENT_BR = 8,      // the zero-width control item of a <br>
};
struct inline_fragment_s {
    const aether_layout_box_s* anchor = nullptr;
    bool anchor_is_leaf = true;                // false: the anchor is the block itself (a run without any leaf box)
    float dx = 0.f, dy = 0.f, width = 0.f, height = 0.f;   // border box, relative to the anchor origin
    aether_thicknessf border{}, padding{};     // sliced: the start side only on the first fragment, the end side only on the last
    uint32_t flags = 0;
    uint32_t line = 0;                         // line index inside the inline run
};
struct inline_fragment_view_s {
    aether_rectf border_box{};
    aether_thicknessf border{}, padding{};
    uint32_t flags = 0, line = 0;
};
inline aether_rectf layout_inline_anchor_origin(const inline_fragment_s& fragment) {
    const auto* box = fragment.anchor;
    const float own_dx = fragment.anchor_is_leaf ? box->own_relative_dx : 0.f, own_dy = fragment.anchor_is_leaf ? box->own_relative_dy : 0.f;
    return {box->content_box.x - own_dx, box->content_box.y - own_dy, 0.f, 0.f};
}
class InlineFragmentTable {
public:
    bool empty() const noexcept { return by_element_.empty(); }
    void add(const aether_node_s* element, const inline_fragment_s& fragment) {
        by_element_[element].push_back(fragment);
        auto& owners = by_anchor_[fragment.anchor];
        if (owners.empty() || owners.back() != element) owners.push_back(element);
    }
    // Called when a layout box dies: every fragment anchored to it goes with it.
    void erase_anchor(const aether_layout_box_s* anchor) noexcept {
        if (by_anchor_.empty()) return;
        const auto found = by_anchor_.find(anchor);
        if (found == by_anchor_.end()) return;
        for (const auto* element : found->second) {
            const auto it = by_element_.find(element);
            if (it == by_element_.end()) continue;
            auto& list = it->second;
            list.erase(std::remove_if(list.begin(), list.end(), [&](const inline_fragment_s& f) { return f.anchor == anchor; }), list.end());
            if (list.empty()) by_element_.erase(it);
        }
        by_anchor_.erase(found);
    }
    size_t count(const aether_node_s* element) const {
        const auto it = by_element_.find(element);
        return it == by_element_.end() ? 0 : it->second.size();
    }
    bool get(const aether_node_s* element, size_t index, inline_fragment_view_s& out) const {
        const auto it = by_element_.find(element);
        if (it == by_element_.end() || index >= it->second.size()) return false;
        const auto& f = it->second[index];
        const auto origin = layout_inline_anchor_origin(f);
        out.border_box = {origin.x + f.dx, origin.y + f.dy, f.width, f.height};
        out.border = f.border; out.padding = f.padding; out.flags = f.flags; out.line = f.line;
        return true;
    }
    template<class Map> void copy_from(const InlineFragmentTable& source, const Map& boxes) {
        for (const auto& entry : source.by_element_)
            for (auto fragment : entry.second) {
                const auto found = boxes.find(fragment.anchor);
                if (found == boxes.end()) continue;
                fragment.anchor = found->second;
                add(entry.first, fragment);
            }
    }
private:
    std::unordered_map<const aether_node_s*, std::vector<inline_fragment_s>> by_element_;
    std::unordered_map<const aether_layout_box_s*, std::vector<const aether_node_s*>> by_anchor_;
};

// Keep traversal usable by internal header consumers linked to the hidden core.
inline LayoutBoxRegistry::iterator& LayoutBoxRegistry::iterator::operator++() noexcept {
    box_ = box_->registry_next_;
    return *this;
}

inline aether::style::ComputedStyleReadView layout_box_style(
    const aether_layout_box_s* box, const StyleLookup& styles, BoxStylePolicy policy)
{
    return styles.lookup_box(*box, policy);
}

// Immutable optional hit-order metadata. A missing table/entry means unavailable;
// an entry with no indices explicitly means DOM order, never construction failure.
struct LayoutHitOrderTable {
    std::unordered_map<const aether_layout_box_s*, std::vector<aether::stacking::stack_item_t>> entries;
};
class LayoutHitOrderView {
    std::vector<aether::stacking::stack_item_t> fallback_;
    const std::vector<aether::stacking::stack_item_t>* borrowed_ = nullptr;
    const auto& items() const { return borrowed_ ? *borrowed_ : fallback_; }
public:
    LayoutHitOrderView(const LayoutHitOrderView&) = delete;
    LayoutHitOrderView& operator=(const LayoutHitOrderView&) = delete;
    LayoutHitOrderView(LayoutHitOrderView&&) = default;
    LayoutHitOrderView& operator=(LayoutHitOrderView&&) = default;
    explicit LayoutHitOrderView(const std::vector<aether::stacking::stack_item_t>* p) : borrowed_(p) {}
    explicit LayoutHitOrderView(std::vector<aether::stacking::stack_item_t>&& v) : fallback_(std::move(v)) {}
    bool empty() const { return items().empty(); }
    auto rbegin() const { return items().rbegin(); }
    auto rend() const { return items().rend(); }
};
inline LayoutHitOrderView layout_hit_order(const aether_layout_box_s*, const StyleLookup&, BoxStylePolicy);

// Internal opt-in measurement, thread-local and disabled in normal use.
struct LayoutHitOrderMetrics { size_t classifications=0, sorts=0, cache_hits=0, fallbacks=0; };
inline thread_local LayoutHitOrderMetrics* layout_hit_order_metrics = nullptr;

// Empty means exact DOM order. Classification is shared by paint and hit testing,
// including children later omitted for visibility, display or pointer events.
inline std::vector<aether::stacking::stack_item_t> layout_children_paint_order(
    const aether_layout_box_s* box, const StyleLookup& styles, BoxStylePolicy policy)
{
    using namespace aether::stacking;
    const auto classify = [&styles, policy](const aether_layout_box_s* child) {
        if (layout_hit_order_metrics) ++layout_hit_order_metrics->classifications;
        if (child->kind == LAYOUT_BOX_TEXT || child->is_atomic_control) return paint_classification_t{};
        const auto view = layout_box_style(child, styles, policy);
        auto classification = classify_element_paint(view.scalars());
        // A static transformed box paints at stack level zero, not in-flow.
        // Its declared z-index remains inapplicable (except flex items, outside
        // this local stacking profile). Share the phase with hit testing.
        if (view.scalars().position == AETHER_POSITION_STATIC && !view.transforms().empty())
            classification.cls = paint_class_t::auto_;
        return classification;
    };
    bool needs_order = false;
    for (auto* child : box->children) {
        const auto classification = classify(child);
        if (classification.has_explicit_z_index ||
            (child->kind == LAYOUT_BOX_ELEMENT && !layout_box_style(child, styles, policy).transforms().empty())) {
            needs_order = true; break;
        }
    }
    if (!needs_order) return {};
    std::vector<stack_item_t> items;
    items.reserve(box->children.size());
    for (size_t index = 0; index < box->children.size(); ++index) {
        auto* child = box->children[index];
        const auto classification = classify(child);
        stack_item_t item;
        item.dom_index = static_cast<int32_t>(index);
        item.is_inline_content = child->kind == LAYOUT_BOX_TEXT || child->is_atomic_control;
        item.cls = classification.cls;
        item.z_value = classification.z_value;
        item.has_explicit_z_index = classification.has_explicit_z_index;
        items.push_back(item);
    }
    if (layout_hit_order_metrics) ++layout_hit_order_metrics->sorts;
    stable_sort_stack_items(items);
    return items;
}

inline aether::layout::Presentation layout_box_presentation_style(
    const aether_layout_box_s* box, const StyleLookup& styles, BoxStylePolicy policy)
{
    return styles.presentation(*box, policy);
}
inline aether_node_s* layout_box_hit_owner(const aether_layout_box_s* box) {
    return box->presentation_owner ? box->presentation_owner : box->element;
}

// Every input path reverses the exact immutable sample consumed by paint.
inline bool layout_box_unmap_visual(const aether_layout_box_s* box, float& x, float& y) {
    if (!box->visual_sample_valid || !box->visual_has_transform) return true;
    const auto& m = box->visual_transform;
    const double determinant = double(m.m11)*m.m22-double(m.m12)*m.m21;
    if (!std::isfinite(determinant) || determinant == 0) return false;
    const double px=double(x)-m.dx, py=double(y)-m.dy;
    const double nx=(px*m.m22-py*m.m21)/determinant;
    const double ny=(py*m.m11-px*m.m12)/determinant;
    if (!std::isfinite(nx)||!std::isfinite(ny)) return false;
    x=float(nx);y=float(ny);return std::isfinite(x)&&std::isfinite(y);
}
inline bool layout_box_input_alive(const aether_layout_box_s* box) {
    if (!box->visual_sample_valid || !box->element) return true;
    auto identity=box->visual_identity.lock();
    return identity && identity->alive && identity->attached;
}
// Own ordinary input area. Keep the existing inclusive/degenerate rect semantics.
// This predicate is deliberately independent of traversal, clipping and eligibility.
inline bool layout_box_contains_own_content(const aether_layout_box_s* box, float x, float y)
{
    return aether_rectf_contains(box->border_box, {x, y});
}

struct inline_item_s {
    // Raw decoded DOM identity is separate from the effective style owner.
    // Anonymous/generated joined sequences leave this null. B2 rejects those.
    aether_node_s* source_node = nullptr;
    size_t source_begin = 0;
    size_t source_end = 0;

    aether_node_s*        element = nullptr;
    BoxStyleSnapshot style{};
    aether_node_s* presentation_owner = nullptr;
    // `text` is the text AFTER `text-transform` (every layout/paint consumer reads this); source_begin/source_end
    // stay in DOM-text coordinates. TT: `transform_edits` is the UTF-8 byte offset map between the two (Blink
    // TextOffsetMap breakpoints, css/text_offset_map.h), empty when the transform kept every byte length.
    // Offset maps are satisfied at API level only: no layout code reads it (no caret / selection / DOM-offset hit
    // test exists). Anything that one day needs a DOM offset must go through map_transformed_to_source.
    std::pmr::string       text;
    std::pmr::vector<aether::text_offset_map::entry> transform_edits;
    explicit inline_item_s(std::pmr::memory_resource* r=std::pmr::get_default_resource()):text(r),transform_edits(r){}
    bool is_atomic = false;
    bool is_line_break = false;
    // Collection-time marker: flattened inline decoration disables the entire
    // hanging sequence, including empty decorated elements.
    bool hanging_barrier = false;
    // Admission evidence and formerly discarded whitespace are retained for
    // the homogeneous source-unit path, but invisible to every legacy path.
    bool legacy_ignored = false;
    bool unit_barrier = false;
    // Only the final flow collector creates these zero-consumption markers.
    size_t block_anchor_index = static_cast<size_t>(-1);
    // LH-02b: zero-width markers around a flattened inline element whose own font / line-height
    // differ from the enclosing one. They carry the element's strut (ascent/descent pair) to the
    // lines the element is open on; they never create a line, a fragment or text.
    enum class strut_event_e : uint8_t { none, open, close };
    strut_event_e strut_event = strut_event_e::none;
    // INL-01a: the same open/close pair also carries the horizontal margin/border/padding of the element
    // (marker_edges). Blink models these as open/close tag items with an inline size
    // (line_breaker.cc:4096-4222). marker_strut says whether the pair carries a strut as well.
    bool marker_strut = false;
    bool marker_edges = false;

    static inline_item_s block_anchor(size_t index) {
        inline_item_s i;
        i.block_anchor_index = index;
        return i;
    }

    static inline_item_s strut_marker(aether_node_s* el, const BoxStyleSnapshot& s, strut_event_e event, std::pmr::memory_resource* r=std::pmr::get_default_resource(),
                                      bool strut=true, bool edges=false) {
        inline_item_s i(r);
        i.element = el;
        i.style = s;
        i.strut_event = event;
        i.marker_strut = strut;
        i.marker_edges = edges;
        // not a unit barrier: the source-unit (text-only) resolver carries the markers itself
        return i;
    }
    static inline_item_s text_item(aether_node_s* el, const BoxStyleSnapshot& s,
                                   std::string_view t, std::pmr::memory_resource* r=std::pmr::get_default_resource()) {
        inline_item_s i(r);
        i.element = el;
        i.style = s;
        i.text = t;
        return i;
    }
    static inline_item_s atomic(aether_node_s* el, const BoxStyleSnapshot& s) {
        inline_item_s i;
        i.element = el;
        i.style = s;
        i.is_atomic = true;
        return i;
    }
    static inline_item_s line_break(aether_node_s* el, const BoxStyleSnapshot& s) {
        inline_item_s i;
        i.element = el;
        i.style = s;
        i.is_line_break = true;
        i.source_node = el;
        return i;
    }
};

struct aether_layout_result_s {
    // Non-owning, RAII-bound to private construction. Never copied to clones.
    aether::rendering::html_ltr::B2TranslationSink* b2_translation_sink = nullptr;
    // Built once from the finalized reachable tree. Clones deliberately default
    // to unavailable. Readers never mutate it and painting never consults it.
    std::unique_ptr<const LayoutHitOrderTable> hit_order_cache;
    void build_hit_order_cache() noexcept;
    size_t references = 1;
    aether_layout_box_s* root = nullptr;
    // Immutable effective context for this result, installed before all passes.
    bool effective_context_enabled = false;
    std::unordered_set<aether_node_s*> effective_fixed_container_nodes;
    aether::layout::LayoutAssetsRef assets;
    std::unique_ptr<aether::layout::MutableLayoutOverlay> build_overlay;
    std::unordered_map<aether_node_s*, aether_layout_box_s*> primary_boxes;
    std::vector<aether_layout_box_s*> paint_order;
    // INL-01b: per-element inline box fragments (opted-in hosts only; empty otherwise).
    InlineFragmentTable inline_fragments;
    // One anonymous-item sequence per flex container.  Intrinsic measurement
    // and final layout reuse these exact nodes, avoiding duplicate synthetic
    // DOM ownership during provisional passes.
    std::unordered_map<aether_node_s*, std::vector<aether_node_s*>> anonymous_flex_items;
    // P0-04: row-contribution measurements of grid items (outer height at a given area/forced width), so nested
    // auto-row grids do not re-measure the same subtree at every level. Key: node, area width bits, forced width bits.
    std::map<std::tuple<const aether_node_s*, uint32_t, uint32_t>, float> grid_measure_memo;
    // SCROLL-GUTTER: the final bar reserve of every classic scroll container laid out so far in this layout call
    // (Blink keeps the bars on the PaintLayerScrollableArea; intrinsic widths use "the bars that exist now").
    std::unordered_map<const aether_node_s*, aether_thicknessf> scrollbar_reserve_map;
    float root_font_size = 16.f;
    aether_sizef viewport{};
    uint32_t scale_quarters = 4;
    // SCROLL-GUTTER: the engine ran with the classic scrollbar model (no overlay chrome for boxes without a reserved bar).
    bool scrollbar_classic = false;
    // The viewport scrollbar (classic model): space taken from the initial containing block and which tracks exist.
    aether_thicknessf viewport_reserve{};
    uint8_t viewport_bars = 0;
    // CSS Overflow 3.3: the viewport's used overflow, propagated from the root
    // (or its first body child). The root box's scroll metrics use these while
    // the root's own style keeps its used value for paint and chrome.
    int32_t viewport_overflow_x = AETHER_OVERFLOW_VISIBLE;
    int32_t viewport_overflow_y = AETHER_OVERFLOW_VISIBLE;
    // Measurement passes can build detached trees. Only final-layout boxes are
    // published through the query and paint indexes.
    bool records_boxes = true;
    // Only published cells finished by the collected table algorithm enable repair.
    bool has_finalized_table_cells = false;
    // TABLES T1b: collapsed-border grids by table node, and the half borders they assign to the table and its cells.
    std::unordered_map<const aether_node_s*, std::shared_ptr<table_border_grid_s>> collapsed_grids;
    std::unordered_map<const aether_node_s*, aether_thicknessf> collapsed_borders;
    // TABLES T2: table structure + column constraints by table node (every cell is measured once per result).
    std::unordered_map<const aether_node_s*, std::shared_ptr<table_model_s>> table_models;
    size_t live_box_count = 0;
    bool abandoned = false;
    LayoutBoxRegistry allocated_boxes;

    aether_layout_result_s() = default;
    aether_layout_result_s(const aether_layout_result_s&) = delete;
    aether_layout_result_s& operator=(const aether_layout_result_s&) = delete;
    aether_layout_result_s(aether_layout_result_s&&) = delete;
    aether_layout_result_s& operator=(aether_layout_result_s&&) = delete;
    ~aether_layout_result_s() noexcept;

    aether_layout_box_s* create_box();
    // Published boxes may be replaced by a later layout pass. Destruction must
    // remove the exact instance, including text fragments that have no primary
    // box entry, before its storage can be reused.
    void unregister_box(aether_layout_box_s* box) noexcept {
        if (discarding_) return; // SCROLL-GUTTER: discard_box_tree already removed the whole subtree in one sweep
        paint_order.erase(std::remove(paint_order.begin(), paint_order.end(), box), paint_order.end());
        if (box->element) {
            const auto it = primary_boxes.find(box->element);
            if (it != primary_boxes.end() && it->second == box) primary_boxes.erase(it);
        }
    }

    // SCROLL-GUTTER: frees a discarded provisional pass (a scroll container laid out again with a new bar) in
    // O(subtree + paint_order) instead of one paint_order scan per box.
    void discard_box_tree(aether_layout_box_s* root) noexcept;

    aether_layout_box_s* find_primary_box(aether_node_s* element) const {
        auto it = primary_boxes.find(element);
        return it != primary_boxes.end() ? it->second : nullptr;
    }

    bool accepts_style_map(const aether_style_map_s* override_styles) const noexcept {
        StyleOperationPin pin(assets, aether::style::pin_style_map(override_styles), override_styles != nullptr);
        return pin.accepts_override();
    }
    aether_node_s* hit_test(float x, float y, const StyleLookup& styles, BoxStylePolicy policy,
        aether_scroll_offset_fn offsets = nullptr, void* data = nullptr) const {
        if (!root || (assets && !assets->structure_valid())) return nullptr;
        return hit_test_recursive(root, x, y, styles, policy, offsets, data);
    }

private:
    friend struct aether_layout_box_s;
    const std::unordered_set<const aether_layout_box_s*>* discarding_ = nullptr;
    void release_box(aether_layout_box_s* box) noexcept;
    // mode 0: the box and its subtree; 1: the subtree only (a table row / section whose own area is tested later); 2: only the
    // box's own content (the second pass over rows / sections).
    static aether_node_s* hit_test_recursive(aether_layout_box_s* box, float x, float y,
                                              const StyleLookup& styles, BoxStylePolicy policy,
                                              aether_scroll_offset_fn offsets, void* data, int mode = 0) {
        if (!layout_box_input_alive(box) || box->ellipsis_hidden || !layout_box_unmap_visual(box, x, y)) return nullptr;
        const auto style_view = layout_box_style(box, styles, policy);
        const auto& style = style_view.scalars();
        if (style.display == AETHER_DISPLAY_NONE) return nullptr;
        const auto& presentation = layout_box_presentation_style(box, styles, policy);
        // A scroll offset moves only descendants; the scroll container's own
        // border/padding box remains in viewport coordinates.
        float child_x = x;
        float child_y = y;
        const bool scroll_container = box->element &&
            (box->scroll.scrollable_overflow_x > 0.f || box->scroll.scrollable_overflow_y > 0.f);
        if (scroll_container && offsets) {
            const auto requested = offsets(box->element, data);
            child_x += std::clamp(requested.x, 0.f, box->scroll.scrollable_overflow_x);
            child_y += std::clamp(requested.y, 0.f, box->scroll.scrollable_overflow_y);
        }
        const bool clips_children =
            style.overflow_x != AETHER_OVERFLOW_VISIBLE ||
            style.overflow_y != AETHER_OVERFLOW_VISIBLE;
        if (mode != 2 && (!clips_children || ((style.overflow_x == AETHER_OVERFLOW_VISIBLE || (x >= box->padding_box.x && x <= box->padding_box.x + box->padding_box.width)) && (style.overflow_y == AETHER_OVERFLOW_VISIBLE || (y >= box->padding_box.y && y <= box->padding_box.y + box->padding_box.height))))) {
            const auto order = layout_hit_order(box, styles, policy);
            // TABLES T2: the area of a row / row group is painted UNDER every cell (Blink paints cell backgrounds above the
            // rows), so a cell of an earlier row that spans down into a later row must win over that row's own box. Cells of
            // every row first (mode 1), the rows' own content afterwards (mode 2).
            const bool table_like = box->table_part == 1 || (box->kind == LAYOUT_BOX_ELEMENT && style.display == AETHER_DISPLAY_TABLE);
            const auto each_child = [&](auto&& visit) -> aether_node_s* {   // reverse paint order
                if (order.empty()) {
                    for (auto it = box->children.rbegin(); it != box->children.rend(); ++it)
                        if (auto* found = visit(*it)) return found;
                } else {
                    for (auto it = order.rbegin(); it != order.rend(); ++it)
                        if (auto* found = visit(box->children[it->dom_index])) return found;
                }
                return nullptr;
            };
            if (table_like) {
                if (auto* found = each_child([&](aether_layout_box_s* child) {
                        return hit_test_recursive(child, child_x, child_y, styles, policy, offsets, data, child->table_part ? 1 : 0); }))
                    return found;
                if (auto* found = each_child([&](aether_layout_box_s* child) -> aether_node_s* {
                        return child->table_part ? hit_test_recursive(child, child_x, child_y, styles, policy, offsets, data, 2) : nullptr; }))
                    return found;
            } else if (auto* found = each_child([&](aether_layout_box_s* child) {
                        return hit_test_recursive(child, child_x, child_y, styles, policy, offsets, data); }))
                return found;
        }
        if (mode != 1 && presentation.visible && presentation.pointer_events != AETHER_POINTER_EVENTS_NONE &&
            layout_box_contains_own_content(box, x, y)) return layout_box_hit_owner(box);
        return nullptr;
    }
};

inline void aether_layout_result_s::build_hit_order_cache() noexcept {
    // Construction-only, before publication; never rebuild a published table.
    if (hit_order_cache) return;
    // Optimization only: never convert an otherwise valid layout into OOM.
    // All allocation is transactional, including the traversal stack.
    try {
        if (!root || !assets) return;
        auto pending = std::make_unique<LayoutHitOrderTable>();
        StyleLookup styles(assets, {}, false);
        std::vector<const aether_layout_box_s*> work{root};
        size_t children_total = 0;
        constexpr size_t max_boxes = 1024 * 1024;
        while (!work.empty()) {
            const auto* box = work.back(); work.pop_back();
            // Bound optional retained/work memory. No partial table is exposed.
            if (pending->entries.size() >= max_boxes || box->children.size() > max_boxes - children_total) return;
            children_total += box->children.size();
            pending->entries.emplace(box, layout_children_paint_order(box, styles, BoxStylePolicy::snapshot));
            work.insert(work.end(), box->children.begin(), box->children.end());
        }
        hit_order_cache = std::move(pending);
    } catch (const std::bad_alloc&) {
        // Existing uncached algorithm remains the authoritative fallback.
    }
}
inline LayoutHitOrderView layout_hit_order(const aether_layout_box_s* box,
    const StyleLookup& styles, BoxStylePolicy policy) {
    const auto* owner = box->owner;
    if (owner && owner->hit_order_cache && policy == BoxStylePolicy::snapshot &&
        !styles.override_supplied() && styles.matches_assets(owner->assets)) {
        // Empty child order is invariant. Avoid a hash lookup for every leaf
        // in long miss/back-order traversals (no coordinates or hit cached).
        if (box->children.empty()) {
            if (layout_hit_order_metrics) ++layout_hit_order_metrics->cache_hits;
            return LayoutHitOrderView(nullptr);
        }
        const auto it = owner->hit_order_cache->entries.find(box);
        if (it != owner->hit_order_cache->entries.end()) {
            if (layout_hit_order_metrics) ++layout_hit_order_metrics->cache_hits;
            return LayoutHitOrderView(&it->second);
        }
    }
    if (layout_hit_order_metrics) ++layout_hit_order_metrics->fallbacks;
    return LayoutHitOrderView(layout_children_paint_order(box, styles, policy));
}

/* ── Layout engine (stateless; mutable per-layout scratch) ──────── */

struct initial_canvas_dimensions { float width, height; };
// V1a (ABI 0.48): host font metrics of one font (CSS px). Resolved by layout_font_metrics.
struct layout_font_metrics_s { float ascent = 0.f, descent = 0.f, x_height = 0.f; };
struct aether_layout_engine_s {
private:
    friend class aether::layout::SyntheticTextTestIssuer;
    friend class aether::rendering::html_ltr::HtmlLtrSession;
    friend class aether::rendering::html_ltr::B0SourceSession;
    friend class aether::rendering::html_ltr::InteractionNativeDocument;
    std::shared_ptr<aether::rendering::html_ltr::HtmlLtrMeasureBridge> html_ltr_bridge_;
    friend class aether::layout::NativeTextAccess;
    friend class aether::layout::NativeTextTransaction;
    std::shared_ptr<const int> synthetic_session_;
    std::shared_ptr<const aether::layout::SyntheticTextPolicy> synthetic_text_policy_;
    std::shared_ptr<aether::layout::NativeTextTransaction> native_text_transaction_;
    std::shared_ptr<const aether::rendering::text::MeasurementSelection> text_selection_;
public:
    // Internal setter rejects mutation during a layout; ownership is retained.
    bool select_text_measurement(std::shared_ptr<const aether::rendering::text::MeasurementSelection> s) {
        if(layout_in_progress) return false;
        text_selection_=std::move(s); return true;
    }
    const auto& text_selection() const { return text_selection_; }
    const auto& html_ltr_bridge() const { return html_ltr_bridge_; }
    bool initial_canvas_mode = false;
    std::unordered_map<aether_node_s*, initial_canvas_dimensions> initial_canvas_entries;
    bool layout_in_progress = false;
    const StyleLookup* measure_styles = nullptr;
    std::shared_ptr<node_identity_s> measure_document;
    // One-shot owned scratch. No runtime/map pointer survives prepare.
    bool transition_context_prepared = false;
    std::unordered_set<aether_node_s*> prepared_active_nodes;
    aether_text_measurer_contextual_fn contextual_text_measurer = nullptr;
    void* contextual_text_measurer_data = nullptr;
    uint32_t text_measure_options = 0;
    aether_text_measurer_fn text_measurer = nullptr;
    void*                   text_measurer_data = nullptr;
    aether_scroll_offset_fn scroll_offset_fn = nullptr;
    void*                   scroll_offset_data = nullptr;
    float                   root_font_size = 16.f;
    float                   viewport_width = 0.f;
    float                   viewport_height = 0.f;
    uint32_t                scale_quarters = 4;
    // SCROLL-GUTTER (ABI 0.47): default overlay (bars take no layout space).
    bool                    scrollbar_classic = false;
    float                   scrollbar_auto_px = 15.f;
    // V1a (ABI 0.48): host font metrics for vertical-align. The cache lives for one layout call (cleared when it starts), so a changed
    // @font-face registry between layouts never sees stale data.
    aether_font_metrics_fn  font_metrics_fn = nullptr;
    void*                   font_metrics_data = nullptr;
    mutable std::unordered_map<std::string, layout_font_metrics_s> font_metrics_cache;
};

bool aether_overflow_is_scroll_container(int32_t overflow);

// Shared paint/input scope policy. Geometry and dynamic-scroll eligibility use
// the layout snapshot, including propagated viewport overflow.
inline bool layout_box_clips(const aether::style::StyleScalars& style) {
    return style.overflow_x != AETHER_OVERFLOW_VISIBLE || style.overflow_y != AETHER_OVERFLOW_VISIBLE;
}
inline int32_t layout_scroll_overflow_axis(const aether_layout_result_s* layout,
    const aether_layout_box_s* box, bool horizontal) {
    if (layout && layout->root == box)
        return horizontal ? layout->viewport_overflow_x : layout->viewport_overflow_y;
    return horizontal ? box->style.overflow_x : box->style.overflow_y;
}
inline bool layout_box_has_dynamic_scroll(const aether_layout_result_s* layout,
    const aether_layout_box_s* box) {
    return box->element &&
        ((aether_overflow_is_scroll_container(layout_scroll_overflow_axis(layout, box, true)) &&
          box->scroll.scrollable_overflow_x > 0.f) ||
         (aether_overflow_is_scroll_container(layout_scroll_overflow_axis(layout, box, false)) &&
          box->scroll.scrollable_overflow_y > 0.f));
}

/* Complete independent C callback copies; pinned immutable input is never exposed. */
inline aether_text_metrics_t engine_measure_text(
    const aether_layout_engine_s* e, const char* text,
    const BoxStyleSnapshot* style, float max_width, aether_node_s* node = nullptr, bool force_normal_line_height = false)
{
    if (e && e->html_ltr_bridge()) {
        if (e->text_selection() || e->contextual_text_measurer || e->text_measurer)
            throw std::invalid_argument("HTML LTR measurement conflict");
        return e->html_ltr_bridge()->measure(text,*style,max_width,node,false).metrics;
    }
    if (!e || (!e->contextual_text_measurer && !e->text_measurer)) return {0.f, 0.f, 0.f};
    const auto lifetime = e->measure_document;
    const CallbackEpochGuard guard(lifetime);
    std::shared_ptr<node_identity_s> identity;
    if (node && e->measure_styles) {
        if (const auto* record = e->measure_styles->lookup_record(node)) identity = record->node_lifetime();
    }
    const auto valid_node = [&]() { return !identity || (identity->owner == node && identity->alive && identity->attached); };
    if (!valid_node()) throw std::runtime_error("Retired text measurement node");
    aether::style::CallbackStyleCopy copy;
    const auto status = copy.prepare(style->view());
    if (status == AETHER_ERROR_OUT_OF_MEMORY) throw std::bad_alloc();
    if (status != AETHER_OK) throw std::runtime_error("Invalid callback style");
    aether_text_metrics_t metrics{};
    if (e->contextual_text_measurer) {
        const auto measures = e->measure_styles ? e->measure_styles->lookup_measures(node) : std::nullopt;
        float used = aether::style::measure_used_line_height(measures ? &*measures : nullptr, style->scalars());
        if ((e->text_measure_options & AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE) &&
            ((measures && measures->line_height().kind == measure_line_height_kind_e::normal) || force_normal_line_height)) used = -1.f;
        if (!std::isfinite(used)) throw std::overflow_error("Non-finite callback line height");
        const auto callback = e->contextual_text_measurer; void* data = e->contextual_text_measurer_data;
        metrics = callback(text, copy.get(), used, max_width, data);
    } else {
        const auto callback = e->text_measurer; void* data = e->text_measurer_data;
        metrics = callback(text, copy.get(), max_width, data);
    }
    if (!guard.valid() || !valid_node()) throw std::runtime_error("DOM mutated during text measurement");
    if (!std::isfinite(metrics.width) || !std::isfinite(metrics.height) || !std::isfinite(metrics.baseline) || metrics.width < 0.f || metrics.height < 0.f)
        throw std::overflow_error("Invalid text metrics");
    // TYP-01: the engine, not the host measurer, adds letter-spacing (after the callback; the html_ltr bridge branch
    // above returns before this point and rejects non-zero spacing in its own profile checks).
    metrics.width = aether::layout_text::add_letter_spacing(metrics.width, style->scalars().letter_spacing, text);
    return metrics;
}


// V1a (ABI 0.48): font ascent / descent / x-height of `style` for `vertical-align` (middle: parent x-height; text-top / text-bottom:
// parent ascent / descent). Blink: platform/fonts/simple_font_data.cc:147-167 (ascent / descent rounded to whole px, fXHeight raw, and
// `ascent * 0.56` when the face has no x-height), inline_box_state.cc:1419-1426 (middle reads the raw XHeight()). One host call per distinct
// font and layout call. A missing callback, a non-OK status or a non-finite / non-positive value is "unknown": ascent / descent then come
// from the host's `normal` strut of the same style (baseline = A + floor(gap / 2), height = A + D + gap: exact for a face without line gap,
// A is off by floor(gap / 2) and D by ceil(gap / 2) otherwise) and the x-height is 0.56 x ascent.
inline layout_font_metrics_s layout_font_metrics(const aether_layout_engine_s* e, const BoxStyleSnapshot& style, aether_node_s* node = nullptr) {
    std::string key = style.text_family();
    key.push_back('\0');
    const float size = style.font_size;
    key.append(reinterpret_cast<const char*>(&size), sizeof(size));
    key.append(reinterpret_cast<const char*>(&style.font_weight), sizeof(style.font_weight));
    const auto cached = e->font_metrics_cache.find(key);
    if (cached != e->font_metrics_cache.end()) return cached->second;
    layout_font_metrics_s out;
    if (e->font_metrics_fn) {
        const auto lifetime = e->measure_document;
        const CallbackEpochGuard guard(lifetime);
        std::shared_ptr<node_identity_s> identity;
        if (node && e->measure_styles) {
            if (const auto* record = e->measure_styles->lookup_record(node)) identity = record->node_lifetime();
        }
        const auto valid_node = [&]() { return !identity || (identity->owner == node && identity->alive && identity->attached); };
        if (!valid_node()) throw std::runtime_error("Retired font metrics node");
        aether::style::CallbackStyleCopy copy;
        const auto status = copy.prepare(style.view());
        if (status == AETHER_ERROR_OUT_OF_MEMORY) throw std::bad_alloc();
        if (status != AETHER_OK) throw std::runtime_error("Invalid callback style");
        aether_font_metrics_t host{};
        host.size = sizeof(host);
        const auto callback = e->font_metrics_fn; void* data = e->font_metrics_data;
        const auto result = callback(copy.get(), &host, data);
        if (!guard.valid() || !valid_node()) throw std::runtime_error("DOM mutated during font metrics");
        if (result == AETHER_OK) {
            const auto usable = [](float v) { return std::isfinite(v) && v > 0.f; };
            if (usable(host.ascent)) out.ascent = host.ascent;
            if (usable(host.descent)) out.descent = host.descent;
            if (usable(host.x_height)) out.x_height = host.x_height;
        }
    }
    if (!(out.ascent > 0.f) || !(out.descent > 0.f)) {
        const auto strut = engine_measure_text(e, "", &style, 0.f, node, true);
        if (!(out.ascent > 0.f)) out.ascent = strut.baseline;
        if (!(out.descent > 0.f)) out.descent = std::max(0.f, strut.height - strut.baseline);
    }
    if (!(out.x_height > 0.f)) out.x_height = 0.56f * out.ascent;
    e->font_metrics_cache.emplace(std::move(key), out);
    return out;
}

// Intrinsic and final fragments use this same explicit selection. Legacy is
// the default; choosing native is never permission to fall back to callbacks.
inline aether::rendering::text::Measurement engine_measure_text_transport(
    const aether_layout_engine_s* e, const char* text,
    const BoxStyleSnapshot* style, float width, aether_node_s* node=nullptr) {
    if (e && e->html_ltr_bridge()) {
        if (e->text_selection() || e->contextual_text_measurer || e->text_measurer)
            throw std::invalid_argument("HTML LTR measurement conflict");
        return e->html_ltr_bridge()->measure(text,*style,width,node,true);
    }
    const auto selection=e ? e->text_selection() : nullptr;
    if(selection && selection->mode==aether::rendering::text::MeasurementMode::native) {
        if(e->text_measurer || e->contextual_text_measurer)
            throw std::invalid_argument("native and callback measurement conflict");
        // T1.5: this boundary lacks complete shaping context and node grouping.
        // A selected font is not evidence of family/weight/language/features.
        throw std::invalid_argument("native layout shaping context unavailable");
    }
    if(selection && (selection->provider || selection->font))
        throw std::invalid_argument("native resources in legacy selection");
    return {engine_measure_text(e,text,style,width,node), {}};
}

// Baseline alignment consumes retained shaping metrics. Never ask a legacy
// callback to describe a native run: it may select a different font or shape.
// The caller supplies a fragment; CSS line-height remains a separate quantity.
inline aether_text_metrics_t layout_fragment_metrics(
    const aether_layout_engine_s* engine, const aether_layout_box_s& fragment)
{
    const auto& placement = fragment.native_text;
    if (!placement.run)
        return engine_measure_text_transport(engine, fragment.text.c_str(), &fragment.style, 0.f, fragment.element).metrics;
    const auto& run = *placement.run;
    if (!run.font || run.source != fragment.text ||
        !std::isfinite(placement.baseline) || placement.baseline != run.metrics.baseline ||
        !std::isfinite(fragment.style.font_size) ||
        float(run.font->size_26_6) / 64.f != fragment.style.font_size)
        throw std::invalid_argument("incoherent retained fragment metrics");
    return run.metrics;
}
