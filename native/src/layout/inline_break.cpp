#include "inline_break.h"

#include <iterator>

namespace aether::text_break {
namespace {

enum class grapheme_class : uint8_t {
    Other, CR, LF, Control, Extend, ZWJ, Regional_Indicator, Prepend, SpacingMark, L, V, T, LV, LVT, ExtPict
};
struct range_row { uint32_t first, last; grapheme_class cls; };
constexpr range_row grapheme_rows[] = {
#include "grapheme_tables.inc"
};

grapheme_class classify(uint32_t cp) noexcept {
    if (cp >= 0xAC00 && cp <= 0xD7A3) return (cp - 0xAC00) % 28 == 0 ? grapheme_class::LV : grapheme_class::LVT;
    size_t lo = 0, hi = std::size(grapheme_rows);
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const auto& row = grapheme_rows[mid];
        if (cp < row.first) hi = mid;
        else if (cp > row.last) lo = mid + 1;
        else return row.cls;
    }
    return grapheme_class::Other;
}

// Strict UTF-8 (Unicode Table 3-7). Returns the length of the scalar at `i`, or the length of the maximal
// malformed subsequence starting there (>= 1) with `valid == false`.
size_t decode(std::string_view s, size_t i, uint32_t& cp, bool& valid) noexcept {
    const auto byte = [&](size_t at) { return static_cast<unsigned char>(s[at]); };
    const unsigned char b0 = byte(i);
    valid = true;
    if (b0 < 0x80) { cp = b0; return 1; }
    size_t need = 0;
    unsigned char lo2 = 0x80, hi2 = 0xBF;
    if (b0 >= 0xC2 && b0 <= 0xDF) { need = 1; cp = b0 & 0x1F; }
    else if (b0 >= 0xE0 && b0 <= 0xEF) {
        need = 2; cp = b0 & 0x0F;
        if (b0 == 0xE0) lo2 = 0xA0;
        if (b0 == 0xED) hi2 = 0x9F;
    } else if (b0 >= 0xF0 && b0 <= 0xF4) {
        need = 3; cp = b0 & 0x07;
        if (b0 == 0xF0) lo2 = 0x90;
        if (b0 == 0xF4) hi2 = 0x8F;
    } else { valid = false; cp = 0xFFFD; return 1; }
    size_t used = 1;
    for (size_t k = 0; k < need; ++k) {
        if (i + used >= s.size()) { valid = false; cp = 0xFFFD; return used; }
        const unsigned char b = byte(i + used);
        const unsigned char lo = k == 0 ? lo2 : 0x80, hi = k == 0 ? hi2 : 0xBF;
        if (b < lo || b > hi) { valid = false; cp = 0xFFFD; return used; }
        cp = (cp << 6) | (b & 0x3F);
        ++used;
    }
    return used;
}

} // namespace

void cluster_ends(std::string_view text, std::vector<uint32_t>& ends) {
    ends.clear();
    size_t i = 0;
    grapheme_class previous = grapheme_class::Other;
    bool have_previous = false;
    unsigned ri_run = 0;     // consecutive Regional_Indicators ending at the previous scalar
    int pict_state = 0;      // 1: ExtPict Extend*, 2: ExtPict Extend* ZWJ
    while (i < text.size()) {
        uint32_t cp = 0;
        bool valid = true;
        const size_t length = decode(text, i, cp, valid);
        // a malformed subsequence behaves like a Control: it breaks on both sides and is one cluster
        const grapheme_class current = valid ? classify(cp) : grapheme_class::Control;
        if (have_previous) {
            using C = grapheme_class;
            bool join;
            if (previous == C::CR && current == C::LF) join = true;                                             // GB3
            else if (previous == C::Control || previous == C::CR || previous == C::LF) join = false;           // GB4
            else if (current == C::Control || current == C::CR || current == C::LF) join = false;              // GB5
            else if (previous == C::L && (current == C::L || current == C::V || current == C::LV || current == C::LVT)) join = true; // GB6
            else if ((previous == C::LV || previous == C::V) && (current == C::V || current == C::T)) join = true;  // GB7
            else if ((previous == C::LVT || previous == C::T) && current == C::T) join = true;                 // GB8
            else if (current == C::Extend || current == C::ZWJ) join = true;                                    // GB9
            else if (current == C::SpacingMark) join = true;                                                    // GB9a
            else if (previous == C::Prepend) join = true;                                                       // GB9b
            else if (pict_state == 2 && current == C::ExtPict) join = true;                                     // GB11
            else if (previous == C::Regional_Indicator && current == C::Regional_Indicator && (ri_run % 2) == 1) join = true; // GB12/13
            else join = false;                                                                                   // GB999
            if (!join) ends.push_back(static_cast<uint32_t>(i));
        }
        if (current == grapheme_class::ExtPict) pict_state = 1;
        else if (current == grapheme_class::Extend && pict_state == 1) pict_state = 1;
        else if (current == grapheme_class::ZWJ && pict_state == 1) pict_state = 2;
        else pict_state = 0;
        ri_run = current == grapheme_class::Regional_Indicator ? (previous == grapheme_class::Regional_Indicator && have_previous ? ri_run + 1 : 1) : 0;
        previous = current;
        have_previous = true;
        i += length;
    }
    if (!text.empty()) ends.push_back(static_cast<uint32_t>(text.size()));
}

} // namespace aether::text_break
