#pragma once
// P0-04b: typed marker carried by the flat style length of a percentage-bearing math property (width,
// margin-left, left ... min()/max()/clamp()/calc() with a percentage). The math tree itself lives in the frozen
// measures sidecar under the CSS property name; the marker only tells layout WHICH tree belongs to the field.
//
// Encoding (private, never part of the C ABI): unit LINEAR, value NaN, linear_percent 1, linear_em = slot id,
// every other component 0. value NaN keeps any context-losing route loud (non-finite result) and lets
// neutralise_private_placeholders map the field back to its CSS initial value for hosts; linear_percent != 0
// makes every existing "depends on a percentage" check true without touching it.
#include "css_length_internal.h"
#include <cmath>
#include <cstdint>

namespace aether::css {

enum class math_slot : uint8_t {
    none = 0, width, height, min_width, min_height, max_width, max_height,
    margin_top, margin_right, margin_bottom, margin_left, top, right, bottom, left, count
};

inline const char* math_slot_name(math_slot slot) {
    static const char* const names[] = {"", "width", "height", "min-width", "min-height", "max-width", "max-height",
        "margin-top", "margin-right", "margin-bottom", "margin-left", "top", "right", "bottom", "left"};
    const auto index = static_cast<size_t>(slot);
    return index < sizeof(names) / sizeof(names[0]) ? names[index] : "";
}

inline math_slot math_slot_from_name(const char* name) {
    if (!name) return math_slot::none;
    for (uint8_t i = 1; i < static_cast<uint8_t>(math_slot::count); ++i) {
        const char* candidate = math_slot_name(static_cast<math_slot>(i));
        const char* a = name; const char* b = candidate;
        while (*a && *a == *b) { ++a; ++b; }
        if (!*a && !*b) return static_cast<math_slot>(i);
    }
    return math_slot::none;
}

inline aether_css_length math_marker(math_slot slot) {
    aether_css_length length{};
    length.unit = AETHER_CSS_UNIT_LINEAR;
    length.value = std::nanf("");
    length.linear_percent = 1.f;
    length.linear_em = static_cast<float>(static_cast<uint8_t>(slot));
    length.linear_rem = 0.f; length.linear_vw = 0.f; length.linear_vh = 0.f;
    return length;
}

inline math_slot math_marker_slot(const aether_css_length& length) {
    if (length.unit != AETHER_CSS_UNIT_LINEAR || !std::isnan(length.value) || length.linear_percent != 1.f ||
        length.linear_rem != 0.f || length.linear_vw != 0.f || length.linear_vh != 0.f) return math_slot::none;
    const float id = length.linear_em;
    if (!(id >= 1.f) || id >= static_cast<float>(static_cast<uint8_t>(math_slot::count)) || id != std::floor(id))
        return math_slot::none;
    return static_cast<math_slot>(static_cast<uint8_t>(id));
}

} // namespace aether::css
