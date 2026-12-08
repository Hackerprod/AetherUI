#include "style_runtime_types.h"
#include "h5_parser_profile.h"
#include "../dom/html_attribute_name.h"
#include <cstdlib>
#include <cctype>
#include <algorithm>
#include <charconv>

/* ── Helpers ──────────────────────────────────────────────────────── */

static bool is_css_space(char c) {
    return aether::is_html_space(static_cast<unsigned char>(c));
}

// Comments are token separators, never whitespace. Keep this out of name,
// escape and string consumers: their source bytes belong to one atomic token.
static bool consume_comment(std::string_view source, size_t& index) {
    if (index + 1 >= source.size() || source[index] != '/' || source[index + 1] != '*')
        return false;
    const size_t closing = source.find("*/", index + 2);
    index = closing == std::string_view::npos ? source.size() : closing + 2;
    return true;
}

static void skip_comments(std::string_view source, size_t& index) {
    while (consume_comment(source, index)) {}
}

static bool skip_trivia(std::string_view source, size_t& index) {
    bool whitespace = false;
    while (index < source.size()) {
        if (is_css_space(source[index])) { whitespace = true; ++index; }
        else if (!consume_comment(source, index)) break;
    }
    return whitespace;
}

static bool is_css_newline(char c) {
    return c == '\n' || c == '\r' || c == '\f';
}

static bool is_name_start(char c) {
    const auto u = static_cast<unsigned char>(c);
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           c == '_' || u >= 128;
}

static bool is_name_part(char c) {
    return is_name_start(c) || (c >= '0' && c <= '9') || c == '-';
}

// Admission uses source bytes. Escaped digits/dashes remain valid identifiers,
// even though their decoded spelling could not start an unescaped identifier.
static bool is_valid_escape_at(std::string_view source, size_t index) {
    return index < source.size() && source[index] == '\\' &&
           (index + 1 == source.size() || !is_css_newline(source[index + 1]));
}

static bool would_start_identifier(std::string_view source, size_t index) {
    if (index >= source.size()) return false;
    const char first = source[index];
    if (is_name_start(first) || is_valid_escape_at(source, index)) return true;
    if (first != '-' || index + 1 == source.size()) return false;
    const char second = source[index + 1];
    return is_name_start(second) || second == '-' || is_valid_escape_at(source, index + 1);
}

static bool would_start_ident_name(std::string_view source, size_t index) {
    // A literal CDC precedes ident tokenization, but not name consumption after
    // '#': #-->a is hash ID "--", child combinator, type a. Keep that exception
    // out of both the common identifier predicate and the structural scanner.
    return would_start_identifier(source, index) && source.substr(index, 3) != "-->";
}

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void append_scalar(std::string* out, uint32_t value) {
    if (!out) return;
    if (value <= 0x7f) {
        out->push_back(static_cast<char>(value));
    } else if (value <= 0x7ff) {
        out->push_back(static_cast<char>(0xc0 | (value >> 6)));
        out->push_back(static_cast<char>(0x80 | (value & 0x3f)));
    } else if (value <= 0xffff) {
        out->push_back(static_cast<char>(0xe0 | (value >> 12)));
        out->push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3f)));
        out->push_back(static_cast<char>(0x80 | (value & 0x3f)));
    } else {
        out->push_back(static_cast<char>(0xf0 | (value >> 18)));
        out->push_back(static_cast<char>(0x80 | ((value >> 12) & 0x3f)));
        out->push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3f)));
        out->push_back(static_cast<char>(0x80 | (value & 0x3f)));
    }
}

// Preserve valid source UTF-8 exactly. On malformed input advance at least one byte,
// so structural recovery is bounded; the semantic consumer rejects that branch.
static bool consume_scalar(std::string_view source, size_t& index, std::string* out) {
    if (index >= source.size()) return false;
    const size_t start = index++;
    const auto first = static_cast<unsigned char>(source[start]);
    if (first < 0x80) {
        if (first == 0) return false;
        if (out) out->push_back(static_cast<char>(first));
        return true;
    }
    const size_t length = first >= 0xc2 && first <= 0xdf ? 2 :
                          first >= 0xe0 && first <= 0xef ? 3 :
                          first >= 0xf0 && first <= 0xf4 ? 4 : 0;
    if (!length || source.size() - start < length) return false;
    uint32_t scalar = first & (0x7f >> length);
    for (size_t n = 1; n < length; ++n) {
        const auto byte = static_cast<unsigned char>(source[start + n]);
        if ((byte & 0xc0) != 0x80) return false;
        scalar = (scalar << 6) | (byte & 0x3f);
    }
    if ((length == 2 && scalar < 0x80) || (length == 3 && scalar < 0x800) ||
        (length == 4 && scalar < 0x10000) || scalar > 0x10ffff ||
        (scalar >= 0xd800 && scalar <= 0xdfff)) return false;
    index = start + length;
    if (out) out->append(source.substr(start, length));
    return true;
}

static void consume_newline(std::string_view source, size_t& index) {
    const char c = source[index++];
    if (c == '\r' && index < source.size() && source[index] == '\n') ++index;
}

// Both decoding and boundary scanning call this primitive. Decoded punctuation
// is name/string data and is never examined again as selector structure.
static bool consume_escape(std::string_view source, size_t& index,
                           std::string* out, bool in_string) {
    ++index; // backslash
    if (index == source.size()) {
        if (!in_string) append_scalar(out, 0xfffd);
        return true;
    }
    if (is_css_newline(source[index])) {
        consume_newline(source, index);
        return in_string;
    }
    if (hex_digit(source[index]) >= 0) {
        uint32_t value = 0;
        unsigned digits = 0;
        while (index < source.size() && digits < 6 && hex_digit(source[index]) >= 0) {
            value = (value << 4) | static_cast<unsigned>(hex_digit(source[index++]));
            ++digits;
        }
        if (index < source.size() && is_css_space(source[index])) {
            if (source[index] == '\r') consume_newline(source, index);
            else ++index;
        }
        if (!value || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) value = 0xfffd;
        append_scalar(out, value);
        return true;
    }
    return consume_scalar(source, index, out);
}

static bool consume_name(std::string_view source, size_t& index, std::string* out) {
    const size_t start = index;
    while (index < source.size()) {
        if (source[index] == '\\') {
            if (!consume_escape(source, index, out, false)) return false;
        } else if (is_name_part(source[index])) {
            if (!consume_scalar(source, index, out)) return false;
        } else break;
    }
    return index > start;
}

// Structural recovery still consumes names, including invalid identifier starts.
// Only semantic identifier positions use these admission wrappers.
static bool consume_identifier(std::string_view source, size_t& index, std::string* out) {
    return would_start_ident_name(source, index) && consume_name(source, index, out);
}

static bool consume_hash_id(std::string_view source, size_t& index, std::string* out) {
    return would_start_identifier(source, index) && consume_name(source, index, out);
}

// A bad-string newline ends the token, leaving real following delimiters visible
// to a forgiving enclosing selector list. No later quote is invented as its end.
static bool consume_string(std::string_view source, size_t& index, std::string* out) {
    const char quote = source[index++];
    bool valid = true;
    while (index < source.size()) {
        const char c = source[index];
        if (c == quote) { ++index; return valid; }
        if (is_css_newline(c)) { consume_newline(source, index); return false; }
        if (c == '\\') {
            if (!consume_escape(source, index, out, true)) valid = false;
        } else if (!consume_scalar(source, index, out)) valid = false;
    }
    return false; // Preserve the existing rejection of unterminated attributes.
}

// Yield only unescaped structural source bytes. Lexical errors remain local to
// the semantic parser owning a branch, not to its enclosing forgiving function.
static bool next_structure(std::string_view source, size_t& index, size_t& offset, char& token) {
    while (index < source.size()) {
        const char c = source[index];
        if (consume_comment(source, index)) {
            continue;
        } else if (c == '\'' || c == '"') {
            consume_string(source, index, nullptr);
        } else if (is_name_part(c) || c == '\\') {
            consume_name(source, index, nullptr);
        } else {
            offset = index++;
            token = c;
            return true;
        }
    }
    return false;
}

static char matching_close(char c) {
    if (c == '(') return ')';
    if (c == '[') return ']';
    if (c == '{') return '}';
    return '\0';
}

static void update_blocks(char c, std::vector<char>& blocks) {
    if (const char closing = matching_close(c)) blocks.push_back(closing);
    else if (!blocks.empty() && c == blocks.back()) blocks.pop_back();
    // A mismatched close never closes another block. The semantic branch parser
    // rejects it; scanning continues to the actual matching delimiter, if any.
}

static std::vector<std::string_view> split_top_level(std::string_view source, char sep) {
    std::vector<std::string_view> result;
    std::vector<char> blocks;
    size_t start = 0, index = 0, offset = 0;
    char token = '\0';
    while (next_structure(source, index, offset, token)) {
        if (token == sep && blocks.empty()) {
            result.push_back(source.substr(start, offset - start));
            start = index;
        } else update_blocks(token, blocks);
    }
    result.push_back(source.substr(start));
    return result;
}

/* ── Parser state ─────────────────────────────────────────────────── */

struct selector_parse_context_s {
    bool* discarded = nullptr; // private diagnostic observer; shared through nested list contexts
    bool disallow_pseudo_elements = false;
    bool strict_profile = false;
    bool nested_selector_argument = false;
    size_t depth = 0;
    // Non-null only while parsing a style-rule prelude branch. Chrome-valid constructs the
    // engine cannot match set *ignorable and are consumed as placeholders; the owning list
    // then drops the whole branch. Copied into :not()/:has() arguments (the flag bubbles up
    // to the branch), cleared for :is()/:where() (forgiving, branch-local recovery as before).
    bool* ignorable = nullptr;
};

// A terminal pseudo-element ends the compound: only an allow-list of pseudo-classes may follow.
enum parser_seal_t : unsigned char { SEAL_NONE = 0, SEAL_STRICT = 1, SEAL_USER_ACTION = 2 };

struct parser_s {
    std::string_view source;
    size_t index = 0;
    specificity_s specificity;
    selector_dependency_t dependencies = SELECTOR_DEP_NONE;
    aether_pseudo_element_t pseudo_element = aether_pseudo_element_t::none;
    unsigned char pseudo_qualifier = 0;
    unsigned char sealed = SEAL_NONE;
    selector_parse_context_s context{};

    bool eof() const { return index >= source.size(); }
    char peek() const { return eof() ? '\0' : source[index]; }

    void skip_comments() { ::skip_comments(source, index); }
    bool skip_trivia() { return ::skip_trivia(source, index); }

    std::string read_identifier() {
        std::string value;
        if (!consume_identifier(source, index, &value)) return {};
        return value;
    }

    std::string read_hash_id() {
        std::string value;
        if (!consume_hash_id(source, index, &value)) return {};
        return value;
    }

    bool peek_balanced_body(std::string_view& body) {
        size_t cursor = index + 1, offset = 0;
        const size_t start = cursor;
        std::vector<char> blocks{')'};
        char token = '\0';
        while (next_structure(source, cursor, offset, token)) {
            update_blocks(token, blocks);
            if (blocks.empty()) {
                body = source.substr(start, offset - start);
                index = cursor;
                return true;
            }
        }
        return false;
    }
};

/* ── Forward declarations ─────────────────────────────────────────── */

static bool try_parse_compound(parser_s& p, compound_selector_s& compound);
static bool try_parse_attribute(parser_s& p, attribute_selector_s& attr);
static bool try_parse_pseudo(parser_s& p, pseudo_selector_s& pseudo,
                             specificity_s& spec, selector_dependency_t& deps);
static bool try_parse_nth(std::string_view source, nth_expression_s& expr);
static bool try_map_state(std::string_view name,
                          style_pseudo_state_t& required, style_pseudo_state_t& forbidden);
// RuleNonForgiving is the top-level style-rule prelude (Selectors 4 non-forgiving list):
// one invalid branch invalidates the whole rule, a Chrome-valid but engine-unsupported
// ("ignorable") branch is dropped while its siblings are kept.
enum class selector_list_policy_t { ForgivingNonEmpty, ForgivingAllowEmpty, StrictNonEmpty, RuleNonForgiving };

static bool selector_parse_list_view(std::string_view source, std::vector<compiled_selector_s>& out,
                                     selector_list_policy_t policy, selector_parse_context_s context);

/* ── Attribute operator reader ────────────────────────────────────── */

static bool try_read_attribute_operator(parser_s& p, attribute_match_operator_t& op) {
    if (p.eof()) return false;
    if (p.peek() == '=') { ++p.index; op = ATTR_EQUALS; return true; }
    if (p.index + 1 >= p.source.size() || p.source[p.index + 1] != '=') return false;
    switch (p.source[p.index]) {
        case '~': op = ATTR_INCLUDES;   break;
        case '|': op = ATTR_DASH_MATCH; break;
        case '^': op = ATTR_PREFIX;     break;
        case '$': op = ATTR_SUFFIX;     break;
        case '*': op = ATTR_CONTAINS;   break;
        default: return false;
    }
    p.index += 2;
    return true;
}

/* ── Attribute value reader ───────────────────────────────────────── */

static bool read_attribute_value(parser_s& p, std::string& value) {
    if (p.eof()) return false;
    if (p.peek() == '\'' || p.peek() == '"')
        return consume_string(p.source, p.index, &value);
    return consume_identifier(p.source, p.index, &value);
}

/* ── Attribute selector parser ────────────────────────────────────── */

static bool try_parse_attribute(parser_s& p, attribute_selector_s& attr) {
    ++p.index; /* skip '[' */
    p.skip_trivia();
    // Decode CSS escapes before canonicalization and classification. Publish
    // only a complete attribute, preserving the previous result on failure.
    attribute_selector_s parsed;
    parsed.name = aether::canonical_html_attribute_name(p.read_identifier());
    if (parsed.name.empty()) return false;
    parsed.html_default_ascii_insensitive =
        aether::html_attribute_defaults_ascii_insensitive(parsed.name);
    p.skip_trivia();
    if (p.peek() == ']') {
        ++p.index;
        attr = std::move(parsed);
        return true;
    }
    if (!try_read_attribute_operator(p, parsed.op)) return false;
    p.skip_trivia();
    if (!read_attribute_value(p, parsed.value)) return false;
    parsed.has_value = true;
    p.skip_trivia();
    if (!p.eof() && p.peek() != ']') {
        const auto flag = p.read_identifier();
        if (aether::ascii_iequals(flag, "i"))
            parsed.case_mode = attribute_value_case_mode::ascii_insensitive;
        else if (aether::ascii_iequals(flag, "s"))
            parsed.case_mode = attribute_value_case_mode::sensitive;
        else return false;
        p.skip_trivia();
    }
    if (p.eof() || p.peek() != ']') return false;
    ++p.index;
    attr = std::move(parsed);
    return true;
}

/* ── State pseudo-class mapping ───────────────────────────────────── */

static bool try_map_state(std::string_view name,
                          style_pseudo_state_t& required, style_pseudo_state_t& forbidden) {
    required = PSEUDO_STATE_NONE;
    forbidden = PSEUDO_STATE_NONE;

    if      (name == "hover")       required = PSEUDO_STATE_HOVER;
    else if (name == "active")      required = PSEUDO_STATE_ACTIVE;
    else if (name == "focus")       required = PSEUDO_STATE_FOCUS;
    else if (name == "focus-within") required = PSEUDO_STATE_FOCUS_WITHIN;
    else if (name == "disabled")    required = PSEUDO_STATE_DISABLED;
    else if (name == "checked")     required = PSEUDO_STATE_CHECKED;
    else if (name == "invalid")     required = PSEUDO_STATE_INVALID;
    else if (name == "read-only")   required = PSEUDO_STATE_READ_ONLY;
    else if (name == "selected")    required = PSEUDO_STATE_SELECTED;
    else if (name == "expanded")    required = PSEUDO_STATE_EXPANDED;
    else if (name == "enabled")     forbidden = PSEUDO_STATE_DISABLED;
    else if (name == "read-write")  forbidden = PSEUDO_STATE_READ_ONLY;

    return required != PSEUDO_STATE_NONE || forbidden != PSEUDO_STATE_NONE;
}

/* ── :nth-child expression parser ─────────────────────────────────── */

static bool try_parse_nth(std::string_view source, nth_expression_s& expr) {
    const auto is_digit = [](char c) { return c >= '0' && c <= '9'; };
    size_t cursor = 0;
    skip_trivia(source, cursor);
    source.remove_prefix(cursor);
    cursor = 0;
    const auto equals_ascii = [&](std::string_view word) {
        if (!aether::ascii_istarts_with(source, word)) return false;
        size_t end = word.size();
        skip_trivia(source, end);
        return end == source.size();
    };
    if (equals_ascii("odd")) { expr = {2, 1}; return true; }
    if (equals_ascii("even")) { expr = {2, 0}; return true; }

    // Signs belong to the coefficient/scalar or offset, never to the digits.
    const auto read_digits = [&](bool negative, int& value) {
        const size_t start = cursor;
        const uint64_t limit = negative ? 2147483648ULL : 2147483647ULL;
        uint64_t magnitude = 0;
        while (cursor < source.size() && is_digit(source[cursor])) {
            const auto digit = static_cast<unsigned>(source[cursor] - '0');
            if (magnitude > (limit - digit) / 10) return false;
            magnitude = magnitude * 10 + digit;
            ++cursor;
        }
        if (cursor == start) return false;
        const int64_t signed_value = negative ? -static_cast<int64_t>(magnitude)
                                              : static_cast<int64_t>(magnitude);
        value = static_cast<int>(signed_value);
        return true;
    };
    bool negative = false;
    if (cursor < source.size() && (source[cursor] == '+' || source[cursor] == '-')) {
        negative = source[cursor++] == '-';
        // '+' may be a delimiter followed by ident(n), without real whitespace.
        // A comment cannot build a signed number (+/**/2) or ident(-/**/n).
        if (!negative) {
            const size_t after_sign = cursor;
            skip_comments(source, cursor);
            if (cursor != after_sign &&
                (cursor == source.size() || (source[cursor] != 'n' && source[cursor] != 'N')))
                return false;
        }
    }
    int coefficient = negative ? -1 : 1;
    bool has_digits = cursor < source.size() && is_digit(source[cursor]);
    if (has_digits && !read_digits(negative, coefficient)) return false;
    if (cursor == source.size() || (source[cursor] != 'n' && source[cursor] != 'N')) {
        // The numeric token is complete. Trivia may follow a scalar but must
        // never join separate tokens into a dimension (2/**/n) or number.
        skip_trivia(source, cursor);
        if (!has_digits || cursor != source.size()) return false;
        expr = {0, coefficient};
        return true;
    }
    ++cursor;
    skip_trivia(source, cursor);
    int offset = 0;
    if (cursor < source.size()) {
        if (source[cursor] != '+' && source[cursor] != '-') return false;
        negative = source[cursor++] == '-';
        skip_trivia(source, cursor);
        if (!read_digits(negative, offset)) return false;
    }
    skip_trivia(source, cursor);
    if (cursor != source.size()) return false;
    expr = {coefficient, offset};
    return true;
}

/* ── Chrome-valid, engine-unsupported names ("ignorable") ─────────── */
// Measured against Chrome 159 (author stylesheet parse). Only Chrome-valid names belong
// here: a Chrome-invalid name (:-moz-*, :-ms-*, ::-moz-*, :heading, :has-slotted, :first,
// :closed, ::mark, ::cue-region ...) must stay invalid so the whole rule is dropped.

template <size_t N>
static bool name_in(const char* const (&table)[N], std::string_view name) {
    for (const char* entry : table) if (name == entry) return true;
    return false;
}

static const char* const kIgnorablePseudoClasses[] = {
    "focus-visible", "valid", "last-of-type", "only-of-type", "link", "visited", "any-link",
    "target", "target-current", "placeholder-shown", "default", "indeterminate", "required",
    "optional", "in-range", "out-of-range", "user-valid", "user-invalid", "autofill",
    "-webkit-autofill", "fullscreen", "-webkit-full-screen", "-webkit-full-screen-ancestor",
    "-webkit-full-page-media", "-webkit-drag", "modal", "open", "popover-open", "host",
    "defined", "scope", "current", "past", "future", "paused", "playing", "muted", "seeking",
    "buffering", "stalled", "picture-in-picture", "volume-locked", "xr-overlay",
    "active-view-transition",
};
// Functional forms whose argument is only checked for balance.
static const char* const kIgnorablePseudoClassFunctions[] = {
    "host", "host-context", "lang", "dir", "state", "-webkit-any", "active-view-transition-type",
};
// Valid bare, invalid with an argument.
static const char* const kIgnorablePseudoElements[] = {
    "first-line", "placeholder", "selection", "file-selector-button", "marker", "backdrop",
    "target-text", "spelling-error", "grammar-error", "scroll-marker", "scroll-marker-group",
    "details-content", "checkmark", "picker-icon", "column", "view-transition",
};
// Valid only with an argument (::cue takes both, handled separately).
static const char* const kIgnorablePseudoElementFunctions[] = {
    "part", "slotted", "highlight", "scroll-button", "picker", "view-transition-group",
    "view-transition-image-pair", "view-transition-old", "view-transition-new",
};
// Pseudo-classes Chrome accepts after ::-webkit-*, ::file-selector-button and ::part().
static const char* const kUserActionAfterElement[] = {
    "hover", "active", "focus", "focus-within", "focus-visible", "enabled", "disabled",
    "checked", "horizontal", "vertical", "decrement", "increment", "start", "end",
    "double-button", "single-button", "no-button", "corner-present", "window-inactive",
};

// 0 = not a Chrome-valid pseudo-element, else the seal the compound keeps after it.
static unsigned char ignorable_pseudo_element_seal(std::string_view name, bool has_body) {
    if (name.size() > 8 && name.substr(0, 8) == "-webkit-")
        return has_body ? SEAL_NONE : SEAL_USER_ACTION;
    if (name == "cue") return SEAL_STRICT;
    if (!has_body && name_in(kIgnorablePseudoElements, name))
        return name == "file-selector-button" ? SEAL_USER_ACTION : SEAL_STRICT;
    if (has_body && name_in(kIgnorablePseudoElementFunctions, name))
        return name == "part" ? SEAL_USER_ACTION : SEAL_STRICT;
    return SEAL_NONE;
}

// Accept an unsupported-but-Chrome-valid pseudo-class: consumed as a placeholder, branch dropped.
static bool accept_ignorable_pseudo(parser_s& p, pseudo_selector_s& pseudo) {
    if (!p.context.ignorable) return false;
    *p.context.ignorable = true;
    pseudo.kind = PSEUDO_ROOT; // never published: the owning branch is discarded
    pseudo.state = PSEUDO_STATE_NONE;
    return true;
}

// "<An+B> of <selector-list>" (Selectors 4). The nth part is validated, the list is not.
static bool nth_with_of_clause(std::string_view body) {
    for (size_t i = 0; i + 4 <= body.size(); ++i) {
        if (!is_css_space(body[i]) || !is_css_space(body[i + 3])) continue;
        if (!aether::ascii_iequals(body.substr(i + 1, 2), "of")) continue;
        nth_expression_s ignored;
        std::string_view rest = body.substr(i + 4);
        size_t cursor = 0;
        skip_trivia(rest, cursor);
        return cursor < rest.size() && try_parse_nth(body.substr(0, i), ignored);
    }
    return false;
}

/* ── Pseudo selector parser ───────────────────────────────────────── */

static bool try_parse_pseudo(parser_s& p, pseudo_selector_s& pseudo,
                             specificity_s& spec, selector_dependency_t& deps) {
    // The caller consumed the colon and any comments, and handled a second colon.
    // Pseudo names are ASCII-insensitive after CSS escape decoding, not their arguments.
    auto name = aether::ascii_lowercase(p.read_identifier());
    if (name.empty()) return false;

    std::string_view body;
    bool has_body = false;
    if (!p.eof() && p.peek() == '(') {
        if (!p.peek_balanced_body(body)) return false;
        has_body = true;
    }

    /* Try state pseudo-classes */
    style_pseudo_state_t required, forbidden;
    if (try_map_state(name, required, forbidden)) {
        if (has_body) return false;
        if (required != PSEUDO_STATE_NONE) {
            pseudo.kind  = PSEUDO_REQUIRED_STATE;
            pseudo.state = required;
        } else {
            pseudo.kind  = PSEUDO_FORBIDDEN_STATE;
            pseudo.state = forbidden;
        }
        spec = spec + specificity_s{0, 1, 0};
        deps = deps | SELECTOR_DEP_SELF_STATE;
        return true;
    }

    if (!has_body) {
        pseudo_selector_kind_t kind;
        selector_dependency_t dep = SELECTOR_DEP_NONE;
        if      (name == "root")        { kind = PSEUDO_ROOT; }
        else if (name == "empty")       { kind = PSEUDO_EMPTY; dep = SELECTOR_DEP_STRUCTURE; }
        else if (name == "first-of-type") { kind = PSEUDO_FIRST_OF_TYPE; dep = SELECTOR_DEP_STRUCTURE; }
        else if (name == "first-child") { kind = PSEUDO_FIRST_CHILD; dep = SELECTOR_DEP_STRUCTURE; }
        else if (name == "last-child")  { kind = PSEUDO_LAST_CHILD; dep = SELECTOR_DEP_STRUCTURE; }
        else if (name == "only-child")  { kind = PSEUDO_ONLY_CHILD; dep = SELECTOR_DEP_STRUCTURE; }
        else {
            return name_in(kIgnorablePseudoClasses, name) && accept_ignorable_pseudo(p, pseudo);
        }
        pseudo.kind  = kind;
        pseudo.state = PSEUDO_STATE_NONE;
        spec = spec + specificity_s{0, 1, 0};
        deps = deps | dep;
        return true;
    }

    /* :nth-child(an+b) */
    if (name == "nth-child") {
        nth_expression_s nth;
        if (!try_parse_nth(body, nth))
            return nth_with_of_clause(body) && accept_ignorable_pseudo(p, pseudo);
        pseudo.kind = PSEUDO_NTH_CHILD;
        pseudo.nth  = nth;
        spec = spec + specificity_s{0, 1, 0};
        deps = deps | SELECTOR_DEP_STRUCTURE;
        return true;
    }

    /* :is() :where() :not() :has() */
    if (name == "is" || name == "where" || name == "not" || name == "has") {
        std::vector<compiled_selector_s> nested;
        // not/has require a nonempty, entirely valid list. is/where recover
        // locally and retain a present-empty argument when no branch survives.
        const auto policy = (p.context.strict_profile || name == "not" || name == "has")
            ? selector_list_policy_t::StrictNonEmpty
            : selector_list_policy_t::ForgivingAllowEmpty;
        // HAS forbids pseudo-elements throughout its argument, including logical
        // functions within it. Copy context so neither success nor recovery can
        // change the grammar of the containing selector or its sibling branches.
        auto argument_context = p.context;
        argument_context.nested_selector_argument = true;
        if (argument_context.strict_profile && ++argument_context.depth > 32) return false;
        // Chrome rejects pseudo-elements inside both :has() and :not().
        if (name == "has" || name == "not") argument_context.disallow_pseudo_elements = true;
        // :is()/:where() recover locally: no ignorable bubbling out of them.
        if (name == "is" || name == "where") argument_context.ignorable = nullptr;
        // :has(> x | + x | ~ x) is Chrome-valid but the engine has no relative-anchor matcher:
        // strip the leading combinators, validate the rest, and mark the branch ignorable.
        std::string stripped;
        std::string_view argument = body;
        if (name == "has" && p.context.ignorable) {
            bool relative = false;
            const auto parts = split_top_level(body, ',');
            for (size_t i = 0; i < parts.size(); ++i) {
                size_t cursor = 0;
                skip_trivia(parts[i], cursor);
                if (cursor < parts[i].size() &&
                    (parts[i][cursor] == '>' || parts[i][cursor] == '+' || parts[i][cursor] == '~')) {
                    relative = true;
                    ++cursor;
                }
                if (i) stripped.push_back(',');
                stripped.append(parts[i].substr(cursor));
            }
            if (relative) {
                *p.context.ignorable = true;
                argument = stripped;
            }
        }
        if (!selector_parse_list_view(argument, nested, policy, argument_context)) return false;
        pseudo_selector_kind_t kind;
        if      (name == "is")   kind = PSEUDO_IS;
        else if (name == "where") kind = PSEUDO_WHERE;
        else if (name == "not")  kind = PSEUDO_NOT;
        else                     kind = PSEUDO_HAS;
        pseudo.kind   = kind;
        pseudo.nested = std::make_unique<std::vector<compiled_selector_s>>(std::move(nested));
        if (kind == PSEUDO_WHERE) {
            spec = spec + specificity_s{0, 0, 0};
        } else {
            specificity_s max_spec{};
            for (auto& s : *pseudo.nested)
                if (s.specificity.compare_to(max_spec) > 0) max_spec = s.specificity;
            spec = spec + max_spec;
        }
        selector_dependency_t nested_deps = SELECTOR_DEP_NONE;
        for (auto& s : *pseudo.nested)
            nested_deps = nested_deps | s.dependencies;
        deps = deps | nested_deps;
        if (kind == PSEUDO_HAS) deps = deps | SELECTOR_DEP_DESCENDANT;
        return true;
    }

    // Functional pseudo-classes that are Chrome-valid but have no engine implementation.
    if (name_in(kIgnorablePseudoClassFunctions, name) ||
        ((name == "nth-last-child" || name == "nth-of-type" || name == "nth-last-of-type") &&
         (nth_with_of_clause(body) || [&] { nth_expression_s e; return try_parse_nth(body, e); }())))
        return accept_ignorable_pseudo(p, pseudo);
    return false;
}

/* ── Compound selector parser ─────────────────────────────────────── */

static bool try_parse_compound(parser_s& p, compound_selector_s& compound) {
    bool consumed = false;

    if (!p.eof() && p.peek() == '*') {
        ++p.index;
        consumed = true;
    } else if (would_start_ident_name(p.source, p.index)) {
        compound.type_name = aether::ascii_lowercase(p.read_identifier());
        if (compound.type_name.empty()) return false;
        p.specificity = p.specificity + specificity_s{0, 0, 1};
        consumed = true;
    }

    while (!p.eof()) {
        p.skip_comments();
        char c = p.peek();
        // A terminal pseudo-element ends the compound (Chrome: ::before.x, ::before[x],
        // ::placeholder#i are invalid); only its pseudo-class allow-list may follow.
        if (p.sealed != SEAL_NONE && (c == '#' || c == '.' || c == '[')) return false;
        if (c == '#') {
            ++p.index;
            auto val = p.read_hash_id();
            if (val.empty()) return false;
            compound.ids.push_back(std::move(val));
            p.specificity = p.specificity + specificity_s{1, 0, 0};
            p.dependencies = p.dependencies | SELECTOR_DEP_SELF_ID;
            consumed = true;
        } else if (c == '.') {
            ++p.index;
            p.skip_comments();
            auto val = p.read_identifier();
            if (val.empty()) return false;
            compound.classes.push_back(std::move(val));
            p.specificity = p.specificity + specificity_s{0, 1, 0};
            p.dependencies = p.dependencies | SELECTOR_DEP_SELF_CLASS;
            consumed = true;
        } else if (c == '[') {
            attribute_selector_s attr;
            if (!try_parse_attribute(p, attr)) return false;
            compound.attributes.push_back(std::move(attr));
            p.specificity = p.specificity + specificity_s{0, 1, 0};
            p.dependencies = p.dependencies | SELECTOR_DEP_SELF_ATTRIBUTE;
            consumed = true;
        } else if (c == ':') {
            ++p.index;
            p.skip_comments();
            const size_t pseudo_name_start = p.index;
            const bool double_colon = p.peek() == ':';
            // CSS2 legacy single-colon elements (:first-letter :before :after :first-line)
            // are pseudo-elements with pseudo-element specificity.
            bool legacy_element = false;
            if (!double_colon) {
                const auto legacy = aether::ascii_lowercase(p.read_identifier());
                legacy_element = legacy == "first-letter" || legacy == "before" ||
                                 legacy == "after" || legacy == "first-line";
                p.index = pseudo_name_start;
            }
            if (p.sealed != SEAL_NONE) {
                if (double_colon || legacy_element || p.sealed != SEAL_USER_ACTION) return false;
                const auto after = aether::ascii_lowercase(p.read_identifier());
                if (!name_in(kUserActionAfterElement, after)) return false;
                if (!p.eof() && p.peek() == '(') return false;
                consumed = true;
                continue;
            }
            if (double_colon || legacy_element) {
                if (p.context.disallow_pseudo_elements ||
                    p.pseudo_element != aether_pseudo_element_t::none) return false;
                if (double_colon) ++p.index;
                p.skip_comments();
                auto name = aether::ascii_lowercase(p.read_identifier());
                if (name == "before" || name == "after") {
                    p.pseudo_element = name == "before" ? aether_pseudo_element_t::before
                                                        : aether_pseudo_element_t::after;
                    p.sealed = SEAL_STRICT;
                } else if (name == "first-letter") {
                    if (p.context.nested_selector_argument) return false;
                    p.pseudo_element = aether_pseudo_element_t::first_letter;
                } else if (name == "-webkit-scrollbar" && p.context.ignorable && !p.context.nested_selector_argument &&
                           !(!p.eof() && p.peek() == '(')) {
                    // SCROLL-GUTTER. A trailing :vertical / :horizontal is a qualifier that Blink applies when a plain
                    // ::-webkit-scrollbar rule matches the element too; any other user-action pseudo-class keeps the
                    // old behaviour (Chrome-valid, never matches here, the branch is dropped) so a selector list
                    // is never invalidated (core/layout/custom_scrollbar.cc:60-72, computed_style.cc:2514).
                    const size_t after_name = p.index;
                    bool plain = true;
                    unsigned char qualifier = 0;
                    if (!p.eof() && p.peek() == ':') {
                        plain = false;
                        ++p.index;
                        if (!p.eof() && p.peek() != ':') {
                            const auto state = aether::ascii_lowercase(p.read_identifier());
                            if ((state == "vertical" || state == "horizontal") && (p.eof() || p.peek() != '(')) {
                                p.skip_trivia();
                                if (p.eof()) { plain = true; qualifier = state == "vertical" ? 1 : 2; }
                            }
                        }
                        if (!plain) p.index = after_name;
                    }
                    if (plain) {
                        p.pseudo_element = aether_pseudo_element_t::webkit_scrollbar;
                        p.pseudo_qualifier = qualifier;
                        if (qualifier) p.specificity = p.specificity + specificity_s{0, 1, 0}; // the pseudo-class
                        p.sealed = SEAL_STRICT;
                    } else {
                        *p.context.ignorable = true;
                        p.sealed = SEAL_USER_ACTION;
                    }
                } else if (p.context.ignorable) {
                    std::string_view body;
                    bool has_body = false;
                    if (!p.eof() && p.peek() == '(') {
                        if (!p.peek_balanced_body(body)) return false;
                        has_body = true;
                    }
                    const unsigned char seal = ignorable_pseudo_element_seal(name, has_body);
                    if (seal == SEAL_NONE) return false;
                    *p.context.ignorable = true;
                    p.sealed = seal;
                } else {
                    return false;
                }
                // Pseudo-elements have type-selector specificity.
                p.specificity = p.specificity + specificity_s{0, 0, 1};
                consumed = true;
                // ::before/::after/::first-letter end the compound; ignorable elements
                // continue only for their pseudo-class allow-list.
                if (p.pseudo_element != aether_pseudo_element_t::none) return true;
                continue;
            }
            pseudo_selector_s pseudo;
            specificity_s pseudo_spec{};
            selector_dependency_t pseudo_deps = SELECTOR_DEP_NONE;
            if (!try_parse_pseudo(p, pseudo, pseudo_spec, pseudo_deps)) return false;
            compound.pseudos.push_back(std::move(pseudo));
            p.specificity = p.specificity + pseudo_spec;
            p.dependencies = p.dependencies | pseudo_deps;
            consumed = true;
        } else {
            break;
        }
    }

    return consumed;
}

/* ── Selector parser (matches C# Parser.TryParse) ────────────────── */

static bool selector_parse_core(parser_s& p, compiled_selector_s& out) {
    std::vector<compound_selector_s> compounds;
    std::vector<selector_combinator_t> combinators;

    p.skip_trivia();
    while (!p.eof()) {
        compound_selector_s compound;
        if (!try_parse_compound(p, compound)) return false;
        compounds.push_back(std::move(compound));

        bool had_ws = p.skip_trivia();
        // ::before and ::after terminate a selector. They represent a generated child of the
        // element matched by the final compound, not an intermediate selector step.
        if ((p.pseudo_element != aether_pseudo_element_t::none || p.sealed != SEAL_NONE) && !p.eof())
            return false;
        if (p.eof()) break;

        selector_combinator_t comb;
        char c = p.peek();
        if      (c == '>') comb = COMB_CHILD;
        else if (c == '+') comb = COMB_ADJACENT_SIBLING;
        else if (c == '~') comb = COMB_GENERAL_SIBLING;
        else if (had_ws)   comb = COMB_DESCENDANT;
        else return false;

        if (c == '>' || c == '+' || c == '~') {
            ++p.index;
            p.skip_trivia();
        }
        if (p.eof()) return false;

        combinators.push_back(comb);
        if (comb == COMB_DESCENDANT || comb == COMB_CHILD)
            p.dependencies = p.dependencies | SELECTOR_DEP_ANCESTOR;
        else if (comb == COMB_ADJACENT_SIBLING || comb == COMB_GENERAL_SIBLING)
            p.dependencies = p.dependencies | SELECTOR_DEP_SIBLING;
    }

    if (compounds.empty()) return false;

    /* Build steps right-to-left (matches C# reversed iteration) */
    out.steps.reserve(compounds.size());
    for (int i = static_cast<int>(compounds.size()) - 1; i >= 0; --i) {
        selector_step_s step;
        step.compound = std::move(compounds[i]);
        step.relation_to_next = (i > 0) ? combinators[i - 1] : COMB_NONE;
        out.steps.push_back(std::move(step));
    }

    /* Anchor from rightmost compound (index 0 after reversal = original last) */
    auto& rightmost = out.steps[0].compound;
    // Any match satisfies the first direct ID; nested IDs are not subject anchors.
    out.anchor.id        = rightmost.ids.empty() ? std::string() : rightmost.ids.front();
    out.anchor.class_name = rightmost.classes.empty() ? std::string() : rightmost.classes[0];
    out.anchor.type_name  = rightmost.type_name;

    out.specificity   = p.specificity;
    out.dependencies  = p.dependencies;
    out.pseudo_element = p.pseudo_element;
    out.pseudo_qualifier = p.pseudo_qualifier;
    return true;
}

/* ── Parse list (comma-separated, for nested :is/:where/:not/:has) ─ */

static bool selector_parse_list_view(std::string_view source, std::vector<compiled_selector_s>& out,
                                     selector_list_policy_t policy, selector_parse_context_s context) {
    auto parts = split_top_level(source, ',');
    std::vector<compiled_selector_s> parsed;
    for (auto& part : parts) {
        compiled_selector_s sel;
        parser_s sub{part, 0, {}, SELECTOR_DEP_NONE};
        sub.context = context;
        bool branch_ignorable = false;
        const bool rule_policy = policy == selector_list_policy_t::RuleNonForgiving;
        if (rule_policy) sub.context.ignorable = &branch_ignorable;
        const bool valid = !part.empty() && selector_parse_core(sub, sel);
        sub.skip_trivia();
        if (!valid || !sub.eof()) {
            if (context.discarded) *context.discarded = true;
            if (policy != selector_list_policy_t::ForgivingNonEmpty &&
                policy != selector_list_policy_t::ForgivingAllowEmpty) return false;
            continue;
        }
        if (rule_policy && branch_ignorable) { // Chrome-valid, never matches here
            if (context.discarded) *context.discarded = true;
            continue;
        }
        parsed.push_back(std::move(sel));
    }
    if (parsed.empty() && policy != selector_list_policy_t::ForgivingAllowEmpty &&
        policy != selector_list_policy_t::RuleNonForgiving) return false;
    // Publish only after the complete list succeeds; preserve the caller's prefix.
    for (auto& sel : parsed) out.push_back(std::move(sel));
    return true;
}

/* ── Public API ───────────────────────────────────────────────────── */

bool selector_parse(const char* source, compiled_selector_s& out) {
    if (!source) return false;
    std::string_view sv(source);
    if (sv.empty()) return false;
    parser_s p{sv, 0, {}, SELECTOR_DEP_NONE};
    if (!selector_parse_core(p, out)) return false;
    out.source = std::string(sv);
    return true;
}

bool selector_parse_list(const char* source, std::vector<compiled_selector_s>& out, bool* discarded) {
    if (discarded) *discarded = false;
    if (!source) return false;
    std::string_view sv(source);
    if (sv.empty()) return false;
    selector_parse_context_s context;
    context.discarded = discarded;
    return selector_parse_list_view(sv, out, selector_list_policy_t::ForgivingNonEmpty, context);
}

bool selector_parse_rule_prelude(const char* source, std::vector<compiled_selector_s>& out, bool* discarded) {
    if (discarded) *discarded = false;
    if (!source) return false;
    std::string_view sv(source);
    if (sv.empty()) return false;
    selector_parse_context_s context;
    context.discarded = discarded;
    return selector_parse_list_view(sv, out, selector_list_policy_t::RuleNonForgiving, context);
}

// This opt-in harness wrapper does not alter the forgiving runtime API.
bool selector_parse_list_strict_profile(std::string_view source,
    std::vector<compiled_selector_s>& out) {
    if (source.empty() || source.size() > 65536 || source.find('\0') != std::string_view::npos) return false;
    std::vector<compiled_selector_s> candidate;
    selector_parse_context_s context;
    context.strict_profile = true;
    if (!selector_parse_list_view(source, candidate, selector_list_policy_t::StrictNonEmpty, context)) return false;
    out.swap(candidate);
    return true;
}

bool selector_profile_supported(std::string_view source) {
    std::vector<compiled_selector_s> candidate;
    return selector_parse_list_strict_profile(source, candidate);
}
