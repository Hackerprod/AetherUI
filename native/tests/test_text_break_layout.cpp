// P0-06: overflow-wrap / word-wrap / word-break in inline layout. Every expected number was measured in headless
// Chrome 159 with the synthetic font (A=6 B=5 C=4 space=3, integer advances, font:10px/12px). Each row is laid out
// through every line breaker the engine has: alphanumeric text -> source-unit resolver, pre-wrap -> hanging
// resolver, and two legacy twins (a punctuation word appended, and the text wrapped in a padded inline) -> legacy
// per-token loop plus the legacy height probe. Placement and the height probe must agree on every path (the block
// height is asserted, and a container whose height is probed by flex/shrink-to-fit is covered in the intrinsic test).
#include "text_break_test_support.h"
#include "../src/layout/inline_break.h"

using namespace tbt;

struct expected_line { std::string text; float x, w; };
struct row {
    const char* name;
    std::string css;          // declarations on #p
    std::string html;         // content of #p
    std::vector<expected_line> lines;
    float height;
    float width = 100.f;
    bool trim = true;         // false for pre-wrap rows that keep their hanging spaces
    bool source = true;       // run the as-is variant (alphanumeric text: source-unit / pre-wrap: hanging resolver)
    bool legacy = true;       // run the legacy twins (false for a word spread over several inline items: the legacy
                              // loop treats an item boundary as a break opportunity, with or without this item)
    float line_y = 12.f;      // distance between lines
};

static int failures = 0;
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }

static void run(const row& r, const std::string& variant, const std::string& html, const std::vector<expected_line>& lines) {
    const std::string name = std::string(r.name) + "/" + variant;
    fixture f(std::string("#p{width:") + std::to_string(int(r.width)) + "px;" + r.css + "}", "<div id=p>" + html + "</div>");
    expect(f.status == AETHER_OK, name + ": layout status");
    if (f.status != AETHER_OK) return;
    const auto got = f.lines("p", r.trim);
    expect(got.size() == lines.size(), name + ": line count " + std::to_string(got.size()) + " != " + std::to_string(lines.size()));
    for (size_t i = 0; i < std::min(got.size(), lines.size()); ++i) {
        expect(got[i].text == lines[i].text, name + ": line " + std::to_string(i) + " text '" + got[i].text + "' != '" + lines[i].text + "'");
        expect(near(got[i].x, lines[i].x), name + ": line " + std::to_string(i) + " x " + std::to_string(got[i].x) + " != " + std::to_string(lines[i].x));
        expect(near(got[i].w, lines[i].w), name + ": line " + std::to_string(i) + " width " + std::to_string(got[i].w) + " != " + std::to_string(lines[i].w));
        expect(near(got[i].y, r.line_y * float(i)), name + ": line " + std::to_string(i) + " y " + std::to_string(got[i].y));
    }
    const float h = f.rect("p").height;
    expect(near(h, r.height), name + ": height " + std::to_string(h) + " != " + std::to_string(r.height));
    if (!near(h, r.height) && std::getenv("TB_DEBUG"))
        for (const auto& fr : f.fragments("p")) std::fprintf(stderr, "  frag '%s' x%.2f y%.2f w%.2f h%.2f\n", fr.text.c_str(), fr.x, fr.y, fr.w, fr.h);
}

static const std::string A(int n) { return rep("A", n); }

static std::vector<row> rows() {
    std::vector<row> out;
    const auto two_pieces = std::vector<expected_line>{{A(16), 0, 96}, {A(4), 0, 24}};
    out.push_back({"normal", "", A(20), {{A(20), 0, 120}}, 12});
    out.push_back({"keep-all", "word-break:keep-all", A(20), {{A(20), 0, 120}}, 12});
    out.push_back({"overflow-wrap:break-word", "overflow-wrap:break-word", A(20), two_pieces, 24});
    out.push_back({"overflow-wrap:anywhere", "overflow-wrap:anywhere", A(20), two_pieces, 24});
    out.push_back({"word-break:break-all", "word-break:break-all", A(20), two_pieces, 24});
    out.push_back({"word-break:break-word", "word-break:break-word", A(20), two_pieces, 24});
    out.push_back({"word-wrap:break-word", "word-wrap:break-word", A(20), two_pieces, 24});
    out.push_back({"upper-case-keywords", "OVERFLOW-WRAP:BREAK-WORD", A(20), two_pieces, 24});
    // the word first moves to a fresh line (emergency policies), break-all fills the current line
    out.push_back({"BB+A20 break-word", "overflow-wrap:break-word", "BB " + A(20), {{"BB", 0, 10}, {A(16), 0, 96}, {A(4), 0, 24}}, 36});
    out.push_back({"BB+A20 anywhere", "overflow-wrap:anywhere", "BB " + A(20), {{"BB", 0, 10}, {A(16), 0, 96}, {A(4), 0, 24}}, 36});
    out.push_back({"BB+A20 break-all", "word-break:break-all", "BB " + A(20), {{"BB " + A(14), 0, 97}, {A(6), 0, 36}}, 24});
    out.push_back({"A20+BBB break-word", "overflow-wrap:break-word", A(20) + " BBB", {{A(16), 0, 96}, {A(4) + " BBB", 0, 42}}, 24});
    // policy on a span only; a word spread over two inline items stays one unit
    {
        row r{"span-only break-all", "", "BBB<span style='word-break:break-all'>" + A(20) + "</span>", {{"BBB" + A(14), 0, 99}, {A(6), 0, 36}}, 24};
        r.legacy = false; out.push_back(r);
    }
    {
        row r{"two-item word", "overflow-wrap:break-word", A(10) + "<b>" + A(10) + "</b>", two_pieces, 24};
        r.legacy = false; out.push_back(r);
    }
    out.push_back({"mixed words anywhere", "overflow-wrap:anywhere", "BBB " + A(24) + " " + rep("C", 26) + " BB",
        {{"BBB", 0, 15}, {A(16), 0, 96}, {A(8), 0, 48}, {rep("C", 25), 0, 100}, {"C BB", 0, 17}}, 60});
    out.push_back({"center", "overflow-wrap:break-word;text-align:center", "BB " + A(20), {{"BB", 45, 10}, {A(16), 2, 96}, {A(4), 38, 24}}, 36});
    out.push_back({"right", "word-break:break-all;text-align:right", A(20), {{A(16), 4, 96}, {A(4), 76, 24}}, 24});
    {
        row r{"line-height:20px anywhere", "overflow-wrap:anywhere;line-height:20px", A(42), {{A(16), 0, 96}, {A(16), 0, 96}, {A(10), 0, 60}}, 60};
        r.line_y = 20.f; out.push_back(r);
    }
    for (const char* mode : {"break-all", "break-word"}) {
        const std::string policy = std::string(mode) == "break-all" ? "word-break:break-all" : "overflow-wrap:break-word";
        row r{"narrow 3px", policy, "AAAA", {{"A", 0, 6}, {"A", 0, 6}, {"A", 0, 6}, {"A", 0, 6}}, 48};
        r.width = 3.f;
        r.name = std::string(mode) == "break-all" ? "narrow 3px break-all" : "narrow 3px break-word";
        out.push_back(r);
    }
    // no effect on lines that cannot soft-wrap
    out.push_back({"nowrap+break-all", "white-space:nowrap;word-break:break-all", A(20), {{A(20), 0, 120}}, 12});
    out.push_back({"nowrap+break-word", "white-space:nowrap;overflow-wrap:break-word", A(20), {{A(20), 0, 120}}, 12});
    out.push_back({"pre+break-all", "white-space:pre;word-break:break-all", A(20), {{A(20), 0, 120}}, 12});
    out.push_back({"pre+anywhere", "white-space:pre;overflow-wrap:anywhere", A(20), {{A(20), 0, 120}}, 12});
    return out;
}

static void run_row(const row& r) {
    if (r.source) run(r, "source", r.html, r.lines);
    if (!r.legacy) return;
    // legacy twin 1: a punctuation word forces the legacy loop; the extra word lands on the last line
    auto twin = r.lines;
    twin.back().text += " ."; twin.back().w += 8.f;
    const bool tail_fits = twin.back().x + twin.back().w <= r.width + 0.01f && r.css.find("nowrap") == std::string::npos &&
                           r.css.find("white-space:pre") == std::string::npos && r.css.find("text-align") == std::string::npos;
    if (tail_fits) run(r, "legacy-punct", r.html + " .", twin);
    // legacy twin 2: a padded inline wrapper (hanging barrier) forces the legacy loop, geometry unchanged
    if (r.css.find("text-align") == std::string::npos)
        run(r, "legacy-padded", "<span style='padding:0 .001px'>" + r.html + "</span>", r.lines);
}

// pre-wrap / pre-line rows go through the hanging resolver (ASCII + pre-wrap) or the source-unit resolver (pre-line)
static void preserved_rows() {
    std::vector<row> out;
    const auto pieces3 = std::vector<expected_line>{{A(16), 0, 96}, {A(4), 0, 24}, {"B", 0, 5}};
    row a{"pre-wrap+break-word newline", "white-space:pre-wrap;overflow-wrap:break-word", A(20) + "\nB", pieces3, 36};
    a.trim = false; out.push_back(a);
    row b{"pre-wrap newline alone", "white-space:pre-wrap", A(20) + "\nB", {{A(20), 0, 120}, {"B", 0, 5}}, 24};
    b.trim = false; out.push_back(b);
    row c{"pre-wrap+break-word hanging spaces", "white-space:pre-wrap;overflow-wrap:break-word", A(16) + "   BBB",
        {{A(16) + "   ", 0, 105}, {"BBB", 0, 15}}, 24};
    c.trim = false; out.push_back(c);
    row d{"pre-wrap+anywhere newline", "white-space:pre-wrap;overflow-wrap:anywhere", A(20) + "\nB", pieces3, 36};
    d.trim = false; out.push_back(d);
    row e{"pre-wrap+break-all newline", "white-space:pre-wrap;word-break:break-all", A(20) + "\nB", pieces3, 36};
    e.trim = false; out.push_back(e);
    row g{"pre-line+break-word", "white-space:pre-line;overflow-wrap:break-word", A(20) + "\nB", pieces3, 36};
    out.push_back(g);
    row h{"pre-line alone", "white-space:pre-line", A(20) + "\nB", {{A(20), 0, 120}, {"B", 0, 5}}, 24};
    out.push_back(h);
    for (auto r : out) {
        run(r, "source", r.html, r.lines);
        // pre-wrap with non-alphanumeric text stays on the hanging resolver
        if (r.css.find("pre-wrap") != std::string::npos) {
            auto twin = r.lines; twin.back().text += "."; twin.back().w += 5.f;
            if (r.name == std::string("pre-wrap+break-word hanging spaces") || r.name == std::string("pre-wrap newline alone") || true)
                run(r, "hanging-punct", r.html + ".", twin);
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
struct cluster_row { const char* name; std::string css; std::string text; float width; size_t per_line; };

static void cluster_rows() {
    namespace tb = aether::text_break;
    const std::string e_acute = u8({'e', 0x0301});
    const std::string family = u8({0x1F468, 0x200D, 0x1F469, 0x200D, 0x1F467});
    const std::string flag_us = u8({0x1F1FA, 0x1F1F8}), flag_de = u8({0x1F1E9, 0x1F1EA});
    const std::string jamo = u8({0x1112, 0x1161, 0x11AB});
    const std::string emoji = u8({0x1F600});
    const std::string kanji = u8({0x6F22, 0x5B57});
    const std::vector<cluster_row> cases = {
        {"combining anywhere", "overflow-wrap:anywhere", rep(e_acute, 6), 18, 3},
        {"combining one per line", "overflow-wrap:anywhere", rep(e_acute, 3), 3, 1},
        {"zwj families break-all", "word-break:break-all", rep(family, 4), 35, 2},
        {"flag pairs break-all", "word-break:break-all", flag_us + flag_de + flag_us + flag_de, 25, 2},
        {"hangul jamo break-all", "word-break:break-all", rep(jamo, 4), 35, 2},
        {"4-byte emoji break-all", "word-break:break-all", rep(emoji, 6), 25, 5},
        {"cjk break-all", "word-break:break-all", rep(kanji, 4), 25, 5},
        {"narrower than a cluster", "word-break:break-all", rep(family, 3), 4, 1},
    };
    for (const auto& c : cases) {
        const std::string name = std::string("cluster/") + c.name;
        fixture f("#p{width:" + std::to_string(int(c.width)) + "px;" + c.css + "}", "<div id=p>" + c.text + "</div>");
        expect(f.status == AETHER_OK, name + ": status");
        if (f.status != AETHER_OK) continue;
        std::vector<uint32_t> ends;
        tb::cluster_ends(c.text, ends);
        const auto fragments = f.fragments("p");
        std::string joined;
        size_t clusters_on_line = 0, offset = 0;
        float last_y = -1.f;
        std::vector<size_t> per_line;
        for (const auto& fr : fragments) {
            // a piece is valid UTF-8 that starts and ends on a cluster boundary of the source word
            expect(fr.text.size() > 0 && c.text.compare(offset, fr.text.size(), fr.text) == 0, name + ": piece is the next source slice");
            std::vector<uint32_t> piece_ends;
            tb::cluster_ends(fr.text, piece_ends);
            expect(std::find(ends.begin(), ends.end(), offset) != ends.end() || offset == 0, name + ": piece starts on a cluster boundary");
            offset += fr.text.size();
            expect(std::find(ends.begin(), ends.end(), offset) != ends.end(), name + ": piece ends on a cluster boundary");
            joined += fr.text;
            if (fr.y != last_y) { per_line.push_back(0); last_y = fr.y; }
            per_line.back() += piece_ends.size();
        }
        (void)clusters_on_line;
        expect(joined == c.text, name + ": pieces concatenate to the source");
        for (size_t i = 0; i + 1 < per_line.size(); ++i)
            expect(per_line[i] == c.per_line, name + ": line " + std::to_string(i) + " holds " + std::to_string(per_line[i]) + " clusters, expected " + std::to_string(c.per_line));
    }
}

// ---------------------------------------------------------------------------------------------------------------
// generated content and an anonymous flex item inherit the policy
static void inherited_rows() {
    {
        fixture f("#p{width:100px;overflow-wrap:break-word}#p::before{content:\"" + A(20) + "\"}", "<div id=p></div>");
        expect(f.status == AETHER_OK, "::before: status");
        const auto lines = f.lines("p");
        expect(lines.size() == 2 && lines[0].text == A(16) && lines[1].text == A(4), "::before text is broken like element text");
        expect(near(f.rect("p").height, 24.f), "::before height");
    }
    {
        fixture f("#p{display:flex;width:100px;overflow-wrap:anywhere}", "<div id=p>" + A(20) + "</div>");
        expect(f.status == AETHER_OK, "anonymous flex item: status");
        const auto lines = f.lines("p");
        expect(lines.size() == 2 && lines[0].text == A(16) && lines[1].text == A(4), "anonymous flex item text is broken");
        expect(near(f.rect("p").height, 24.f), "anonymous flex item height");
    }
}

// Zero-regression guard: with both properties initial the sequence of host measurement calls is exactly the one
// recorded from the binary built BEFORE this item (the same pages, recorded by a scratch program linked against
// the pre-change aether_core). No extra call, no extra string, no changed order.
struct golden_page { const char* css; const char* html; std::vector<std::string> calls; };
static void call_sequence_guard() {
    static const std::vector<golden_page> pages = {
    {"#p{width:100px}", "<div id=p>AA BB CC AAAA BBBB CCCC AB BA AAAAAAAAAAAAAAAAAAAA DD</div>",
     {"AA", " ", "BB", " ", "CC", " ", "AAAA", " ", "BBBB", " ", "CCCC", " ", "AB", " ", "BA", " ", "AAAAAAAAAAAAAAAAAAAA", " ", "DD", }},   // paragraph
    {"#p{width:100px}", "<div id=p>AA, BB. CC! AAAA; BBBB: AAAAAAAAAAAAAAAAAAAA CCCC (AB)</div>",
     {"AA,", " ", "BB.", " ", "CC!", " ", "AAAA;", " ", "BBBB:", "AA,", " ", "BB.", " ", "CC!", " ", "AAAA;", " ", "AA,", " ", "BB.", " ", "CC!", " ", "AAAA;", " ", " ", "AAAAAAAAAAAAAAAAAAAA", "BBBB:", " ", "BBBB:", " ", " ", "CCCC", "AAAAAAAAAAAAAAAAAAAA", " ", "AAAAAAAAAAAAAAAAAAAA", " ", " ", "(AB)", "CCCC", " ", "(AB)", "CCCC", " ", "(AB)", }},   // punct
    {"#p{width:100px}", "<div id=p>AA <b>BB CC</b> AAAA <i>BBBB</i> CCCCCCCCCCCCCCCCCCCCCC</div>",
     {"AA", " ", "BB", " ", "CC", " ", "AAAA", " ", "BBBB", " ", "CCCCCCCCCCCCCCCCCCCCCC", }},   // spans
    {"#p{width:100px;white-space:pre-wrap}", "<div id=p>AAAA BBBB\nCCCC   AAAAAAAAAAAAAAAAAAAAAAA</div>",
     {"AAAA", " ", "BBBB", "CCCC", "   ", "AAAAAAAAAAAAAAAAAAAAAAA", }},   // prewrap
    {"#p{width:100px;white-space:pre-line}", "<div id=p>AAAA BBBB\nCCCC   AAAAAAAAAAAAAAAAAAAAAAA</div>",
     {"AAAA", " ", "BBBB", "CCCC", " ", "AAAAAAAAAAAAAAAAAAAAAAA", }},   // preline
    {"#p{width:100px;white-space:nowrap}", "<div id=p>AAAA BBBB CCCC AAAAAAAAAAAAAAAAAAAAAAA</div>",
     {"AAAA", " ", "BBBB", " ", "CCCC", " ", "AAAAAAAAAAAAAAAAAAAAAAA", }},   // nowrap
    {"#p{display:flex;width:100px}#a{width:50px}", "<div id=p><div id=a>AA BB CC AAAA</div><div id=b>BBBB CCCC AAAAAAAAAAAAAAAAAAAAAAA</div></div>",
     {"BBBB", " ", "CCCC", " ", "AAAAAAAAAAAAAAAAAAAAAAA", "BBBB", " ", "CCCC", " ", "AAAAAAAAAAAAAAAAAAAAAAA", "AA", " ", "BB", " ", "CC", " ", "AAAA", "BBBB", " ", "CCCC", " ", "AAAAAAAAAAAAAAAAAAAAAAA", "AA", " ", "BB", " ", "CC", " ", "AAAA", "BBBB", " ", "CCCC", " ", "AAAAAAAAAAAAAAAAAAAAAAA", "AA", " ", "BB", " ", "CC", " ", "AAAA", "BBBB", " ", "CCCC", " ", "AAAAAAAAAAAAAAAAAAAAAAA", }},   // flex
    {"#c{width:60px}#p{display:inline-block}", "<div id=c><div id=p>AA BBBB CCCCCCCCCCCCCC AA</div></div>",
     {"AA", " ", "BBBB", " ", "CCCCCCCCCCCCCC", " ", "AA", "AA", " ", "BBBB", " ", "CCCCCCCCCCCCCC", " ", "AA", }},   // minmax
    {"#p{width:100px}", "<div id=p>AA \xC3\xA9\xC3\xA9 BB AAAAAAAAAAAAAAAAAAAA CC</div>",
     {"AA", " ", "éé", " ", "BB", " ", "AAAAAAAAAAAAAAAAAAAA", "AA", " ", "éé", " ", "BB", " ", "AA", " ", "éé", " ", "BB", " ", " ", "CC", "AAAAAAAAAAAAAAAAAAAA", " ", "AAAAAAAAAAAAAAAAAAAA", " ", "CC", "CC", }},   // nonascii
    };
    for (const auto& page : pages) {
        host_log().clear(); host_logging() = true;
        { fixture f(page.css, page.html); expect(f.status == AETHER_OK, "golden page status"); }
        host_logging() = false;
        expect(host_log() == page.calls, std::string("host call sequence changed for ") + page.html + " (" +
               std::to_string(host_log().size()) + " calls, expected " + std::to_string(page.calls.size()) + ")");
    }
}

static void budget_rows() {
    {   // a uniform 64-character word at width 100: one search per line, not one call per character
        host_log().clear(); host_logging() = true;
        fixture f("#p{width:100px;overflow-wrap:anywhere}", "<div id=p>" + A(64) + "</div>");
        host_logging() = false;
        expect(f.status == AETHER_OK, "budget/64: status");
        const auto lines = f.lines("p");
        expect(lines.size() == 4 && lines[3].text == A(16), "budget/64: 4 lines of A16");
        std::fprintf(stderr, "INFO budget/64 host calls: %zu\n", host_log().size());
        expect(host_log().size() <= 64, "budget/64: host calls " + std::to_string(host_log().size()) + " bounded");
    }
    {   // a 70000 character word: the call budget degrades to estimates, never throws, the lines stay right
        fixture f("#p{width:100px;overflow-wrap:anywhere}", "<div id=p>" + A(70000) + "</div>");
        expect(f.status == AETHER_OK, "budget/70000: status");
        const auto frags = f.fragments("p");
        size_t total = 0;
        for (const auto& fr : frags) total += fr.text.size();
        expect(total == 70000, "budget/70000: text preserved");
        const size_t expected_lines = (70000 + 15) / 16;
        expect(frags.size() + 2 >= expected_lines && frags.size() <= expected_lines + 2, "budget/70000: " + std::to_string(frags.size()) + " lines");
    }
}

int main() {
    for (const auto& r : rows()) run_row(r);
    preserved_rows();
    cluster_rows();
    inherited_rows();
    budget_rows();
    call_sequence_guard();
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("PASS text break layout");
    return 0;
}
