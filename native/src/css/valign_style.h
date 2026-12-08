#pragma once
#include <cstdint>

// V1a: the computed `vertical-align` of one element (measure sidecar, NOT inherited, no ABI exposure).
// Blink: ComputedStyle::VerticalAlign() / VerticalAlignLength() (core/style/computed_style_extra_fields.json5
// "vertical_align", non-inherited; keywords kBaseline kSub kSuper kTextTop kTextBottom kMiddle kTop kBottom
// plus a <length-percentage>, EVerticalAlign::kLength). The parse lives in builtin_properties.cpp.
enum valign_kind_e : int32_t {
    VALIGN_BASELINE = 0,    // initial
    VALIGN_SUB,
    VALIGN_SUPER,
    VALIGN_TEXT_TOP,
    VALIGN_TEXT_BOTTOM,
    VALIGN_MIDDLE,
    VALIGN_TOP,             // parsed and stored; V1b implements it (treated as baseline until then)
    VALIGN_BOTTOM,          // idem
    VALIGN_LENGTH,          // value = signed CSS px (em/rem/vw/... already resolved at apply time, dpi applied)
    VALIGN_PERCENT,         // value = the signed percentage as written (50% -> 50): Blink ValueForLength computes maximum * percent / 100 on floats
};
struct valign_style_s {
    int32_t kind = VALIGN_BASELINE;
    float value = 0.f;
    friend bool operator==(const valign_style_s& a, const valign_style_s& b) noexcept {
        return a.kind == b.kind && a.value == b.value;
    }
    friend bool operator!=(const valign_style_s& a, const valign_style_s& b) noexcept { return !(a == b); }
    bool initial() const noexcept { return kind == VALIGN_BASELINE && value == 0.f; }
    // "Active" = the value moves an inline box in V1a (top/bottom are inert until V1b; a zero length/percentage is baseline).
    bool active() const noexcept {
        switch (kind) {
        case VALIGN_SUB: case VALIGN_SUPER: case VALIGN_TEXT_TOP: case VALIGN_TEXT_BOTTOM: case VALIGN_MIDDLE: return true;
        case VALIGN_LENGTH: case VALIGN_PERCENT: return value != 0.f;
        default: return false;
        }
    }
};
