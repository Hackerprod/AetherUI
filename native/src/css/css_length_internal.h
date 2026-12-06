#pragma once

#include <aether/aether.h>
#include <string_view>

namespace aether::css {

// Maps a CSS length unit identifier (ASCII case-insensitive) to the public
// unit enum. dvh/svh/lvh and dvw/svw/lvw alias VH/VW: the engine has a single
// static viewport, for which the CSS Values 4 viewport variants are equal.
// d/s/l-prefixed vmin/vmax alias VMIN/VMAX. Header-inline on purpose: the
// numeric-only parser regression compiles this without Core.
inline bool css_unit_from_ident(std::string_view ident, aether_css_unit_t& out) {
    char text[8];
    if (ident.empty() || ident.size() >= sizeof text) return false;
    for (size_t i = 0; i < ident.size(); ++i) {
        const char c = ident[i];
        text[i] = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }
    text[ident.size()] = '\0';
    const std::string_view unit(text, ident.size());
    if (unit == "px") { out = AETHER_CSS_UNIT_PX; return true; }
    if (unit == "em") { out = AETHER_CSS_UNIT_EM; return true; }
    if (unit == "rem") { out = AETHER_CSS_UNIT_REM; return true; }
    std::string_view viewport = unit;
    if (viewport.size() > 2 && (viewport[0] == 'd' || viewport[0] == 's' || viewport[0] == 'l'))
        viewport.remove_prefix(1);
    if (viewport == "vw") { out = AETHER_CSS_UNIT_VW; return true; }
    if (viewport == "vh") { out = AETHER_CSS_UNIT_VH; return true; }
    if (viewport == "vmin") { out = AETHER_CSS_UNIT_VMIN; return true; }
    if (viewport == "vmax") { out = AETHER_CSS_UNIT_VMAX; return true; }
    return false;
}

enum class calc_value_kind_e { number, length };

struct calc_value_s {
    calc_value_kind_e kind = calc_value_kind_e::number;
    double number = 0.0;
    aether_css_length length = aether_css_length_zero();
};

// Parses a complete CSS numeric literal without coercing Number to Length.
bool try_parse_numeric_literal(std::string_view source, calc_value_s& output, double* original_number = nullptr);

// Evaluates a complete calc expression without coercing its resulting kind.
// allow_nested_calc (opt-in, default off) accepts "calc(" as a parenthesised
// group inside the expression, as Tailwind's divide-*/space-* utilities emit.
bool try_parse_calc(std::string_view source, calc_value_s& output, bool allow_nested_calc = false);

// Same grammar and results as aether_css_length_try_parse, with optional nested
// calc(). Not part of the public ABI.
AETHER_API bool try_parse_length(const char* input, aether_css_length* out, bool allow_nested_calc);

} // namespace aether::css
