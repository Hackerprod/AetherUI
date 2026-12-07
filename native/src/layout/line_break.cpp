#include "line_break.h"

#include <algorithm>
#include <new>

namespace aether::line_break {
namespace {

using K = line_class;

struct range_s { char32_t first, last; K cls; uint8_t wide; };

// Phase 1 data: the subset of Unicode 15.1 LineBreak.txt (UAX #14) that the engine needs now, sorted and
// non-overlapping; every code point that is not listed is AL. Resolution as Chrome measures it: CJ -> ID, SA/AI/SG/XX
// -> AL, BK/NL -> BA, U+00AD stays AL. `wide` marks OP/CP code points whose East Asian Width is F/W/H (LB30).
// Hangul syllables (U+AC00..U+D7A3) are computed arithmetically (H2/H3) and are not in the table.
constexpr range_s kRanges[] = {
    {0xA0, 0xA0, K::GL, 0},
    {0x300, 0x36F, K::CM, 0},
    {0x1100, 0x115F, K::JL, 0},
    {0x1160, 0x11A7, K::JV, 0},
    {0x11A8, 0x11FF, K::JT, 0},
    {0x2000, 0x2006, K::BA, 0},
    {0x2007, 0x2007, K::GL, 0},
    {0x2008, 0x200A, K::BA, 0},
    {0x200B, 0x200B, K::ZW, 0},
    {0x200C, 0x200C, K::CM, 0},
    {0x200D, 0x200D, K::ZWJ, 0},
    {0x200E, 0x200F, K::CM, 0},
    {0x2010, 0x2010, K::BA, 0},
    {0x2011, 0x2011, K::GL, 0},
    {0x2012, 0x2013, K::BA, 0},
    {0x2014, 0x2014, K::B2, 0},
    {0x2018, 0x2019, K::QU, 0},
    {0x201A, 0x201A, K::OP, 0},
    {0x201B, 0x201D, K::QU, 0},
    {0x201E, 0x201E, K::OP, 0},
    {0x201F, 0x201F, K::QU, 0},
    {0x2024, 0x2026, K::IN, 0},
    {0x202F, 0x202F, K::GL, 0},
    {0x2030, 0x2037, K::PO, 0},
    {0x2039, 0x203A, K::QU, 0},
    {0x203C, 0x203D, K::NS, 0},
    {0x2044, 0x2044, K::IS, 0},
    {0x2045, 0x2045, K::OP, 0},
    {0x2046, 0x2046, K::CL, 0},
    {0x2047, 0x2049, K::NS, 0},
    {0x2060, 0x2060, K::WJ, 0},
    {0x2E80, 0x2FDF, K::ID, 0},
    {0x2FF0, 0x2FFF, K::ID, 0},
    {0x3000, 0x3000, K::BA, 0},
    {0x3001, 0x3002, K::CL, 0},
    {0x3003, 0x3004, K::ID, 0},
    {0x3005, 0x3005, K::NS, 0},
    {0x3006, 0x3007, K::ID, 0},
    {0x3008, 0x3008, K::OP, 1},
    {0x3009, 0x3009, K::CL, 0},
    {0x300A, 0x300A, K::OP, 1},
    {0x300B, 0x300B, K::CL, 0},
    {0x300C, 0x300C, K::OP, 1},
    {0x300D, 0x300D, K::CL, 0},
    {0x300E, 0x300E, K::OP, 1},
    {0x300F, 0x300F, K::CL, 0},
    {0x3010, 0x3010, K::OP, 1},
    {0x3011, 0x3011, K::CL, 0},
    {0x3012, 0x3013, K::ID, 0},
    {0x3014, 0x3014, K::OP, 1},
    {0x3015, 0x3015, K::CL, 0},
    {0x3016, 0x3016, K::OP, 1},
    {0x3017, 0x3017, K::CL, 0},
    {0x3018, 0x3018, K::OP, 1},
    {0x3019, 0x3019, K::CL, 0},
    {0x301A, 0x301A, K::OP, 1},
    {0x301B, 0x301B, K::CL, 0},
    {0x301C, 0x301C, K::NS, 0},
    {0x301D, 0x301D, K::OP, 1},
    {0x301E, 0x301F, K::CL, 0},
    {0x3020, 0x3029, K::ID, 0},
    {0x302A, 0x302F, K::CM, 0},
    {0x3030, 0x3034, K::ID, 0},
    {0x3035, 0x3035, K::CM, 0},
    {0x3036, 0x303A, K::ID, 0},
    {0x303B, 0x303C, K::NS, 0},
    {0x303D, 0x303F, K::ID, 0},
    {0x3041, 0x3096, K::ID, 0},
    {0x3099, 0x309A, K::CM, 0},
    {0x309B, 0x309E, K::NS, 0},
    {0x309F, 0x309F, K::ID, 0},
    {0x30A0, 0x30A0, K::NS, 0},
    {0x30A1, 0x30FA, K::ID, 0},
    {0x30FB, 0x30FB, K::NS, 0},
    {0x30FC, 0x30FC, K::ID, 0},
    {0x30FD, 0x30FE, K::NS, 0},
    {0x30FF, 0x30FF, K::ID, 0},
    {0x3105, 0x312F, K::ID, 0},
    {0x3131, 0x318E, K::ID, 0},
    {0x3190, 0x31E3, K::ID, 0},
    {0x31EF, 0x321E, K::ID, 0},
    {0x3220, 0x3247, K::ID, 0},
    {0x3250, 0x4DBF, K::ID, 0},
    {0x4E00, 0xA014, K::ID, 0},
    {0xA015, 0xA015, K::NS, 0},
    {0xA016, 0xA48C, K::ID, 0},
    {0xA490, 0xA4C6, K::ID, 0},
    {0xF900, 0xFAFF, K::ID, 0},
    {0xFE00, 0xFE0F, K::CM, 0},
    {0xFEFF, 0xFEFF, K::WJ, 0},
    {0xFF01, 0xFF01, K::EX, 0},
    {0xFF02, 0xFF03, K::ID, 0},
    {0xFF04, 0xFF04, K::PR, 0},
    {0xFF05, 0xFF05, K::PO, 0},
    {0xFF06, 0xFF07, K::ID, 0},
    {0xFF08, 0xFF08, K::OP, 1},
    {0xFF09, 0xFF09, K::CL, 0},
    {0xFF0A, 0xFF0B, K::ID, 0},
    {0xFF0C, 0xFF0C, K::CL, 0},
    {0xFF0D, 0xFF0D, K::ID, 0},
    {0xFF0E, 0xFF0E, K::CL, 0},
    {0xFF0F, 0xFF19, K::ID, 0},
    {0xFF1A, 0xFF1B, K::NS, 0},
    {0xFF1C, 0xFF1E, K::ID, 0},
    {0xFF1F, 0xFF1F, K::EX, 0},
    {0xFF20, 0xFF3A, K::ID, 0},
    {0xFF3B, 0xFF3B, K::OP, 1},
    {0xFF3C, 0xFF3C, K::ID, 0},
    {0xFF3D, 0xFF3D, K::CL, 0},
    {0xFF3E, 0xFF5A, K::ID, 0},
    {0xFF5B, 0xFF5B, K::OP, 1},
    {0xFF5C, 0xFF5C, K::ID, 0},
    {0xFF5D, 0xFF5D, K::CL, 0},
    {0xFF5E, 0xFF5E, K::ID, 0},
    {0xFF5F, 0xFF5F, K::OP, 1},
    {0xFF60, 0xFF61, K::CL, 0},
    {0xFF62, 0xFF62, K::OP, 1},
    {0xFF63, 0xFF64, K::CL, 0},
    {0xFF65, 0xFF65, K::NS, 0},
    {0xFF66, 0xFF9D, K::ID, 0},
    {0xFF9E, 0xFF9F, K::NS, 0},
    {0xFFA0, 0xFFBE, K::ID, 0},
    {0xFFC2, 0xFFC7, K::ID, 0},
    {0xFFCA, 0xFFCF, K::ID, 0},
    {0xFFD2, 0xFFD7, K::ID, 0},
    {0xFFDA, 0xFFDC, K::ID, 0},
    {0xFFE0, 0xFFE0, K::PO, 0},
    {0xFFE1, 0xFFE1, K::PR, 0},
    {0xFFE2, 0xFFE4, K::ID, 0},
    {0xFFE5, 0xFFE6, K::PR, 0},
    {0x20000, 0x2FFFD, K::ID, 0},
    {0x30000, 0x3FFFD, K::ID, 0},
};

constexpr char32_t kHangulFirst = 0xAC00, kHangulLast = 0xD7A3;

// ASCII classes (UAX #14) used when a pair has a non-ASCII member.
constexpr K ascii_class(unsigned c) noexcept {
    switch (c) {
    case '!': case '?': return K::EX;
    case '"': case '\'': return K::QU;
    case '$': case '+': case '\\': return K::PR;
    case '%': return K::PO;
    case '(': case '[': case '{': return K::OP;
    case ')': case ']': return K::CP;
    case ',': case '.': case ':': case ';': return K::IS;
    case '-': return K::HY;
    case '/': return K::SY;
    case '|': return K::BA;
    case '}': return K::CL;
    default: break;
    }
    return c >= '0' && c <= '9' ? K::NU : K::AL;
}

// ---- Blink's ASCII x ASCII table ------------------------------------------------------------------------------
// Rows: previous character (0 other, 1 `-`, 2 `?`, 3 punctuation that only breaks before an opening bracket).
// Columns: next character (0 `! ) , . / : ; ? ] }`, 1 `"` `'`, 2 everything else visible, 3 `$`, 4 `( < [ {`).
constexpr bool kAsciiBreak[4][5] = {
    {false, false, false, false, false},
    {false, true,  true,  false, true },
    {false, false, true,  true,  true },
    {false, false, false, false, true },
};
constexpr bool visible_ascii(char32_t c) noexcept { return c >= 0x21 && c <= 0x7e; }
constexpr int ascii_row(char32_t c) noexcept {
    switch (c) {
    case '-': return 1;
    case '?': return 2;
    case '!': case '"': case '#': case '%': case '&': case ')': case '*': case '+': case ',': case '.': case ':':
    case ';': case '=': case '>': case '\\': case ']': case '|': case '}': case '~': return 3;
    default: return 0;
    }
}
constexpr int ascii_column(char32_t c) noexcept {
    switch (c) {
    case '!': case ')': case ',': case '.': case '/': case ':': case ';': case '?': case ']': case '}': return 0;
    case '"': case '\'': return 1;
    case '$': return 3;
    case '(': case '<': case '[': case '{': return 4;
    default: return 2;
    }
}
constexpr bool ascii_alnum(char32_t c) noexcept {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}
// `previous_previous` == 0 when there is none (word start). A hyphen before a digit breaks only after an ASCII
// letter or digit.
constexpr bool ascii_pair_break(char32_t previous_previous, char32_t p, char32_t q) noexcept {
    const bool result = kAsciiBreak[ascii_row(p)][ascii_column(q)];
    if (result && p == '-' && q >= '0' && q <= '9') return ascii_alnum(previous_previous);
    return result;
}

// ---- decoding -----------------------------------------------------------------------------------------------
struct decoded_s { char32_t cp; uint8_t length; bool valid; };
decoded_s decode(std::string_view s, size_t i) noexcept {
    const auto byte = [&](size_t k) { return static_cast<unsigned char>(s[k]); };
    const unsigned b0 = byte(i);
    if (b0 < 0x80) return {b0, 1, true};
    const auto cont = [&](size_t k) { return k < s.size() && (byte(k) & 0xC0) == 0x80; };
    if (b0 >= 0xC2 && b0 <= 0xDF && cont(i + 1)) return {char32_t(((b0 & 0x1F) << 6) | (byte(i + 1) & 0x3F)), 2, true};
    if (b0 >= 0xE0 && b0 <= 0xEF && cont(i + 1) && cont(i + 2)) {
        const char32_t cp = ((b0 & 0x0F) << 12) | ((byte(i + 1) & 0x3F) << 6) | (byte(i + 2) & 0x3F);
        if (cp >= 0x800 && !(cp >= 0xD800 && cp <= 0xDFFF)) return {cp, 3, true};
    }
    if (b0 >= 0xF0 && b0 <= 0xF4 && cont(i + 1) && cont(i + 2) && cont(i + 3)) {
        const char32_t cp = ((b0 & 0x07) << 18) | ((byte(i + 1) & 0x3F) << 12) | ((byte(i + 2) & 0x3F) << 6) | (byte(i + 3) & 0x3F);
        if (cp >= 0x10000 && cp <= 0x10FFFF) return {cp, 4, true};
    }
    return {0xFFFD, 1, false};   // one bad byte == one AL character
}

struct ch_s { char32_t cp; K cls; uint32_t offset; bool valid; };

} // namespace

line_class line_break_class(char32_t cp) noexcept {
    if (cp < 0x80) return cp >= 0x21 && cp <= 0x7e ? ascii_class(static_cast<unsigned>(cp)) : K::AL;
    if (cp >= kHangulFirst && cp <= kHangulLast) return (cp - kHangulFirst) % 28 == 0 ? K::H2 : K::H3;
    if (cp > 0x10FFFF) return K::AL;
    const auto* begin = std::begin(kRanges);
    const auto* end = std::end(kRanges);
    const auto* it = std::upper_bound(begin, end, cp, [](char32_t value, const range_s& r) { return value < r.first; });
    if (it == begin) return K::AL;
    --it;
    return cp <= it->last ? it->cls : K::AL;
}

bool line_break_wide_paren(char32_t cp) noexcept {
    if (cp < 0x80 || cp > 0x10FFFF) return false;
    const auto* begin = std::begin(kRanges);
    const auto* end = std::end(kRanges);
    const auto* it = std::upper_bound(begin, end, cp, [](char32_t value, const range_s& r) { return value < r.first; });
    if (it == begin) return false;
    --it;
    return cp <= it->last && it->wide != 0;
}

bool line_break_table_valid() noexcept {
    for (size_t i = 0; i < std::size(kRanges); ++i) {
        if (kRanges[i].first > kRanges[i].last) return false;
        if (i && kRanges[i].first <= kRanges[i - 1].last) return false;
    }
    return true;
}

namespace {

K effective_class(K c, bool keep_all) noexcept {
    if (keep_all) {
        switch (c) {
        case K::ID: case K::H2: case K::H3: case K::JL: case K::JV: case K::JT: return K::AL;
        default: break;
        }
    }
    return c;
}
constexpr bool is_hangul(K c) noexcept { return c == K::JL || c == K::JV || c == K::JT || c == K::H2 || c == K::H3; }
constexpr bool al_hl(K c) noexcept { return c == K::AL || c == K::HL; }

// The decision for a pair that has a non-ASCII member (UAX #14 as ICU applies it, words contain no spaces).
// `p`/`q` are the effective classes (LB9 applied), `glue` is the LB25 number-sequence flag.
bool icu_pair_break(const ch_s& previous, const ch_s& next, K p, K q, bool glue, bool attached, bool previous_zwj,
                    bool word_initial_hyphen_tailoring) noexcept {
    if (attached) return false;                                 // LB9: never before an attached CM / ZWJ
    if (previous_zwj) return false;                             // LB8a
    if (q == K::ZW) return false;                               // LB7
    if (p == K::ZW) return true;                                // LB8
    if (q == K::WJ || p == K::WJ) return false;                 // LB11
    if (p == K::GL) return false;                               // LB12
    if (q == K::GL && p != K::BA && p != K::HY) return false;   // LB12a
    if (q == K::CL || q == K::CP || q == K::EX || q == K::IS || q == K::SY) return false;   // LB13
    if (p == K::OP) return false;                               // LB14
    if (p == K::QU && q == K::OP) return false;                 // LB15
    if ((p == K::CL || p == K::CP) && q == K::NS) return false; // LB16
    if (p == K::B2 && q == K::B2) return false;                 // LB17
    if (q == K::QU || p == K::QU) return false;                 // LB19
    if (q == K::CB || p == K::CB) return true;                  // LB20
    if (q == K::BA || q == K::HY || q == K::NS || p == K::BB) return false;   // LB21
    if (p == K::SY && q == K::HL) return false;                 // LB21b
    if (q == K::IN) return false;                               // LB22
    if (al_hl(p) && q == K::NU) return false;                   // LB23
    if (p == K::NU && al_hl(q)) return false;
    if (p == K::PR && (q == K::ID || q == K::EB || q == K::EM)) return false;   // LB23a
    if ((p == K::ID || p == K::EB || p == K::EM) && q == K::PO) return false;
    if ((p == K::PR || p == K::PO) && al_hl(q)) return false;   // LB24
    if (al_hl(p) && (q == K::PR || q == K::PO)) return false;
    if (glue) return false;                                     // LB25 (ICU number sequence form)
    if (p == K::JL && (q == K::JL || q == K::JV || q == K::H2 || q == K::H3)) return false;   // LB26
    if ((p == K::JV || p == K::H2) && (q == K::JV || q == K::JT)) return false;
    if ((p == K::JT || p == K::H3) && q == K::JT) return false;
    if (is_hangul(p) && q == K::PO) return false;               // LB27
    if (p == K::PR && is_hangul(q)) return false;
    if (al_hl(p) && al_hl(q)) return false;                     // LB28
    if (p == K::IS && al_hl(q)) return false;                   // LB29
    if ((al_hl(p) || p == K::NU) && q == K::OP && !line_break_wide_paren(next.cp)) return false;   // LB30
    if (p == K::CP && (al_hl(q) || q == K::NU) && !line_break_wide_paren(previous.cp)) return false;
    if (p == K::RI && q == K::RI) return false;                 // LB30a (pairs are not tracked in phase 1)
    if (p == K::EB && q == K::EM) return false;                 // LB30b
    if (word_initial_hyphen_tailoring) return false;
    return true;                                                // LB31
}

// Computes the opportunity list for a word that has at least one non-ASCII character (or malformed byte).
void general_opportunities(std::string_view word, options opt, std::vector<uint32_t>* out, bool* found) {
    std::vector<ch_s> chars;
    chars.reserve(word.size());
    for (size_t i = 0; i < word.size();) {
        const auto d = decode(word, i);
        chars.push_back({d.cp, d.valid ? line_break_class(d.cp) : K::AL, static_cast<uint32_t>(i), d.valid});
        i += d.length;
    }
    const size_t n = chars.size();
    // LB9/LB10: CM and ZWJ attach to the previous character (unless that is ZW), otherwise they are AL.
    std::vector<K> eff(n);
    std::vector<uint8_t> attached(n, 0);
    for (size_t i = 0; i < n; ++i) {
        K c = effective_class(chars[i].cls, opt.keep_all);
        if (c == K::CM || c == K::ZWJ) {
            if (i > 0 && eff[i - 1] != K::ZW) { c = eff[i - 1]; attached[i] = 1; }
            else c = K::AL;
        }
        eff[i] = c;
    }
    // LB25 as ICU applies it: (PR|PO)? (OP|HY)? NU (NU|SY|IS)* (CL|CP)? (PR|PO)? is one unbreakable sequence.
    std::vector<uint8_t> glue(n + 1, 0);
    for (size_t i = 0; i < n;) {
        size_t j = i;
        if (j < n && (eff[j] == K::PR || eff[j] == K::PO)) ++j;
        if (j < n && (eff[j] == K::OP || eff[j] == K::HY)) ++j;
        if (j < n && eff[j] == K::NU) {
            ++j;
            while (j < n && (eff[j] == K::NU || eff[j] == K::SY || eff[j] == K::IS)) ++j;
            if (j < n && (eff[j] == K::CL || eff[j] == K::CP)) ++j;
            if (j < n && (eff[j] == K::PR || eff[j] == K::PO)) ++j;
            for (size_t k = i + 1; k < j; ++k) glue[k] = 1;
            i = j;
        } else ++i;
    }
    *found = false;
    for (size_t i = 1; i < n; ++i) {
        const ch_s& previous = chars[i - 1];
        const ch_s& next = chars[i];
        bool allowed;
        if (previous.valid && next.valid && visible_ascii(previous.cp) && visible_ascii(next.cp))
            allowed = ascii_pair_break(i >= 2 ? chars[i - 2].cp : 0, previous.cp, next.cp);
        else {
            // ICU tailoring seen in Chrome: a word-initial `-` U+2010 U+2012 U+2013 followed by a letter takes no break.
            const bool initial_hyphen = i == 1 && (chars[0].cp == 0x2D || chars[0].cp == 0x2010 || chars[0].cp == 0x2012 ||
                                                   chars[0].cp == 0x2013) && al_hl(chars[1].cls);
            allowed = icu_pair_break(previous, next, eff[i - 1], eff[i], glue[i] != 0, attached[i] != 0,
                                     previous.cls == K::ZWJ, initial_hyphen);
        }
        if (!allowed) continue;
        *found = true;
        if (!out) return;
        out->push_back(next.offset);
    }
}

} // namespace

void opportunities(std::string_view word, options opt, std::vector<uint32_t>& out) noexcept {
    out.clear();
    try {
        bool ascii = true;
        for (const char c : word) if (static_cast<unsigned char>(c) >= 0x80) { ascii = false; break; }
        if (ascii) {
            // Control characters take the general path (they are AL there); ASCII text is the hot case.
            for (size_t i = 1; i < word.size(); ++i) {
                const char32_t p = static_cast<unsigned char>(word[i - 1]), q = static_cast<unsigned char>(word[i]);
                if (visible_ascii(p) && visible_ascii(q)) {
                    if (ascii_pair_break(i >= 2 ? static_cast<unsigned char>(word[i - 2]) : 0, p, q))
                        out.push_back(static_cast<uint32_t>(i));
                }
            }
            return;
        }
        bool found = false;
        general_opportunities(word, opt, &out, &found);
    } catch (...) {
        out.clear();   // allocation failure: behave as if the word had no opportunity
    }
}

bool has_opportunity(std::string_view word, options opt) noexcept {
    try {
        bool ascii = true;
        for (const char c : word) if (static_cast<unsigned char>(c) >= 0x80) { ascii = false; break; }
        if (ascii) {
            for (size_t i = 1; i < word.size(); ++i) {
                const char32_t p = static_cast<unsigned char>(word[i - 1]), q = static_cast<unsigned char>(word[i]);
                if (visible_ascii(p) && visible_ascii(q) &&
                    ascii_pair_break(i >= 2 ? static_cast<unsigned char>(word[i - 2]) : 0, p, q)) return true;
            }
            return false;
        }
        bool found = false;
        general_opportunities(word, opt, nullptr, &found);
        return found;
    } catch (...) {
        return false;
    }
}

} // namespace aether::line_break
