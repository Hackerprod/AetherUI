// P0-06b phase 1: pure tests of the Chrome-parity line-break opportunity helper (no engine, no host).
#include "../src/layout/line_break.h"
#include "../src/layout/inline_break.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace lb = aether::line_break;
#define REQUIRE(condition) do { if (!(condition)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); std::abort(); } } while (false)

static std::string u8(std::initializer_list<uint32_t> cps) {
    std::string out;
    for (uint32_t cp : cps) {
        if (cp < 0x80) out += char(cp);
        else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
        else { out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 0x3F)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
    }
    return out;
}
static std::vector<uint32_t> ops(const std::string& s, bool keep_all = false) {
    std::vector<uint32_t> out;
    lb::opportunities(s, {keep_all}, out);
    REQUIRE(lb::has_opportunity(s, {keep_all}) == !out.empty());
    return out;
}
// `a-|b` notation: '|' marks an opportunity (not part of the text).
static std::string mark(const std::string& s, bool keep_all = false) {
    std::string out;
    const auto o = ops(s, keep_all);
    size_t k = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (k < o.size() && o[k] == i) { out += '|'; ++k; }
        out += s[i];
    }
    return out;
}
static std::string dir() { return AETHER_LB_TEST_DATA; }

static void golden() {
    std::ifstream in(dir() + "/line_break_golden.tsv");
    REQUIRE(in.good());
    std::string line;
    int rows = 0;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        const auto tab = line.find('\t');
        const std::string hex = line.substr(0, tab);
        std::string text;
        for (size_t i = 0; i + 1 < hex.size(); i += 2) text += char(std::stoi(hex.substr(i, 2), nullptr, 16));
        std::vector<uint32_t> expected;
        if (tab != std::string::npos) {
            std::stringstream offsets(line.substr(tab + 1));
            std::string item;
            while (std::getline(offsets, item, ',')) if (!item.empty()) expected.push_back(uint32_t(std::stoul(item)));
        }
        const auto got = ops(text);
        if (got != expected) { std::fprintf(stderr, "golden mismatch row %d: %s\n", rows, hex.c_str()); }
        REQUIRE(got == expected);
        ++rows;
    }
    REQUIRE(rows >= 700);
}

static void ascii_matrix() {
    std::ifstream in(dir() + "/ascii_line_break_pairs.txt");
    REQUIRE(in.good());
    std::string line;
    int row = 0;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        REQUIRE(line.size() == 94);
        for (int col = 0; col < 94; ++col) {
            const std::string text = std::string("a") + char(0x21 + row) + char(0x21 + col) + "a";
            const auto got = ops(text);
            unsigned mask = 0;
            for (const auto o : got) mask |= 1u << (o - 1);
            if (mask != unsigned(line[col] - '0')) std::fprintf(stderr, "pair %c%c\n", 0x21 + row, 0x21 + col);
            REQUIRE(mask == unsigned(line[col] - '0'));
        }
        ++row;
    }
    REQUIRE(row == 94);
    // the same table with a digit in front is identical in Chrome (only the hyphen/digit rule looks one character back)
    for (int r = 0; r < 94; ++r) for (int c = 0; c < 94; ++c) {
        const std::string a = std::string("a") + char(0x21 + r) + char(0x21 + c) + "a", b = std::string("1") + char(0x21 + r) + char(0x21 + c) + "a";
        REQUIRE(ops(a) == ops(b));
    }
}

static void ascii_rules() {
    REQUIRE(mark("a-1") == "a-|1");
    REQUIRE(mark("1-2") == "1-|2");
    REQUIRE(mark("1e-5") == "1e-|5");
    REQUIRE(mark("2024-01-02") == "2024-|01-|02");
    REQUIRE(mark("-5") == "-5");                     // word start (` -5`): no break
    REQUIRE(mark("x=-5") == "x=-5");
    REQUIRE(mark("a:-5") == "a:-5");
    REQUIRE(mark("(-5)") == "(-5)");
    REQUIRE(mark("a/-5") == "a/-5");
    REQUIRE(mark("--5") == "-|-5");
    REQUIRE(mark(u8({0xE9, '-', '1'})) == u8({0xE9, '-', '1'}));   // e-acute before the hyphen: no break
    REQUIRE(mark("a--5") == "a-|-5");
    REQUIRE(mark("-a") == "-|a");                    // `x -a`: the ASCII table has no word-initial exception
    REQUIRE(mark("(-a)") == "(-|a)");
    REQUIRE(mark("foo-bar") == "foo-|bar");
    REQUIRE(mark("foo--bar") == "foo-|-|bar");
    REQUIRE(mark("a?b") == "a?|b");
    REQUIRE(mark("a??b") == "a??|b");
    REQUIRE(mark("a!b") == "a!b");
    REQUIRE(mark("(a)(b)") == "(a)|(b)");
    // no opportunity at / \ . : & = , ; % # _ @ $ between ASCII characters
    for (const char* word : {"/usr/local/bin/some_tool", "https://example.com/path/to/page.html", "C:\\Users\\Admin\\file", "a/b/c/d/e",
                             "10/20/2024", "1,234.56", "12:30:45", "v1.2.3", "$1,000.00", "50%", "a&b=c;d#e_f@g", "a.b.c"})
        REQUIRE(ops(word).empty());
    REQUIRE(mark("/usr/local/bin/some-tool") == "/usr/local/bin/some-|tool");
    REQUIRE(mark("https://a.b/c-d?x=1&y=2") == "https://a.b/c-|d?|x=1&y=2");
    REQUIRE(mark("C:\\Program\\My-App\\bin") == "C:\\Program\\My-|App\\bin");
}

static void non_ascii() {
    REQUIRE(mark(u8({'a', 0x2014, 'b'})) == u8({'a', '|', 0x2014, '|', 'b'}));          // em dash breaks both sides
    REQUIRE(mark(u8({'a', 0x2026, 'b'})) == u8({'a', 0x2026, '|', 'b'}));               // ellipsis, break after
    REQUIRE(mark(u8({'a', 0x200B, 'b'})) == u8({'a', 0x200B, '|', 'b'}));               // ZWSP
    REQUIRE(mark(u8({'a', 0x2010, 'b'})) == u8({'a', 0x2010, '|', 'b'}));
    REQUIRE(mark(u8({'a', 0x2013, 'b'})) == u8({'a', 0x2013, '|', 'b'}));
    REQUIRE(ops(u8({'a', 0x00A0, 'b'})).empty());                                       // NBSP
    REQUIRE(ops(u8({'a', 0x2011, 'b'})).empty());                                       // non-breaking hyphen
    REQUIRE(ops(u8({'a', 0x2060, 'b'})).empty());                                       // word joiner
    REQUIRE(mark(u8({'a', 0x3000, 'b'})) == u8({'a', 0x3000, '|', 'b'}));               // ideographic space
    REQUIRE(mark(u8({0x6F22, 0x5B57, 0x65E5})) == u8({0x6F22, '|', 0x5B57, '|', 0x65E5}));
    REQUIRE(mark(u8({0x6F22, 0x3001, 0x5B57})) == u8({0x6F22, 0x3001, '|', 0x5B57}));   // closing punctuation stays with its character
    REQUIRE(mark(u8({0x3042, 0x3063, 0x3044})) == u8({0x3042, '|', 0x3063, '|', 0x3044}));   // small kana break (CJ == ID)
    REQUIRE(mark(u8({0xD55C, 0xAE00})) == u8({0xD55C, '|', 0xAE00}));                    // Hangul syllables
    REQUIRE(mark(u8({'a', 'b', 0x6F22, 'c', 'd'})) == u8({'a', 'b', '|', 0x6F22, '|', 'c', 'd'}));
    REQUIRE(ops(u8({0xE9, '/', 'a'})).empty());                                         // e-acute / a: none
    REQUIRE(mark(u8({'a', '/', 0xE9})) == u8({'a', '/', '|', 0xE9}));
    // a word-initial hyphen before a non-ASCII letter takes no break (ICU path); the ASCII path does (`x -a`)
    REQUIRE(ops(u8({'-', 0xE9})).empty());
    // soft hyphen stays AL: documented as out of scope
    REQUIRE(ops(u8({'a', 'b', 0xAD, 'c', 'd'})).empty());
}

static void keep_all() {
    const auto text = u8({0x6F22, 0x5B57, 0x65E5, 0x672C, '-', 'a', 'b', 0x8A9E, 0x6F22});
    REQUIRE(mark(text, false) == u8({0x6F22, '|', 0x5B57, '|', 0x65E5, '|', 0x672C, '-', '|', 'a', 'b', '|', 0x8A9E, '|', 0x6F22}));
    REQUIRE(mark(text, true) == u8({0x6F22, 0x5B57, 0x65E5, 0x672C, '-', '|', 'a', 'b', 0x8A9E, 0x6F22}));
    REQUIRE(mark("foo-bar", true) == "foo-|bar");                                       // ASCII unchanged
}

static void classes() {
    using C = lb::line_class;
    REQUIRE(lb::line_break_class(0x2014) == C::B2);
    REQUIRE(lb::line_break_class(0x3002) == C::CL);
    REQUIRE(lb::line_break_class(0x300C) == C::OP);
    REQUIRE(lb::line_break_class(0x200B) == C::ZW);
    REQUIRE(lb::line_break_class(0x00A0) == C::GL);
    REQUIRE(lb::line_break_class(0x2011) == C::GL);
    REQUIRE(lb::line_break_class(0xAC00) == C::H2);
    REQUIRE(lb::line_break_class(0xAC01) == C::H3);
    REQUIRE(lb::line_break_class(0x3400) == C::ID);       // CJK extension A, unassigned areas included
    REQUIRE(lb::line_break_class(0x4E00) == C::ID);
    REQUIRE(lb::line_break_class(0x20000) == C::ID);
    REQUIRE(lb::line_break_class(0x3041) == C::ID);       // small kana: CJ resolved to ID
    REQUIRE(lb::line_break_class('a') == C::AL);
    REQUIRE(lb::line_break_class('-') == C::HY);
    REQUIRE(lb::line_break_class(0xE9) == C::AL);
    REQUIRE(lb::line_break_class(0xAD) == C::AL);
    // misses, surrogates and out of range values are AL and never throw
    REQUIRE(lb::line_break_class(0xD800) == C::AL);
    REQUIRE(lb::line_break_class(0x110000) == C::AL);
    REQUIRE(lb::line_break_class(0xFFFFFFFF) == C::AL);
    REQUIRE(lb::line_break_class(0) == C::AL);
    REQUIRE(lb::line_break_table_valid());
}

static void cluster_boundaries_and_malformed() {
    // every opportunity of every golden-like mixed word is a UAX #29 cluster end
    const std::vector<std::string> words = {
        u8({'a', 0x0301, '-', 'b', 0x0301}), u8({0x6F22, 0x0301, 0x5B57}), u8({'a', 0x200D, 0x2014, 'b'}),
        u8({0x1F468, 0x200D, 0x1F469, '-', 'x'}), u8({0xD55C, 0xAE00, 0x6F22}), u8({'a', 0xFE0F, '-', 'b'})};
    for (const auto& word : words) {
        std::vector<uint32_t> ends;
        aether::text_break::cluster_ends(word, ends);
        for (const auto offset : ops(word)) REQUIRE(std::find(ends.begin(), ends.end(), offset) != ends.end());
    }
    // malformed UTF-8: no crash, offsets strictly increasing and never inside a valid sequence
    const std::vector<std::string> bad = {"\x80", "\xC3", std::string("a\xE6\xBC", 3), std::string("a\xE6\xBC-b", 5), "\xF0\x9F-a", "\xC0\xAF-1",
        "\xED\xA0\x80-a", std::string("\xE6\xBC\xA2\xE6\xBC", 5), "a\xFF-\xFE" "b", std::string("\xE6\xBC\xA2\x80\xE5\xAD\x97", 7)};
    for (const auto& word : bad) {
        const auto got = ops(word);
        uint32_t last = 0;
        for (const auto o : got) { REQUIRE(o > last && o < word.size()); last = o; }
    }
    // a truncated sequence is never split
    REQUIRE(ops(std::string("a\xE6\xBC", 3)).empty());
    REQUIRE(ops(std::string("\xE6\xBC", 2)).empty());
    // a break between a valid CJK character and a following bad byte is allowed, never inside the sequence
    for (const auto o : ops(std::string("\xE6\xBC\xA2\xE6\xBC", 5))) REQUIRE(o == 3);
}

static void has_opportunity_agrees() {
    std::mt19937 rng(20240601);
    const std::vector<std::string> alphabet = {"a", "B", "1", "-", "?", "(", ")", "/", ".", "$", "\"", "!", "x", u8({0xE9}), u8({0x2014}), u8({0x2026}),
        u8({0x200B}), u8({0xA0}), u8({0x6F22}), u8({0x3042}), u8({0x3001}), u8({0xD55C}), u8({0x0301}), u8({0x2011}), "\x80", "\xE6"};
    for (int i = 0; i < 10000; ++i) {
        std::string word;
        const int n = 1 + int(rng() % 12);
        for (int k = 0; k < n; ++k) word += alphabet[rng() % alphabet.size()];
        for (const bool keep : {false, true}) {
            const auto got = ops(word, keep);
            for (size_t k = 1; k < got.size(); ++k) REQUIRE(got[k] > got[k - 1]);
            for (const auto o : got) REQUIRE(o > 0 && o < word.size());
        }
    }
}

static void linear_cost() {
    std::string big(1 << 20, 'a');
    REQUIRE(!lb::has_opportunity(big, {}));
    REQUIRE(ops(big).empty());
    std::string hyphens;
    for (int i = 0; i < 50000; ++i) hyphens += "ab-";
    std::vector<uint32_t> out;
    lb::opportunities(hyphens, {}, out);
    REQUIRE(out.size() == 49999);
    std::string cjk;
    for (int i = 0; i < 100000; ++i) cjk += u8({0x6F22});
    lb::opportunities(cjk, {}, out);
    REQUIRE(out.size() == 99999);
}

int main() {
    golden();
    ascii_matrix();
    ascii_rules();
    non_ascii();
    keep_all();
    classes();
    cluster_boundaries_and_malformed();
    has_opportunity_agrees();
    linear_cost();
    std::puts("line break helper tests passed");
    return 0;
}
