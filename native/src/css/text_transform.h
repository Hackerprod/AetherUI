#pragma once

#include <aether/aether.h>
#include <string>
#include <vector>

#include "text_offset_map.h"

/* Canonical text-transform representation used by intrinsic measurement, layout,
   controls, and display-list emission.

   TT: `text-transform` is applied on UTF-8 code points with the full Unicode 15.1 case mapping
   (css/unicode_case.h): uppercase and lowercase use the full SpecialCasing mappings (sharp s => SS,
   ligatures, U+0130, Georgian Mtavruli) and lowercase applies Final_Sigma; `capitalize` titlecases the
   first code point of every word. Locale (`lang`) dependent casing and full-width / full-size-kana are
   out of scope. Invalid UTF-8 bytes are copied through unchanged. */
std::string aether_apply_text_transform(const std::string& value, int32_t text_transform);

// Seed only the existing whitespace-delimited capitalization algorithm.
std::string aether_apply_text_transform(const std::string& value, int32_t text_transform, bool starts_word);

struct aether_text_transform_result {
    std::string text;
    // Blink TextOffsetMap breakpoints for the code points whose UTF-8 length or code point count changed
    // (see text_offset_map.h); empty for ASCII-only and equal-length transforms.
    std::vector<aether::text_offset_map::entry> edits;
};

aether_text_transform_result aether_apply_text_transform_mapped(
    const std::string& value, int32_t text_transform, bool starts_word);
