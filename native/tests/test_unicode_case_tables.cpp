// TT commit 1: the generated Unicode 15.1 case tables (src/css/unicode_case_tables.inc) through the lookups in
// src/css/unicode_case.h. A stale or hand-edited table fails the full-domain checksum, which the generator
// (native/scripts/gen_unicode_case_tables.py) computes from CPython's str.upper/lower/title over every code point.
#include "../src/css/unicode_case.h"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <vector>

using namespace aether::unicode_case;

static unsigned checks = 0;
static void require(bool value, const char* message) {
    ++checks;
    if (!value) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}

using cps = std::vector<uint32_t>;
static cps run(size_t (*fn)(uint32_t, uint32_t[3]), uint32_t cp) {
    uint32_t out[3] = {0, 0, 0};
    const size_t n = fn(cp, out);
    return cps(out, out + n);
}

int main() {
    // Whole-domain agreement with Python 3.13 / Unicode 15.1.0 (value embedded by the generator).
    require(compute_checksum() == table_checksum, "table checksum must equal the generator's Python-derived value");

    // Sorted, non-overlapping tables (binary search preconditions).
    for (size_t i = 1; i < sizeof(upper_ranges) / sizeof(upper_ranges[0]); ++i)
        require(upper_ranges[i - 1].last < upper_ranges[i].first, "upper ranges sorted");
    for (size_t i = 1; i < sizeof(lower_ranges) / sizeof(lower_ranges[0]); ++i)
        require(lower_ranges[i - 1].last < lower_ranges[i].first, "lower ranges sorted");
    for (size_t i = 1; i < sizeof(upper_special) / sizeof(upper_special[0]); ++i)
        require(upper_special[i - 1].cp < upper_special[i].cp, "upper special sorted");
    for (size_t i = 1; i < sizeof(title_override) / sizeof(title_override[0]); ++i)
        require(title_override[i - 1].cp < title_override[i].cp, "title override sorted");
    for (size_t i = 1; i < sizeof(cased_ranges) / sizeof(cased_ranges[0]); ++i)
        require(cased_ranges[i - 1].last < cased_ranges[i].first, "cased sorted");
    for (size_t i = 1; i < sizeof(ignorable_ranges) / sizeof(ignorable_ranges[0]); ++i)
        require(ignorable_ranges[i - 1].last < ignorable_ranges[i].first, "ignorable sorted");

    // Spot checks (Chrome 159 / ICU oracle values, see work/TT/proposal.md section 4).
    require(run(to_upper, 0xE9) == cps{0xC9}, "e acute upper");
    require(run(to_upper, 0xF1) == cps{0xD1}, "n tilde upper");
    require(run(to_upper, 0xFF) == cps{0x178}, "y diaeresis upper");
    require(run(to_upper, 0xB5) == cps{0x39C}, "micro sign upper is Greek capital mu");
    require(run(to_upper, 0x1E83) == cps{0x1E82}, "w acute (Latin Extended Additional) upper");
    require(run(to_upper, 0x155) == cps{0x154}, "r acute (Latin Extended-A) upper");
    require(run(to_upper, 0xDF) == cps({0x53, 0x53}), "sharp s upper is SS");
    require(run(to_upper, 0xFB03) == cps({0x46, 0x46, 0x49}), "ffi ligature upper is FFI");
    require(run(to_upper, 0x149) == cps({0x2BC, 0x4E}), "n preceded by apostrophe upper");
    require(run(to_upper, 0x17F) == cps{0x53}, "long s upper");
    require(run(to_upper, 0x131) == cps{0x49}, "dotless i upper");
    require(run(to_upper, 0x10D0) == cps{0x1C90}, "Georgian Mkhedruli upper is Mtavruli");
    require(run(to_upper, 0x1F80) == cps({0x1F08, 0x399}), "Greek alpha psili ypogegrammeni upper");
    require(run(to_upper, 0x3C2) == cps{0x3A3}, "final sigma upper");
    require(run(to_upper, 0x44F) == cps{0x42F}, "Cyrillic ya upper");
    require(run(to_lower, 0xC9) == cps{0xE9}, "E acute lower");
    require(run(to_lower, 0x130) == cps({0x69, 0x307}), "capital I with dot lower is i + combining dot");
    require(run(to_lower, 0x3A3) == cps{0x3C3}, "Sigma lower (context-free) is sigma");
    require(run(to_lower, 0x212A) == cps{0x6B}, "Kelvin sign lower is k");
    require(run(to_lower, 0x212B) == cps{0xE5}, "Angstrom sign lower is a ring");
    require(run(to_lower, 0x1C90) == cps{0x10D0}, "Mtavruli lower");
    require(run(to_lower, 0xDF) == cps{0xDF}, "sharp s lower unchanged");
    require(run(to_title, 0x1C6) == cps{0x1C5}, "dz caron digraph title is Dz");
    require(run(to_title, 0xDF) == cps({0x53, 0x73}), "sharp s title is Ss");
    require(run(to_title, 0xFB01) == cps({0x46, 0x69}), "fi ligature title is Fi");
    require(run(to_title, 0xE9) == cps{0xC9}, "e acute title");
    require(run(to_title, 'a') == cps{'A'}, "ascii title");
    require(run(to_upper, 0x20) == cps{0x20}, "space");
    require(run(to_upper, 0x10FFFF) == cps{0x10FFFF}, "last code point");
    require(run(to_upper, 0xF00C) == cps{0xF00C}, "private use unchanged");

    // Final_Sigma context properties.
    require(is_cased('A') && is_cased('a') && is_cased(0x3A3) && is_cased(0x1C5), "cased letters (Lu, Ll, Lt)");
    require(!is_cased(' ') && !is_cased('1') && !is_cased(0x5D0), "uncased: space, digit, Hebrew alef");
    require(is_case_ignorable('\'') && is_case_ignorable('.') && is_case_ignorable(0x301) && is_case_ignorable(0x2019) &&
            is_case_ignorable(0x2B0), "case ignorable: apostrophe, full stop, combining acute, right quote, modifier h");
    require(!is_case_ignorable('A') && !is_case_ignorable(' ') && !is_case_ignorable('-'),
            "not case ignorable: letter, space, hyphen");

    std::printf("unicode-case-tables checks=%u failures=0\n", checks);
    return 0;
}
