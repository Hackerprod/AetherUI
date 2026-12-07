// P0-06: pure helper tests (policy flags, UAX #29 clusters over strict UTF-8, fit_prefix, widest_cluster). No engine.
#include "../src/layout/inline_break.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace tb = aether::text_break;
#define REQUIRE(condition) do { if (!(condition)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); std::abort(); } } while (false)

static std::vector<std::string> split(const std::string& text) {
    std::vector<uint32_t> ends;
    tb::cluster_ends(text, ends);
    std::vector<std::string> out;
    size_t begin = 0;
    for (const auto end : ends) { out.push_back(text.substr(begin, end - begin)); begin = end; }
    // concatenating the clusters always reproduces the input, whatever the input is
    std::string joined;
    for (const auto& c : out) joined += c;
    REQUIRE(joined == text);
    return out;
}
static std::string utf8(std::initializer_list<uint32_t> cps) {
    std::string out;
    for (uint32_t cp : cps) {
        if (cp < 0x80) out += char(cp);
        else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
        else { out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 0x3F)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
    }
    return out;
}

static void policies() {
    REQUIRE(!tb::policy_from_bits(0).active());
    const auto all = tb::policy_from_bits(1);               // word-break:break-all
    REQUIRE(all.all_opportunity && !all.emergency && all.min_breaks);
    const auto keep = tb::policy_from_bits(2);              // keep-all: stored, no effect
    REQUIRE(!keep.active() && !keep.min_breaks);
    const auto word = tb::policy_from_bits(3);              // word-break:break-word == overflow-wrap:anywhere
    REQUIRE(!word.all_opportunity && word.emergency && word.min_breaks);
    const auto bw = tb::policy_from_bits(1 << 2);           // overflow-wrap:break-word never reduces min-content
    REQUIRE(!bw.all_opportunity && bw.emergency && !bw.min_breaks);
    const auto any = tb::policy_from_bits(2 << 2);          // anywhere reduces min-content
    REQUIRE(any.emergency && any.min_breaks);
}

static void clusters() {
    REQUIRE(split("").empty());
    REQUIRE(split("abc").size() == 3);
    REQUIRE(split("a\r\nb").size() == 3);                                       // CRLF is one cluster
    REQUIRE(split(utf8({'e', 0x0301, 'e', 0x0301})).size() == 2);                // base + combining mark
    const auto family = utf8({0x1F468, 0x200D, 0x1F469, 0x200D, 0x1F467});      // ZWJ family sequence
    REQUIRE(split(family).size() == 1);
    REQUIRE(split(family + family).size() == 2);
    REQUIRE(split(utf8({0x1F1FA, 0x1F1F8, 0x1F1E9, 0x1F1EA})).size() == 2);     // two flags (RI pairs)
    REQUIRE(split(utf8({0x1F1FA, 0x1F1F8, 0x1F1E9})).size() == 2);              // odd RI run: the third is alone
    REQUIRE(split(utf8({0x1112, 0x1161, 0x11AB})).size() == 1);                  // Hangul L V T syllable
    REQUIRE(split(utf8({0xD55C, 0xAE00})).size() == 2);                          // precomposed Hangul LV / LVT
    REQUIRE(split(utf8({0x6F22, 0x5B57})).size() == 2);                          // CJK ideographs
    REQUIRE(split(utf8({0x1F600, 0x1F3FB})).size() == 1);                        // emoji + skin tone modifier (Extend)
    REQUIRE(split(utf8({0x1F600, 0xFE0F})).size() == 1);                         // emoji + variation selector
    REQUIRE(split(utf8({0x0E01, 0x0E33})).size() == 1);                          // Thai base + SpacingMark
    REQUIRE(split(utf8({0x1F600, 0x1F600})).size() == 2);                        // 4-byte code points, two clusters
    // malformed input: every maximal malformed subsequence is ONE cluster and nothing is lost
    REQUIRE(split(std::string("a\x80" "b")).size() == 3);                        // stray continuation byte
    REQUIRE(split(std::string("a\xE2\x82")).size() == 2);                        // truncated 3-byte sequence
    REQUIRE(split(std::string("a\xC0\xAF" "b")).size() == 4);                    // overlong: C0 and AF are separate
    REQUIRE(split(std::string("\xED\xA0\x80")).size() == 3);                     // UTF-16 surrogate encoded: invalid
    REQUIRE(split(std::string("\xF4\x90\x80\x80")).size() == 4);                 // > U+10FFFF
    REQUIRE(split(std::string("\xFF\xFE")).size() == 2);
    // a valid sequence is never cut inside a code point by a malformed neighbour
    const auto mixed = split(std::string("\xE2\x82") + "\xE2\x82\xAC");
    REQUIRE(mixed.size() == 2 && mixed[1] == "\xE2\x82\xAC");
}

// A linear measurer with an optional per-call wobble; counts its calls.
struct linear_measure {
    float advance = 6.f;
    int* calls = nullptr;
    float wobble = 0.f;
    float operator()(std::string_view text) const {
        if (calls) ++*calls;
        std::vector<uint32_t> ends;
        tb::cluster_ends(text, ends);
        float w = advance * float(ends.size());
        if (wobble != 0.f && (ends.size() % 3) == 0) w += wobble;   // non monotone: every third length is wider
        return w;
    }
};

static void fitting() {
    const std::string text(64, 'A');
    std::vector<uint32_t> ends;
    tb::cluster_ends(text, ends);
    int calls = 0;
    const linear_measure measure{6.f, &calls};
    auto r = tb::fit_prefix(measure, text, ends, 0, 100.f, 6.f);       // 16 clusters = 96, 17 = 102
    REQUIRE(r.clusters == 16 && r.width == 96.f && !r.estimated);
    REQUIRE(calls <= 4);
    calls = 0;
    r = tb::fit_prefix(measure, text, ends, 16, 100.f, 6.f);            // measured from the piece start, not the word start
    REQUIRE(r.clusters == 16 && calls <= 4);
    r = tb::fit_prefix(measure, text, ends, 0, 4.f, 6.f);               // not even the first cluster fits: caller forces one
    REQUIRE(r.clusters == 0);
    r = tb::fit_prefix(measure, text, ends, 0, 1e9f, 6.f);              // limit infinite returns every cluster
    REQUIRE(r.clusters == 64);
    r = tb::fit_prefix(measure, text, ends, 0, 384.f, 6.f);             // equality fits
    REQUIRE(r.clusters == 64 && r.width == 384.f);
    r = tb::fit_prefix(measure, text, ends, 0, 100.f, 0.f);             // unknown average advance still converges
    REQUIRE(r.clusters == 16);
    r = tb::fit_prefix(measure, text, ends, 0, 100.f, 60.f);            // a wildly wrong seed still converges
    REQUIRE(r.clusters == 16);
    r = tb::fit_prefix(measure, text, ends, 64, 100.f, 6.f);            // nothing left
    REQUIRE(r.clusters == 0);
    // the text-only overload (P0-07 usage: any measure callable, no line structure)
    r = tb::fit_prefix(measure, text, 100.f, 6.f);
    REQUIRE(r.clusters == 16);
    // call bound for a long token: at most 2*ceil(log2 n) + 2 from a bad seed
    const std::string long_text(4096, 'A');
    std::vector<uint32_t> long_ends;
    tb::cluster_ends(long_text, long_ends);
    calls = 0;
    r = tb::fit_prefix(measure, long_text, long_ends, 0, 3000.f, 1.f);  // 500 clusters, seeded far too low
    REQUIRE(r.clusters == 500 && calls <= 2 * 12 + 2);
    // non-monotone widths terminate with a boundary that really fits
    const linear_measure wobbly{6.f, nullptr, 1000.f};
    r = tb::fit_prefix(wobbly, text, ends, 0, 100.f, 6.f);
    REQUIRE(r.clusters >= 1 && r.clusters <= 16 && wobbly(std::string_view(text).substr(0, r.clusters)) <= 100.f);
    // a different callable type (a plain function object over a lambda) works the same
    const auto lambda = [](std::string_view s) { return double(s.size()) * 2.0; };
    r = tb::fit_prefix(lambda, std::string_view("abcdefghij"), 7.f, 2.f);
    REQUIRE(r.clusters == 3);
}

static void budget() {
    const std::string text(2000, 'A');
    std::vector<uint32_t> ends;
    tb::cluster_ends(text, ends);
    int calls = 0;
    const linear_measure measure{6.f, &calls};
    tb::break_budget budget;
    budget.calls = 0;                                       // exhausted: zero host calls, estimate from the average
    auto r = tb::fit_prefix(measure, text, ends, 0, 100.f, 6.f, &budget);
    REQUIRE(calls == 0 && r.estimated && r.clusters == 16 && r.width == 96.f);
    r = tb::fit_prefix(measure, text, ends, 0, 4.f, 6.f, &budget);   // estimate says 0: the caller forces one
    REQUIRE(calls == 0 && r.estimated && r.clusters == 0);
    r = tb::fit_prefix(measure, text, ends, 0, 100.f, 0.f, &budget); // no average either: the rest is one piece
    REQUIRE(calls == 0 && r.estimated && r.clusters == 2000);
    budget.calls = 3;                                       // exhausted mid search: a verified boundary or an estimate
    r = tb::fit_prefix(measure, text, ends, 0, 100.f, 1.f, &budget);
    REQUIRE(calls <= 3 && r.clusters >= 1);
    budget = tb::break_budget{};
    for (int i = 0; i < 16384; ++i) REQUIRE(budget.take_piece());
    REQUIRE(!budget.take_piece());
}

static void widest() {
    const std::string text = "AABBBBC AB";
    std::vector<uint32_t> ends;
    tb::cluster_ends(text, ends);
    int calls = 0;
    const auto measure = [&](std::string_view s) { ++calls; return s == "A" ? 6.f : s == "B" ? 5.f : s == "C" ? 4.f : 3.f; };
    tb::cluster_cache cache;
    float w = tb::widest_cluster(measure, text, ends, cache, 1, nullptr, 0.f);
    REQUIRE(w == 6.f && calls == 4);                         // A, B, C and the space: each distinct cluster once
    calls = 0;
    w = tb::widest_cluster(measure, text, ends, cache, 1, nullptr, 0.f);
    REQUIRE(w == 6.f && calls == 0);                         // memoised per pass (same style identity)
    w = tb::widest_cluster(measure, text, ends, cache, 2, nullptr, 0.f);
    REQUIRE(w == 6.f && calls == 4);                         // another style identity measures again
    // the 256 distinct-cluster cap: beyond it nothing more is measured, never an error
    std::string many;
    for (uint32_t cp = 0x4E00; cp < 0x4E00 + 400; ++cp) many += utf8({cp});
    std::vector<uint32_t> many_ends;
    tb::cluster_ends(many, many_ends);
    calls = 0;
    tb::cluster_cache fresh;
    tb::widest_cluster([&](std::string_view) { ++calls; return 10.f; }, many, many_ends, fresh, 3, nullptr, 0.f);
    REQUIRE(calls == 256);
    // an exhausted budget returns the fallback
    tb::break_budget empty;
    empty.calls = 0;
    tb::cluster_cache cold;
    REQUIRE(tb::widest_cluster(measure, text, ends, cold, 9, &empty, 7.f) == 7.f);
}

int main() {
    policies();
    clusters();
    fitting();
    budget();
    widest();
    std::puts("PASS text break helper");
    return 0;
}
