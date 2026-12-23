#pragma once
#include <aether/aether.h>
#include "../animations/transition_runtime.h"
#include "../layout/layout_types.h"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include <unordered_set>
#include "border_groups.h"
#include "native_paint_list.h"

namespace aether::layout { class StyleOperationPin; }

/* TEXT-EDIT P1 (ABI 0.50): the host snapshot of the focused text control (aether_text_edit_view_t), copied. */
struct text_edit_paint_view_s {
    const aether_node_s* element = nullptr;
    std::u16string value;
    int32_t anchor = 0;
    int32_t focus = 0;
    float scroll_x = 0.f;
    uint32_t flags = 0;
    aether_font_metrics_fn font_metrics = nullptr;
    void* font_metrics_user_data = nullptr;
};

/* The nearest gradient clipped to the text (background-clip: text) that covers a
   box: whose it is, its style and its background positioning area. */
struct text_clip_s {
    const aether_node_s* element = nullptr;
    std::optional<aether::style::ComputedStyleReadView> style;
    aether_rectf area{};
};

/* One per-element paint context flowing through the builder. The struct is the
   single source of truth for "what opacity does this box paint at", including
   live transition overrides and the accumulated ancestor opacity. */
struct paint_context_s {
    float effective_opacity = 1.0f;   /* own opacity x inherited (for THIS box's paint) */
    float inherited_opacity = 1.0f;   /* accumulated ancestor opacity (for children) */
    bool has_transform_override = false;
    aether_transform_matrix transform_override{};  /* resolved override or matrix */
    bool has_transform = false;                    /* whether a transform bracket must be pushed */
    const aether_layout_box_s* element_box = nullptr; /* the element box being painted (the parent, for a text fragment) */
    text_clip_s text_clip;                         /* the text gradient that its text shows (background-clip: text) */
};

struct aether_display_list_builder_s {
    aether_display_list_s* native_gradient_output = nullptr;
    std::vector<aether::rendering::OpacityEvent>* opacity_events = nullptr;
    std::vector<aether::rendering::NativeTextEntry>* native_text_runs = nullptr;
    std::vector<aether::rendering::NativeControlEntry>* native_control_runs = nullptr;
    aether::rendering::NativeInteractionFocus* native_interaction = nullptr;
    std::size_t native_scroll_depth = 0;
    std::vector<std::uint64_t> opacity_parents;
    std::uint64_t opacity_serial = 0;
    /* ABI 0.52 (aether_display_list_builder_set_opacity_groups): the public list
       carries BEGIN/END_OPACITY_GROUP brackets instead of folding opacity into
       each command, with the same semantics as the native groups. */
    bool public_opacity_groups = false;
    std::vector<aether_border_group_range>* border_groups = nullptr;
    text_edit_paint_view_s text_edit;
    aether_text_measurer_contextual_fn contextual_text_measurer = nullptr;
    void* contextual_text_measurer_data = nullptr;
    aether_text_measurer_fn text_measurer = nullptr;
    void*                   text_measurer_data = nullptr;
    aether_image_dimensions_fn image_dimensions = nullptr;
    void*                   image_dimensions_data = nullptr;
    aether_sizef            viewport{};
    float                   root_font_size = 16.f;
    uint32_t                scale_quarters = 4;
    const aether::layout::StyleOperationPin* style_pin = nullptr;
    // When body supplies the CSS canvas background, its ordinary box must not
    // paint that same background a second time.
    const aether_node_s*    canvas_background_source = nullptr;
    // Live transition overrides. Null disables transitions entirely; the
    // builder does not own this handle.
    aether_transition_runtime_t transition_runtime = nullptr;
    // Borrowed layout result used to resolve the viewport-propagated overflow
    // of the root box (CSS Overflow 3.3). Never owned by the builder.
    const aether_layout_result_s* layout = nullptr;
};

struct aether_display_list_s {
    std::vector<aether_paint_command_t> commands;
    // Identity follows the command-owned allocation, not a shifting vector index.
    std::unordered_set<const aether_gradient_stop*> native_srgb_gradients;
    bool native_gradient_unproven = false;
    std::size_t native_gradient_stop_count = 0;
    std::vector<aether_border_group_range> border_groups;

    ~aether_display_list_s() {
        for (auto& cmd : commands) {
            aether_paint_command_free(&cmd);
        }
    }
};
