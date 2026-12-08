#pragma once
// P0-09 phase 2: @font-face descriptor parsing, face selection (CSS Fonts 4 s.5.2 weight/style
// matching) and the used-family walk. Header-only and engine-private: no font bytes are ever read
// here. The host loads faces (aether_style_runtime_font_face_*) and reports their state.
#include "css_component_values.h"
#include "css_important.h"
#include "css_single_identifier.h"
#include "style_string_utils_internal.h"
#include "typography_evidence.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace aether::fontface {

inline constexpr char kFaceTokenPrefix[] = "@aether-face:";

struct src_s {
    int32_t kind = 0;          // 0 url (as written; host resolves), 1 local()
    std::string value;
    std::string format;        // lowercase hint or empty
    bool supported = false;    // ttf/otf the host can read; woff/woff2/svg/eot/local() are kept but unsupported
};

struct def_s {
    std::string family;        // as written (decoded)
    std::string family_key;    // ASCII-lowercase, used for matching
    int32_t weight_lo = 400, weight_hi = 400;
    int32_t style = 0;         // 0 normal, 1 italic, 2 oblique
    std::vector<src_s> srcs;
    std::string unicode_range; // canonical ("U+F000-F8FF,U+26") or empty
    std::vector<std::pair<uint32_t, uint32_t>> ranges;
};

// Quote- and bracket-aware splitting (same semantics as split_top_level/find_top_level in
// style_runtime_types.h, kept local so this header has no dependency on it).
inline int find_top(const std::string& s, char ch) {
    int depth = 0;
    char quote = '\0';
    const int len = static_cast<int>(s.size());
    for (int i = 0; i < len; ++i) {
        const char c = s[static_cast<size_t>(i)];
        if (quote) { if (c == '\\' && i + 1 < len) { ++i; continue; } if (c == quote) quote = '\0'; continue; }
        if (c == '\'' || c == '"') { quote = c; continue; }
        if (c == '(' || c == '[' || c == '{') { ++depth; continue; }
        if (c == ')' || c == ']' || c == '}') { if (depth) --depth; continue; }
        if (depth == 0 && c == ch) return i;
    }
    return -1;
}
inline std::vector<std::string> split_top(const std::string& s, char ch) {
    std::vector<std::string> out;
    std::string rest = s;
    for (;;) {
        const int at = find_top(rest, ch);
        if (at < 0) { out.push_back(rest); break; }
        out.push_back(rest.substr(0, static_cast<size_t>(at)));
        rest = rest.substr(static_cast<size_t>(at) + 1);
    }
    return out;
}

inline std::string ascii_lower(std::string v) {
    for (char& c : v) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return v;
}

// font-weight descriptor: normal | bold | <1..1000>, or two numbers (reversed ranges normalised).
// Anything else (bolder, lighter, calc(), decimals, "normal bold", out of range) is invalid.
inline bool parse_weight_descriptor(const std::string& value, int32_t& lo, int32_t& hi) {
    css_component_cursor cursor(value);
    css_component_value c;
    std::vector<int32_t> numbers;
    int keywords = 0;
    int32_t keyword_value = 0;
    while (cursor.next(c)) {
        const auto text = value.substr(c.begin, c.end - c.begin);
        if (c.token.kind == css_variable_token_kind::ident) {
            std::string id;
            if (!css_single_identifier(text, id)) return false;
            if (id == "normal") keyword_value = 400;
            else if (id == "bold") keyword_value = 700;
            else return false;
            ++keywords;
        } else if (c.token.serialization == css_variable_serialization::number) {
            char* tail = nullptr;
            const double n = std::strtod(text.c_str(), &tail);
            if (!tail || *tail != '\0' || n != static_cast<double>(static_cast<int64_t>(n))) return false;
            if (n < 1 || n > 1000) return false;
            numbers.push_back(static_cast<int32_t>(n));
        } else return false;
        if (keywords + static_cast<int>(numbers.size()) > 2) return false;
    }
    if (!cursor.valid()) return false;
    if (keywords == 1 && numbers.empty()) { lo = hi = keyword_value; return true; }
    if (keywords == 0 && numbers.size() == 1) { lo = hi = numbers[0]; return true; }
    if (keywords == 0 && numbers.size() == 2) { lo = std::min(numbers[0], numbers[1]); hi = std::max(numbers[0], numbers[1]); return true; }
    return false;
}

// font-style descriptor: normal | italic | oblique [<angle>{1,2}] (angle ignored).
inline bool parse_style_descriptor(const std::string& value, int32_t& style) {
    css_component_cursor cursor(value);
    css_component_value c;
    int32_t parsed = -1;
    int angles = 0;
    while (cursor.next(c)) {
        const auto text = value.substr(c.begin, c.end - c.begin);
        if (parsed < 0) {
            std::string id;
            if (c.token.kind != css_variable_token_kind::ident || !css_single_identifier(text, id)) return false;
            if (id == "normal") parsed = 0;
            else if (id == "italic") parsed = 1;
            else if (id == "oblique") parsed = 2;
            else return false;
        } else if (parsed == 2 && angles < 2 &&
                   (c.token.serialization == css_variable_serialization::dimension ||
                    c.token.serialization == css_variable_serialization::number)) {
            ++angles;
        } else return false;
    }
    if (!cursor.valid() || parsed < 0) return false;
    style = parsed;
    return true;
}

inline bool hex_value(std::string_view digits, uint32_t& out) {
    if (digits.empty() || digits.size() > 6) return false;
    uint32_t v = 0;
    for (char c : digits) {
        v <<= 4;
        if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
        else return false;
    }
    out = v;
    return true;
}

// unicode-range: U+26, U+0-7F, U+4??, comma separated. Any invalid entry invalidates the descriptor.
inline bool parse_unicode_range(const std::string& value, std::vector<std::pair<uint32_t, uint32_t>>& ranges,
                                std::string& canonical) {
    ranges.clear();
    canonical.clear();
    const auto parts = split_top(value, ',');
    if (parts.empty()) return false;
    for (const auto& raw : parts) {
        const auto part = str_trim(raw);
        if (part.size() < 3 || (part[0] != 'U' && part[0] != 'u') || part[1] != '+') return false;
        const std::string body = part.substr(2);
        uint32_t lo = 0, hi = 0;
        const auto dash = body.find('-');
        if (body.find('?') != std::string::npos) {
            if (dash != std::string::npos || body.size() > 6) return false;
            const auto q = body.find('?');
            if (body.find_first_not_of('?', q) != std::string::npos) return false;
            std::string low = body, high = body;
            for (auto& c : low) if (c == '?') c = '0';
            for (auto& c : high) if (c == '?') c = 'F';
            if (!hex_value(low, lo) || !hex_value(high, hi)) return false;
        } else if (dash == std::string::npos) {
            if (!hex_value(body, lo)) return false;
            hi = lo;
        } else {
            if (!hex_value(std::string_view(body).substr(0, dash), lo) ||
                !hex_value(std::string_view(body).substr(dash + 1), hi)) return false;
        }
        if (hi > 0x10FFFF || lo > hi) return false;
        ranges.emplace_back(lo, hi);
        std::string up = ascii_lower(body);
        for (auto& c : up) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - ('a' - 'A'));
        if (!canonical.empty()) canonical += ',';
        canonical += "U+" + up;
    }
    return true;
}

inline bool unicode_range_contains(const def_s& def, uint32_t cp) {
    if (def.ranges.empty() || cp == 0) return true;
    for (const auto& r : def.ranges) if (cp >= r.first && cp <= r.second) return true;
    return false;
}

inline bool ends_with_ci(const std::string& s, const char* suffix) {
    const size_t n = std::char_traits<char>::length(suffix);
    return s.size() >= n && ascii_lower(s.substr(s.size() - n)) == suffix;
}

inline bool source_is_supported(const src_s& src) {
    if (src.kind != 0) return false;
    // Blink accepts truetype/opentype/collection/woff/woff2 plus the -variations spellings
    // (at_rule_descriptor_parser.cc:85-91, css_parsing_utils.cc:6768-6775) and decodes by content; the host
    // decodes sfnt (ttf/otf, also variable) only, so woff/woff2/collection stay unsupported.
    if (!src.format.empty())
        return src.format == "truetype" || src.format == "opentype" ||
               src.format == "truetype-variations" || src.format == "opentype-variations";
    const auto lower = ascii_lower(src.value);
    if (lower.rfind("data:", 0) == 0) {
        const auto comma = lower.find(',');
        auto mime = lower.substr(5, (comma == std::string::npos ? lower.size() : comma) - 5);
        mime = mime.substr(0, mime.find(';'));
        return mime == "font/ttf" || mime == "font/otf" || mime == "font/sfnt" || mime == "application/font-sfnt" ||
               mime == "application/x-font-ttf" || mime == "application/x-font-truetype" ||
               mime == "application/x-font-opentype" || mime == "application/x-font-otf";
    }
    std::string path = src.value;
    const auto cut = path.find_first_of("?#");
    if (cut != std::string::npos) path.resize(cut);
    return ends_with_ci(path, ".ttf") || ends_with_ci(path, ".otf");
}

// Decodes a (possibly quoted) argument of format()/local(). False when malformed.
inline bool decode_function_argument(const std::string& inner_raw, std::string& out) {
    const auto inner = str_trim(inner_raw);
    if (inner.empty()) return false;
    if (inner.front() == '"' || inner.front() == '\'') {
        css_variable_lexer lexer(inner.data(), inner.size());
        return lexer.decode_string(out);
    }
    // Unquoted: one or more identifiers (local(Arial Narrow), format(truetype)).
    css_component_cursor cursor(inner);
    css_component_value c;
    std::string name;
    size_t idents = 0;
    while (cursor.next(c)) {
        if (c.token.kind != css_variable_token_kind::ident) return false;
        std::string id;
        css_variable_lexer decoder(inner.data() + c.begin, c.end - c.begin);
        std::string piece;
        if (!decoder.decode_identifier([](void* p, const char* b, size_t n) {
                static_cast<std::string*>(p)->append(b, n); return true; }, &piece)) return false;
        if (idents++) name += ' ';
        name += piece;
    }
    if (!cursor.valid() || name.empty()) return false;
    out = std::move(name);
    return true;
}

// src: <url|local()> [format()] [tech()] , ... Every entry must be well formed, otherwise the whole
// descriptor is rejected. NOTE: this is NOT what Blink does: ConsumeFontFaceSrc skips a bad entry up to
// the next comma and keeps the others (at_rule_descriptor_parser.cc:241-277, "values->length() ? values :
// nullptr"). Known divergence, tracked as backlog item FONT-SRC-PARSE. woff2 and friends are kept, only
// marked unsupported.
inline bool parse_src_descriptor(const std::string& value, std::vector<src_s>& out) {
    bool valid = false;
    const auto parts = css_split_component_delimited(value, ',', &valid);
    if (!valid || parts.empty()) return false;
    std::vector<src_s> entries;
    for (const auto& part : parts) {
        css_component_cursor cursor(part);
        css_component_value c;
        src_s entry;
        bool have_source = false;
        while (cursor.next(c)) {
            const auto text = part.substr(c.begin, c.end - c.begin);
            const auto lower = ascii_lower(text);
            if (c.token.serialization == css_variable_serialization::url ||
                (c.token.kind == css_variable_token_kind::function && lower.rfind("url(", 0) == 0)) {
                if (have_source) return false;
                css_variable_lexer lexer(text.data(), text.size());
                std::string url;
                if (!lexer.decode_url(url)) return false;
                entry.kind = 0;
                entry.value = std::move(url);
                have_source = true;
            } else if (c.token.kind == css_variable_token_kind::function) {
                const auto open = text.find('(');
                if (open == std::string::npos || text.back() != ')') return false;
                const auto name = lower.substr(0, open);
                const auto inner = text.substr(open + 1, text.size() - open - 2);
                if (name == "local") {
                    if (have_source) return false;
                    std::string family;
                    if (!decode_function_argument(inner, family)) return false;
                    entry.kind = 1;
                    entry.value = std::move(family);
                    have_source = true;
                } else if (name == "format") {
                    if (!have_source) return false;
                    std::string fmt;
                    if (!decode_function_argument(inner, fmt)) return false;
                    entry.format = ascii_lower(fmt);
                } else if (name == "tech") {
                    if (!have_source) return false;
                } else return false;
            } else return false;
        }
        if (!cursor.valid() || !have_source) return false;
        entry.supported = source_is_supported(entry);
        entries.push_back(std::move(entry));
    }
    out = std::move(entries);
    return true;
}

// Parses the declaration block of an @font-face rule (comments already removed). A rule without a
// usable family or src is dropped (nullptr). Invalid weight/style/unicode-range descriptors are just
// ignored (the face stays valid), a descriptor with !important is dropped, later declarations win.
inline std::shared_ptr<const def_s> parse_font_face(const std::string& body) {
    auto def = std::make_shared<def_s>();
    bool have_family = false, have_src = false;
    for (const auto& declaration : split_top(body, ';')) {
        const int colon = find_top(declaration, ':');
        if (colon <= 0) continue;
        const auto name = ascii_lower(str_trim(declaration.substr(0, static_cast<size_t>(colon))));
        auto value = str_trim(declaration.substr(static_cast<size_t>(colon) + 1));
        if (value.empty()) continue;
        if (css_strip_important(value)) continue;
        value = str_trim(value);
        if (value.empty()) continue;
        if (name == "font-family") {
            aether::style::TypographyEvidence evidence;
            aether::style::typography_parse_family(value, evidence);
            if (evidence.family_state != aether::style::TypographyFieldState::known ||
                evidence.families.size() != 1 || evidence.families[0].generic) continue;
            def->family = evidence.families[0].name;
            def->family_key = ascii_lower(def->family);
            have_family = true;
        } else if (name == "font-weight") {
            int32_t lo = 400, hi = 400;
            if (parse_weight_descriptor(value, lo, hi)) { def->weight_lo = lo; def->weight_hi = hi; }
        } else if (name == "font-style") {
            int32_t style = 0;
            if (parse_style_descriptor(value, style)) def->style = style;
        } else if (name == "src") {
            std::vector<src_s> srcs;
            if (parse_src_descriptor(value, srcs)) { def->srcs = std::move(srcs); have_src = true; }
        } else if (name == "unicode-range") {
            std::vector<std::pair<uint32_t, uint32_t>> ranges;
            std::string canonical;
            if (parse_unicode_range(value, ranges, canonical)) { def->ranges = std::move(ranges); def->unicode_range = std::move(canonical); }
        }
    }
    if (!have_family || !have_src) return nullptr;
    return def;
}

// ---- Selection ------------------------------------------------------------------------------

struct candidate_s {
    int32_t id = 0;
    const def_s* def = nullptr;
};

inline void weight_rank(int32_t desired, int32_t w, int32_t& group, int32_t& key) {
    if (desired >= 400 && desired <= 500) {
        if (w >= desired && w <= 500) { group = 0; key = w; }
        else if (w < desired) { group = 1; key = -w; }
        else { group = 2; key = w; }
    } else if (desired < 400) {
        if (w <= desired) { group = 0; key = -w; }
        else { group = 1; key = w; }
    } else {
        if (w >= desired) { group = 0; key = w; }
        else { group = 1; key = -w; }
    }
}

// CSS Fonts 4 s.5.2 over the given (already "loaded") candidates, supplied in cascade order: style
// first (normal: normal, oblique, italic; italic: italic, oblique, normal; oblique: oblique, italic,
// normal), then weight with range faces clamped to the desired weight. Ties go to the later face.
// code_point 0 ignores unicode-range. Returns the face id, 0 when no face of the family exists.
inline int32_t select_face(const std::vector<candidate_s>& candidates, std::string_view family,
                           int32_t weight, int32_t style, uint32_t code_point = 0) {
    const auto key = ascii_lower(std::string(family));
    static constexpr int32_t order[3][3] = {{0, 2, 1}, {1, 2, 0}, {2, 1, 0}};
    const int32_t s = style >= 0 && style <= 2 ? style : 0;
    for (int pass = 0; pass < 3; ++pass) {
        int32_t best = 0, best_group = 0, best_key = 0;
        for (const auto& c : candidates) {
            if (!c.def || c.def->family_key != key || c.def->style != order[s][pass]) continue;
            if (!unicode_range_contains(*c.def, code_point)) continue;
            const int32_t w = std::clamp(weight, c.def->weight_lo, c.def->weight_hi);
            int32_t group = 0, k = 0;
            weight_rank(weight, w, group, k);
            if (!best || group < best_group || (group == best_group && k <= best_key)) {
                best = c.id; best_group = group; best_key = k;
            }
        }
        if (best) return best;
    }
    return 0;
}

// ---- Used family ----------------------------------------------------------------------------

// Walks the font-family list. An empty result means "use the specified first family" (legacy
// behaviour, nothing to publish). `effective` = every face whose @media holds, `states` = host state
// per face id (1 loaded). With a probe every other name, generic keywords included, is asked of it
// (the host answers false for names it cannot resolve, e.g. ui-*); without one the first name that
// is not an @font-face family ends the walk (today's behaviour).
template <class Probe>
std::string resolve_used_family(const std::vector<aether::style::TypographyFamily>& families,
                                int32_t weight, int32_t style, const std::vector<candidate_s>& effective,
                                const std::unordered_map<int32_t, uint32_t>& states, bool has_probe, Probe&& probe) {
    std::vector<candidate_s> loaded;
    bool loaded_built = false;
    std::string last_generic;
    for (const auto& family : families) {
        const auto key = ascii_lower(family.name);
        bool declared = false;
        if (!family.generic)
            for (const auto& c : effective) if (c.def && c.def->family_key == key) { declared = true; break; }
        if (declared) {
            if (!loaded_built) {
                for (const auto& c : effective) {
                    const auto it = states.find(c.id);
                    if (it != states.end() && it->second == 1) loaded.push_back(c);
                }
                loaded_built = true;
            }
            if (const auto id = select_face(loaded, key, weight, style)) return std::string(kFaceTokenPrefix) + std::to_string(id);
            continue;
        }
        if (!has_probe) return family.name;
        if (family.generic) last_generic = family.name;
        if (probe(family.name)) return family.name;
    }
    return has_probe ? last_generic : std::string{};
}

} // namespace aether::fontface
