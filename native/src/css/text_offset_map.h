#pragma once

// UTF-8 byte offset map between a source text and its case-transformed text (TT).
//
// Modelled on Blink's TextOffsetMap (third_party/blink/renderer/platform/wtf/text/text_offset_map.h:25-70,
// text_offset_map.cc:107-136 Append(icu::Edits), :147-179 MapOffset/InverseMapOffset): a list of breakpoints
// {source, target}, one at the END of every edit; the text between breakpoints is an identity copy (same length), so
// unchanged text and ASCII text need no entry at all. Blink's InlineItemsBuilder turns the same list into kVariable
// mapping units (inline_items_builder.cc:735-790, offset_mapping.h:25-60).
//
// EDIT PREDICATE (defined once, aether::text_offset_map::is_edit): a source code point is an edit iff its transformed
// output has a different code point count OR a different UTF-8 byte length (U+00DF -> SS, U+0131 -> I, U+0149,
// U+FB03 -> FFI, U+0130 -> i + U+0307). An equal-length one-to-one replacement (e -> E acute, a -> A) is not an edit.
//
// STATUS: offset maps are satisfied at API level only. The engine has no DOM-offset consumer today (no text caret,
// selection or DOM-offset hit test; the only caret is drawn at the end of the already transformed text), so the map is
// produced by aether_apply_text_transform_mapped, stored on inline_item_s::transform_edits and unit-tested, with no
// reader in layout. line breaking, fit_prefix, ellipsis and letter-spacing work on the transformed text and need none.

#include <algorithm>
#include <cstddef>
#include <vector>

namespace aether::text_offset_map {

struct entry {
    size_t source;  // UTF-8 byte offset in the source text, end of an edit
    size_t target;  // UTF-8 byte offset in the transformed text, end of the same edit
    bool operator==(const entry& other) const { return source == other.source && target == other.target; }
};

constexpr bool is_edit(size_t source_code_points, size_t source_bytes, size_t target_code_points, size_t target_bytes) noexcept {
    return source_code_points != target_code_points || source_bytes != target_bytes;
}

// Blink TextOffsetMap::MapOffset (text_offset_map.cc:147-162): source offset -> transformed offset.
template <typename Entries>
size_t map_source_to_transformed(const Entries& entries, size_t offset) noexcept {
    const entry* last = nullptr;
    for (const entry& e : entries) {
        if (e.source > offset) {
            const size_t mapped = last ? offset + last->target - last->source : offset;
            return std::min(mapped, e.target);
        }
        last = &e;
    }
    return last ? offset + last->target - last->source : offset;
}

// Blink TextOffsetMap::InverseMapOffset (text_offset_map.cc:164-179): transformed offset -> source offset.
template <typename Entries>
size_t map_transformed_to_source(const Entries& entries, size_t offset) noexcept {
    const entry* last = nullptr;
    for (const entry& e : entries) {
        if (e.target > offset) {
            const size_t mapped = last ? offset + last->source - last->target : offset;
            return std::min(mapped, e.source);
        }
        last = &e;
    }
    return last ? offset + last->source - last->target : offset;
}

} // namespace aether::text_offset_map
