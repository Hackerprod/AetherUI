#pragma once
// P0-06b: Chrome-parity soft-wrap opportunities INSIDE a space-free word (hyphens, `?`, CJK, em dash, ...).
//
// Pure helper: no engine types, no host calls, no allocation on the ASCII path. Chrome (Blink LazyLineBreakIterator)
// decides with a hand made pair table when both neighbours are ASCII and with ICU's UAX #14 rules otherwise; both
// are mirrored here. The class property comes from ONE function, `line_break_class`, backed by a sorted
// {first,last,class} table (phase 1: a hand written subset, everything else AL; a generated Unicode table can
// replace the data without touching the algorithm or the engine).
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace aether::line_break {

// UAX #14 classes the engine distinguishes. AL is the default for every code point that is not in the table.
enum class line_class : uint8_t {
    AL, B2, BA, BB, CB, CL, CM, CP, EX, GL, H2, H3, HL, HY, ID, IN, IS, JL, JT, JV, NS, NU, OP, PO, PR, QU, RI, SY, WJ, ZW, ZWJ,
    EB, EM
};

// Class of a code point (table lookup; a miss, a surrogate or an out of range value is AL; never throws).
line_class line_break_class(char32_t cp) noexcept;
// Wide East Asian OP/CP characters (LB30 exception): the table knows it for OP and CP only.
bool line_break_wide_paren(char32_t cp) noexcept;

// Self check of the class table: sorted, non-overlapping, no empty range (used by the unit test).
bool line_break_table_valid() noexcept;

struct options {
    bool keep_all = false;   // word-break:keep-all: CJK ideographs, kana and Hangul behave like letters
};

// Byte offsets o (0 < o < word.size(), always at a code point boundary) before which a soft wrap is allowed.
// `word` contains no ASCII white space. Replaces `out`. Malformed UTF-8: every bad byte is an AL character, so there
// is never an opportunity inside a malformed sequence. Never throws (allocation failure == no opportunity).
void opportunities(std::string_view word, options opt, std::vector<uint32_t>& out) noexcept;
// True when opportunities() would return something. O(n); pure ASCII input allocates nothing.
bool has_opportunity(std::string_view word, options opt) noexcept;

} // namespace aether::line_break
