#pragma once
// TYP-01: CSS letter-spacing in the text measurement funnel.
//
// The engine owns the spacing in MEASUREMENT: every width that comes back from a host measurer is increased by
// `letter_spacing x grapheme clusters(text)` (the trailing cluster included, spaces included; Chrome adds the
// spacing after every cluster). Hosts only apply it when PAINTING and must never add it to their measurements.
#include <cmath>
#include <cstddef>
#include <string_view>
#include <vector>
#include "inline_break.h"

namespace aether::layout_text {

// Number of extended grapheme clusters (UAX #29) of NUL-terminated UTF-8; ASCII text without controls is
// counted without any decoding.
inline size_t spacing_cluster_count(std::string_view text) {
    bool simple = true;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || byte > 0x7E) { simple = false; break; }
    }
    if (simple) return text.size();
    std::vector<uint32_t> ends;
    text_break::cluster_ends(text, ends);
    return ends.size();
}

// `width` plus the letter-spacing of `text`, clamped at 0 (a box never has a negative width). Bit-identical and
// without scanning the text when the spacing is 0 (or not finite) and for the empty strut text.
inline float add_letter_spacing(float width, float letter_spacing, const char* text) {
    if (letter_spacing == 0.f || !std::isfinite(letter_spacing) || !text || !*text) return width;
    const double total = double(width) + double(letter_spacing) * double(spacing_cluster_count(text));
    return total > 0. ? static_cast<float>(total) : 0.f;
}

}  // namespace aether::layout_text
