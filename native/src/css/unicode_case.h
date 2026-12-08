#pragma once

// Full Unicode 15.1 case mapping lookups (TT). Header-only: the generated tables are included below.
// Data: unicode_case_tables.inc, produced by native/scripts/gen_unicode_case_tables.py (see its header for provenance
// and the Unicode license). Blink uses ICU for the same mappings (third_party/blink/renderer/platform/wtf/text/
// case_map.cc:101-205 CaseConvert); we carry our own table instead of linking ICU.
//
// Semantics (identical to ICU root locale / CPython str.upper/lower/title for one code point):
//   to_upper: simple mapping + unconditional SpecialCasing (U+00DF => SS, U+FB03 => FFI, U+0149 => U+02BC N ...).
//   to_lower: simple mapping + the single unconditional special U+0130 => i U+0307. The context-dependent
//             Final_Sigma rule is NOT here (it needs neighbours): see is_cased / is_case_ignorable and text_transform.cpp.
//   to_title: titlecase (used by `capitalize` at a word start): DZ digraph forms, U+00DF => Ss, U+FB01 => Fi.
// Every function returns the number of output code points (1..3) and writes them to `out`.

#include <cstddef>
#include <cstdint>

namespace aether::unicode_case {

struct range_row {
    uint32_t first;
    uint32_t last;
    uint8_t stride;  // a code point maps iff first <= cp <= last and (cp - first) % stride == 0
    int32_t delta;
};

struct multi_row {
    uint32_t cp;
    uint8_t n;
    uint32_t out[3];
};

struct span_row {
    uint32_t first;
    uint32_t last;
};

#include "unicode_case_tables.inc"

namespace detail {

template <typename Row, size_t N>
constexpr const Row* find_floor(const Row (&rows)[N], uint32_t cp) noexcept {
    // Last row with row.first <= cp (rows sorted by first).
    size_t lo = 0, hi = N;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (rows[mid].first <= cp) lo = mid + 1; else hi = mid;
    }
    return lo == 0 ? nullptr : &rows[lo - 1];
}

template <size_t N>
constexpr const multi_row* find_multi(const multi_row (&rows)[N], uint32_t cp) noexcept {
    size_t lo = 0, hi = N;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (rows[mid].cp < cp) lo = mid + 1; else hi = mid;
    }
    return lo < N && rows[lo].cp == cp ? &rows[lo] : nullptr;
}

template <size_t N>
constexpr uint32_t map_single(const range_row (&rows)[N], uint32_t cp) noexcept {
    const range_row* row = find_floor(rows, cp);
    if (row == nullptr || cp > row->last || (cp - row->first) % row->stride != 0) return cp;
    return static_cast<uint32_t>(static_cast<int64_t>(cp) + row->delta);
}

inline size_t emit_multi(const multi_row* row, uint32_t out[3]) noexcept {
    for (size_t i = 0; i < row->n; ++i) out[i] = row->out[i];
    return row->n;
}

template <size_t N>
constexpr bool in_spans(const span_row (&rows)[N], uint32_t cp) noexcept {
    const span_row* row = find_floor(rows, cp);
    return row != nullptr && cp <= row->last;
}

} // namespace detail

inline size_t to_upper(uint32_t cp, uint32_t out[3]) noexcept {
    if (cp < 0x80) {
        out[0] = cp >= 'a' && cp <= 'z' ? cp - ('a' - 'A') : cp;
        return 1;
    }
    if (const multi_row* row = detail::find_multi(upper_special, cp)) return detail::emit_multi(row, out);
    out[0] = detail::map_single(upper_ranges, cp);
    return 1;
}

inline size_t to_lower(uint32_t cp, uint32_t out[3]) noexcept {
    if (cp < 0x80) {
        out[0] = cp >= 'A' && cp <= 'Z' ? cp + ('a' - 'A') : cp;
        return 1;
    }
    if (const multi_row* row = detail::find_multi(lower_special, cp)) return detail::emit_multi(row, out);
    out[0] = detail::map_single(lower_ranges, cp);
    return 1;
}

inline size_t to_title(uint32_t cp, uint32_t out[3]) noexcept {
    if (cp < 0x80) return to_upper(cp, out);
    if (const multi_row* row = detail::find_multi(title_override, cp)) return detail::emit_multi(row, out);
    return to_upper(cp, out);
}

// Unicode Cased and Case_Ignorable (DerivedCoreProperties), for the Final_Sigma context (Unicode 3.13).
inline bool is_cased(uint32_t cp) noexcept { return detail::in_spans(cased_ranges, cp); }
inline bool is_case_ignorable(uint32_t cp) noexcept { return detail::in_spans(ignorable_ranges, cp); }

// FNV-1a (64, over 32-bit words) of upper/lower/title/cased/ignorable of every non-surrogate code point; the
// generator embeds the Python-computed value (`table_checksum`), the unit test recomputes it through the lookups.
inline unsigned long long compute_checksum() noexcept {
    constexpr unsigned long long prime = 0x100000001B3ULL;
    unsigned long long h = 0xCBF29CE484222325ULL;
    const auto mix = [&h](uint32_t value) { h = (h ^ value) * prime; };
    for (uint32_t cp = 0; cp < 0x110000; ++cp) {
        if (cp >= 0xD800 && cp <= 0xDFFF) continue;
        uint32_t out[3];
        size_t n = to_upper(cp, out);
        for (size_t i = 0; i < n; ++i) mix(out[i]);
        mix(0xFFFFFFFFu);
        n = to_lower(cp, out);
        for (size_t i = 0; i < n; ++i) mix(out[i]);
        mix(0xFFFFFFFFu);
        n = to_title(cp, out);
        for (size_t i = 0; i < n; ++i) mix(out[i]);
        mix(0xFFFFFFFFu);
        mix((is_cased(cp) ? 1u : 0u) | (is_case_ignorable(cp) ? 2u : 0u));
    }
    return h;
}

} // namespace aether::unicode_case
