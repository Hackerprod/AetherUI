#include "text_transform.h"

#include "../primitives/presentation_text.h"
#include "unicode_case.h"

namespace {

// Strict UTF-8 decoder: rejects overlongs, surrogates, > U+10FFFF and truncated sequences. Returns the sequence
// length (0 = invalid byte at `pos`).
size_t decode_utf8(const std::string& s, size_t pos, uint32_t& cp) {
    const auto b0 = static_cast<unsigned char>(s[pos]);
    if (b0 < 0x80) { cp = b0; return 1; }
    size_t len = 0;
    uint32_t value = 0;
    uint32_t minimum = 0;
    if (b0 >= 0xC2 && b0 <= 0xDF) { len = 2; value = b0 & 0x1F; minimum = 0x80; }
    else if (b0 >= 0xE0 && b0 <= 0xEF) { len = 3; value = b0 & 0x0F; minimum = 0x800; }
    else if (b0 >= 0xF0 && b0 <= 0xF4) { len = 4; value = b0 & 0x07; minimum = 0x10000; }
    else return 0;
    if (pos + len > s.size()) return 0;
    for (size_t i = 1; i < len; ++i) {
        const auto b = static_cast<unsigned char>(s[pos + i]);
        if ((b & 0xC0) != 0x80) return 0;
        value = (value << 6) | (b & 0x3F);
    }
    if (value < minimum || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) return 0;
    cp = value;
    return len;
}

size_t utf8_length(uint32_t cp) {
    return cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
}

void append_utf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) { out.push_back(static_cast<char>(cp)); }
    else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// Code point ending right before `end` (valid sequences only); 0 length = invalid / none.
size_t decode_prev_utf8(const std::string& s, size_t end, uint32_t& cp) {
    for (size_t len = 1; len <= 4 && len <= end; ++len) {
        uint32_t value = 0;
        if (decode_utf8(s, end - len, value) == len) { cp = value; return len; }
        if ((static_cast<unsigned char>(s[end - len]) & 0xC0) != 0x80) break;
    }
    return 0;
}

// Unicode 3.13 Final_Sigma (SpecialCasing.txt condition, ICU root lowercasing; Blink relies on it:
// platform/wtf/text/case_map.cc:209-239 "Context-dependent handling of Greek capital sigma is built into the common
// lowercasing function in ICU"): sigma is final when preceded by a Cased letter (skipping Case_Ignorable) and NOT
// followed by one (skipping Case_Ignorable).
bool is_final_sigma(const std::string& s, size_t begin, size_t end) {
    bool preceded = false;
    for (size_t pos = begin; pos > 0;) {
        uint32_t cp = 0;
        const size_t len = decode_prev_utf8(s, pos, cp);
        if (len == 0) break;
        pos -= len;
        if (aether::unicode_case::is_case_ignorable(cp)) continue;
        preceded = aether::unicode_case::is_cased(cp);
        break;
    }
    if (!preceded) return false;
    for (size_t pos = end; pos < s.size();) {
        uint32_t cp = 0;
        const size_t len = decode_utf8(s, pos, cp);
        if (len == 0) break;
        pos += len;
        if (aether::unicode_case::is_case_ignorable(cp)) continue;
        return !aether::unicode_case::is_cased(cp);
    }
    return true;
}

} // namespace

std::string aether_apply_text_transform(const std::string& value, int32_t text_transform) {
    return aether_apply_text_transform(value, text_transform, true);
}

std::string aether_apply_text_transform(const std::string& value, int32_t text_transform, bool starts_word) {
    return aether_apply_text_transform_mapped(value, text_transform, starts_word).text;
}

// Blink ComputedStyle::ApplyTextTransform (core/style/computed_style.cc:1980-2034) -> CaseMap::ToTitle / ToUpper /
// ToLower (platform/wtf/text/case_map.cc:101-205). `capitalize` keeps the engine's whitespace word rule (TT-2 will
// switch to ICU word segmentation) but titlecases the full first code point (ICU U_TITLECASE_NO_LOWERCASE: the
// remaining letters are not lowercased).
aether_text_transform_result aether_apply_text_transform_mapped(
    const std::string& value, int32_t text_transform, bool starts_word) {
    aether_text_transform_result result;
    const bool upper = text_transform == AETHER_TEXT_TRANSFORM_UPPERCASE;
    const bool lower = text_transform == AETHER_TEXT_TRANSFORM_LOWERCASE;
    const bool capitalize = text_transform == AETHER_TEXT_TRANSFORM_CAPITALIZE;
    if (!upper && !lower && !capitalize) { result.text = value; return result; }

    result.text.reserve(value.size());
    bool word_start = starts_word;
    for (size_t pos = 0; pos < value.size();) {
        uint32_t cp = 0;
        const size_t len = decode_utf8(value, pos, cp);
        if (len == 0) {
            // Invalid byte: copied unchanged; like every non-space byte it consumes the capitalization seed.
            result.text.push_back(value[pos]);
            word_start = false;
            ++pos;
            continue;
        }
        uint32_t out[3] = {cp, 0, 0};
        size_t count = 1;
        if (upper) count = aether::unicode_case::to_upper(cp, out);
        else if (lower) {
            if (cp == 0x3A3 && is_final_sigma(value, pos, pos + len)) out[0] = 0x3C2;
            else count = aether::unicode_case::to_lower(cp, out);
        } else if (word_start) count = aether::unicode_case::to_title(cp, out);

        size_t out_bytes = 0;
        for (size_t i = 0; i < count; ++i) { append_utf8(result.text, out[i]); out_bytes += utf8_length(out[i]); }
        if (aether::text_offset_map::is_edit(1, len, count, out_bytes))
            result.edits.push_back({pos + len, result.text.size()});
        word_start = len == 1 && aether::presentation_space_byte(static_cast<unsigned char>(cp)) != 0;
        pos += len;
    }
    return result;
}
