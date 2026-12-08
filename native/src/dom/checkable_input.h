#pragma once
// UA-CB: attribute based checkbox / radio detection shared by the style runtime (post-cascade theme adjustment) and the
// layout (form_controls.cpp). ASCII case-insensitive, no trimming, like Blink InputType::Create (type="checkbox " is a text input).
#include "dom_types.h"
#include "../primitives/ascii_text.h"

enum aether_checkable_kind_e { AETHER_CHECKABLE_NONE = 0, AETHER_CHECKABLE_CHECKBOX = 1, AETHER_CHECKABLE_RADIO = 2 };

inline aether_checkable_kind_e aether_checkable_kind_of(const aether_node_s* element) {
    if (!element || element->tag_name != "input") return AETHER_CHECKABLE_NONE;
    const auto type = element->attributes.find("type");
    if (type == element->attributes.end()) return AETHER_CHECKABLE_NONE;
    if (aether::ascii_iequals(type->second, "checkbox")) return AETHER_CHECKABLE_CHECKBOX;
    if (aether::ascii_iequals(type->second, "radio")) return AETHER_CHECKABLE_RADIO;
    return AETHER_CHECKABLE_NONE;
}
