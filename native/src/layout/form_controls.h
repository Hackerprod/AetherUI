#pragma once
#include "../css/style_read_view.h"

#include "../css/css_types.h"
#include "../dom/dom_types.h"
#include "../dom/checkable_input.h"

#include <algorithm>
#include <cstddef>
#include <new>
#include <string>

// Private presentation contract: one UTF-8 U+2022 (three bytes) per valid
// Unicode scalar, or per byte when recovering from malformed UTF-8.
inline std::size_t aether_password_mask_byte_count(std::size_t units, std::size_t max_bytes) {
    if (units > max_bytes / 3) throw std::bad_alloc();
    return units * 3;
}

enum aether_form_control_content_model_e {
    AETHER_FORM_CONTROL_ORDINARY_CONTENT,
    AETHER_FORM_CONTROL_OPAQUE_SINGLE_LINE,
    AETHER_FORM_CONTROL_FLOW_CONTENT,
    // Textarea needs value, rows/cols, preserved line breaks, and scrolling.
    // Do not accidentally apply input or button semantics to it.
    AETHER_FORM_CONTROL_MULTILINE_EDITABLE,
};

aether_form_control_content_model_e aether_form_control_content_model(const aether_node_s* element);
bool aether_form_control_is_opaque_single_line(const aether_node_s* element);
// UA-CB: checkbox / radio inputs. Attribute based, ASCII case-insensitive, no trimming (Blink InputType::Create).
aether_checkable_kind_e aether_form_control_checkable_kind(const aether_node_s* element);
bool aether_form_control_checkable_checked(const aether_node_s* element);   // `checked` attribute present
bool aether_form_control_checkable_disabled(const aether_node_s* element);  // `disabled` attribute present (fieldset inheritance: out of scope)
// Default intrinsic content size of the native theme part: 13 css px (ui/native_theme/native_theme_base.cc:46 kCheckboxSize,
// layout_box.cc:322-329 ThemePartIntrinsicSize x zoom) times the device scale of the document (style environment dpi_scale; the engine's scale_quarters for the b0 profile); 0 for appearance:none.
float aether_control_checkable_intrinsic_size(bool native_appearance, float device_scale);

std::string aether_opaque_control_display_text(
    const aether_node_s* element,
    const aether_computed_style_t& style);
std::string aether_opaque_control_display_text(
    const aether_node_s* element,
    const aether::style::StyleScalars& style);

/* All form-control sizing/displacement rules live here; layout_engine only consults them. */
float aether_control_min_content_height(float font_size, float line_height);
float aether_control_opaque_content_height(
    float measured_height,
    float font_size,
    float line_height,
    bool has_explicit_height,
    float explicit_height,
    int32_t box_sizing,
    float padding_v,
    float border_v);
float aether_control_flow_centering_offset(float final_border_height, float decorated_content_extent);
float aether_control_opaque_content_height_used(
    float measured_height,
    float font_size,
    float used_line_height,
    bool has_explicit_height,
    float explicit_height,
    int32_t box_sizing,
    float padding_v,
    float border_v);
