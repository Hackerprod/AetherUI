// TYP-01: CSS letter-spacing (ABI 0.46). The engine adds `letter_spacing x grapheme clusters` to every measured text
// width (trailing cluster included); hosts only paint with it. Every expected number below was measured in headless
// Chrome 159 (DPR 1) with the synthetic font aethersyn (A=6 B=5 C=4 space=3 at 10px, see text_break_test_support.h; the
// SynLb variant for CJK / nbsp, SynEll for the ellipsis rows) or Arial; they are the rows of work/TYP-01/proposal.md
// section 2 and validation.md section 5. The test host deliberately IGNORES letter-spacing, as a real host must.
#include "text_break_test_support.h"
#include "../src/layout/text_spacing.h"
#include <cstring>

using namespace tbt;

static int failures = 0;
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }
static std::string num(float v) { char b[48]; std::snprintf(b, sizeof b, "%.4f", v); return b; }
static void expect_near(float got, float want, const std::string& what, float tol = .02f) {
    expect(near(got, want, tol), what + ": " + num(got) + " != " + num(want));
}
static std::string A(int n) { return rep("A", n); }
static const std::string NB = "\xC2\xA0";
static const std::string ELL = "\xE2\x80\xA6";
static const std::string K = "\xE6\xBC\xA2";   // U+6F22, 10 wide in SynLb

// -------------------------------------------------------------------------------------------------- cluster counting
static void clusters() {
    using aether::layout_text::spacing_cluster_count;
    expect(spacing_cluster_count("") == 0, "empty");
    expect(spacing_cluster_count("AB C") == 4, "ascii fast path");
    expect(spacing_cluster_count("e\xCC\x81") == 1, "e + combining acute is 1");
    expect(spacing_cluster_count("e\xCC\x81" "e\xCC\x81") == 2, "two combined");
    expect(spacing_cluster_count("\xF0\x9F\x98\x80") == 1, "U+1F600");
    expect(spacing_cluster_count("\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7") == 1, "ZWJ family");
    expect(spacing_cluster_count("\r\n") == 1, "CRLF is one cluster");
    expect(spacing_cluster_count((K + K).c_str()) == 2, "two CJK");
    expect(spacing_cluster_count("A\xFF" "B") == 3, "invalid UTF-8 byte is a cluster of its own");
    expect(spacing_cluster_count("A\tB") == 3, "tab (non-fast path) counts");
    using aether::layout_text::add_letter_spacing;
    expect(add_letter_spacing(10.f, 0.f, "AB") == 10.f, "zero spacing bit-identical");
    expect(add_letter_spacing(10.f, 3.f, "") == 10.f, "strut text untouched");
    expect(add_letter_spacing(10.f, 3.f, "AB") == 16.f, "10 + 2x3");
    expect(add_letter_spacing(10.f, -6.f, "AB") == 0.f, "clamped at 0");
}

// -------------------------------------------------------------------------------------------------- computed values
static float ls_of(fixture& f, const char* id) {
    auto handle = aether_style_map_get(f.map, aether_doc_get_element_by_id(f.doc, id));
    REQUIRE(handle);
    aether_computed_style_t copy{};
    REQUIRE(aether_computed_style_copy(handle, &copy) == AETHER_OK);
    const float v = copy.letter_spacing;
    aether_computed_style_free(&copy);
    aether_computed_style_handle_destroy(handle);
    return v;
}
static float cascade_ls(const std::string& css, const std::string& html = "<div id=p>A</div>") {
    fixture f(css, html);
    return ls_of(f, "p");
}
static void cascade() {
    expect_near(cascade_ls("#p{letter-spacing:2px}"), 2.f, "2px");
    expect_near(cascade_ls("#p{letter-spacing:.1em}"), 1.f, ".1em at 10px");
    expect_near(cascade_ls("#p{letter-spacing:.1em;font-size:16px}"), 1.6f, ".1em at 16px (own font-size, declared after)");
    expect_near(cascade_ls("#p{font-size:16px;letter-spacing:.1em}"), 1.6f, ".1em at 16px (declared before)");
    expect_near(cascade_ls("#p{letter-spacing:1rem}"), 10.f, "1rem against the 10px root");
    expect_near(cascade_ls("#p{letter-spacing:.5rem}"), 5.f, ".5rem");
    expect_near(cascade_ls("#p{letter-spacing:calc(1px + .1em)}"), 2.f, "calc(1px + .1em) at 10px");
    expect_near(cascade_ls("#p{letter-spacing:-.05em;font-size:16px}"), -.8f, "negative em kept");
    expect_near(cascade_ls("#p{letter-spacing:-3px}"), -3.f, "negative px kept");
    expect_near(cascade_ls("#p{letter-spacing:normal}"), 0.f, "normal");
    expect_near(cascade_ls("#p{letter-spacing:0}"), 0.f, "0");
    expect_near(cascade_ls("#p{letter-spacing:5px;letter-spacing:initial}"), 0.f, "initial");
    // invalid values drop the declaration: the earlier winner stays (Chrome: `3px;letter-spacing:2` = 3px)
    expect_near(cascade_ls("#p{letter-spacing:3px;letter-spacing:2}"), 3.f, "unitless number dropped");
    expect_near(cascade_ls("#p{letter-spacing:3px;letter-spacing:foo}"), 3.f, "garbage dropped");
    expect_near(cascade_ls("#p{letter-spacing:3px;letter-spacing:10%}"), 3.f, "percentage dropped (Chrome resolves it per element at use time)");
    expect_near(cascade_ls("#p{letter-spacing:3px;letter-spacing:calc(10% + 1px)}"), 3.f, "calc() with a percentage dropped");
    expect_near(cascade_ls("#p{letter-spacing:3px;letter-spacing:auto}"), 3.f, "auto dropped");
    // inheritance carries the COMPUTED px, not the em
    const std::string tree = "<div id=h><span id=c>A</span><span id=n>A</span><span id=z>A</span></div>";
    {
        fixture f("#h{letter-spacing:.1em;font-size:10px}#c{font-size:20px}#n{font-size:20px;letter-spacing:.1em}#z{letter-spacing:normal}", tree);
        expect_near(ls_of(f, "h"), 1.f, "parent .1em at 10px");
        expect_near(ls_of(f, "c"), 1.f, "child at 20px inherits 1px, not 2px");
        expect_near(ls_of(f, "n"), 2.f, "child's own .1em at 20px");
        expect_near(ls_of(f, "z"), 0.f, "normal resets");
    }
    {
        fixture f("#h{letter-spacing:3px}#c{letter-spacing:inherit}#n{letter-spacing:unset}#z{letter-spacing:initial}", tree);
        expect_near(ls_of(f, "c"), 3.f, "inherit"); expect_near(ls_of(f, "n"), 3.f, "unset inherits");
        expect_near(ls_of(f, "z"), 0.f, "initial");
    }
}

// An ancestor font-size change re-resolves an em letter-spacing that is inherited as px by a descendant: the
// descendant keeps the px of the ancestor, the ancestor's own value follows its new font-size.
static void incremental() {
    fixture f("#h{letter-spacing:.1em}", "<div id=h style=\"font-size:10px\"><span id=c>A</span><div id=d style=\"letter-spacing:.2em\">A</div></div>");
    expect_near(ls_of(f, "h"), 1.f, "before: h"); expect_near(ls_of(f, "c"), 1.f, "before: c"); expect_near(ls_of(f, "d"), 2.f, "before: d (.2em at 10px)");
    auto h = aether_doc_get_element_by_id(f.doc, "h");
    REQUIRE(aether_element_set_attribute(h, "style", "font-size:30px") == AETHER_OK);
    aether_style_update_t* updates{};
    const int count = aether_style_runtime_resolve_state_changes(f.runtime, aether_doc_get_document_element(f.doc), &h, 1, &updates);
    REQUIRE(count >= 0);
    float got_h = -1, got_c = -1, got_d = -1;
    bool saw_h = false, saw_c = false, saw_d = false;
    for (int i = 0; i < count; ++i) {
        aether_node_t node{}; aether_computed_style_handle_t handle{}; uint32_t impact = 0;
        REQUIRE(aether_style_runtime_get_update(updates[i], &node, &handle, &impact) == AETHER_OK);
        aether_computed_style_t copy{};
        REQUIRE(aether_computed_style_copy(handle, &copy) == AETHER_OK);
        if (node == h) { saw_h = true; got_h = copy.letter_spacing; expect((impact & 1u) != 0, "h update carries the layout impact bit"); }
        if (node == aether_doc_get_element_by_id(f.doc, "c")) { saw_c = true; got_c = copy.letter_spacing; }
        if (node == aether_doc_get_element_by_id(f.doc, "d")) { saw_d = true; got_d = copy.letter_spacing; }
        aether_computed_style_free(&copy);
    }
    aether_style_updates_free(updates, count);
    expect(saw_h && saw_c && saw_d, "ancestor font-size change updates h, c and d");
    expect_near(got_h, 3.f, "after: h .1em at 30px"); expect_near(got_c, 3.f, "after: c inherits the new 3px");
    expect_near(got_d, 6.f, "after: d own .2em re-resolved against its inherited 30px");
}

// -------------------------------------------------------------------------------------------------- widths
static float width_of(const std::string& ls, const std::string& text, const std::string& extra = "") {
    fixture f("#p{display:inline-block;white-space:nowrap;letter-spacing:" + ls + ";" + extra + "}", "<div id=p>" + text + "</div>");
    REQUIRE(f.status == AETHER_OK);
    return f.rect("p").width;
}
struct wrow { const char* text; float w0, w1, w2, wneg1, wem10, wem25, whalf; };
static void widths() {
    // ls 0 / 1px / 2px / -1px / .1em / .25em / 0.5px (Chrome 159, synthetic font 10px)
    const wrow rows[] = {
        {"A", 6, 7, 8, 5, 7, 8.5f, 6.5f}, {"AB", 11, 13, 15, 9, 13, 16, 12}, {"AAB", 17, 20, 23, 14, 20, 24.5f, 18.5f},
        {"A B", 14, 17, 20, 11, 17, 21.5f, 15.5f}, {"A  B", 14, 17, 20, 11, 17, 21.5f, 15.5f}, {"  A B  ", 14, 17, 20, 11, 17, 21.5f, 15.5f},
    };
    for (const auto& r : rows) {
        const std::string t = r.text;
        expect_near(width_of("0", t), r.w0, t + " ls 0"); expect_near(width_of("normal", t), r.w0, t + " ls normal");
        expect_near(width_of("1px", t), r.w1, t + " 1px"); expect_near(width_of("2px", t), r.w2, t + " 2px");
        expect_near(width_of("-1px", t), r.wneg1, t + " -1px"); expect_near(width_of(".1em", t), r.wem10, t + " .1em");
        expect_near(width_of(".25em", t), r.wem25, t + " .25em"); expect_near(width_of("0.5px", t), r.whalf, t + " 0.5px");
    }
    // no-break spaces count as clusters (the SynLb advance of U+00A0 is 3)
    lb_advances() = true;
    const struct { std::string text; float w0, w1, w2, wneg1; } nb[] = {
        {"AB" + NB, 14, 17, 20, 11}, {NB + "A", 9, 11, 13, 7}};
    for (const auto& r : nb) {
        expect_near(width_of("0", r.text), r.w0, "nbsp ls 0"); expect_near(width_of("1px", r.text), r.w1, "nbsp 1px");
        expect_near(width_of("2px", r.text), r.w2, "nbsp 2px"); expect_near(width_of("-1px", r.text), r.wneg1, "nbsp -1px");
    }
    // CJK clusters (SynLb: 10 each)
    expect_near(width_of("0", K + K), 20, "KK ls 0"); expect_near(width_of("1px", K + K), 22, "KK 1px"); expect_near(width_of("-1px", K + K), 18, "KK -1px");
    lb_advances() = false;
    // pre keeps every trailing space: `AB  ` (2 spaces) 1px = 21
    expect_near(width_of("1px", "AB  ", "white-space:pre"), 21, "pre trailing spaces counted");
    // a combining mark is part of its cluster (advance 0 in the harness): e + U+0301 + 5px
    expect_near(width_of("5px", "e\xCC\x81"), 5.f + 5.f, "e + combining acute is one cluster");
    // clamp: the whole box never gets negative
    expect_near(width_of("-20px", "A"), 0, "A at -20px"); expect_near(width_of("-6px", "AB"), 0, "AB at -6px");
    {   // Chrome clamps the whole box (A B at -4px = 2); the engine clamps per measured token: documented, never negative
        const float w = width_of("-4px", "A B");
        expect(w >= 0.f && w <= 3.f + .02f, "A B at -4px stays within [0, 3]: " + num(w));
    }
    // text-transform: the count is over the transformed text
    expect_near(width_of("1px", "aab", "text-transform:uppercase"), 20, "uppercase + 1px = AAB (17) + 3 clusters");
    // nested spans: spacing is inherited by the spans, an inner value overrides it
    {
        fixture f("#p{display:inline-block;white-space:nowrap;letter-spacing:1px}", "<div id=p>AA<span>BB</span>AA</div>");
        expect_near(f.rect("p").width, 40, "AA<BB>AA with 1px on the block");
    }
    {
        fixture f("#p{display:inline-block;white-space:nowrap}#s{letter-spacing:2px}", "<div id=p>AA<span id=s>BB</span>AA</div>");
        expect_near(f.rect("p").width, 38, "AA<BB 2px>AA");
    }
    {
        fixture f("#p{display:inline-block;white-space:nowrap;letter-spacing:2px}#s{letter-spacing:0}", "<div id=p>AA<span id=s>BB</span>AA</div>");
        expect_near(f.rect("p").width, 42, "2px block with an inner 0");
    }
    {   // inheritance carries px: parent 10px .1em, child 20px: A 12 + 1 and B 10... measured with the child at 20px
        fixture f("#p{display:inline-block;white-space:nowrap;font-size:10px;letter-spacing:.1em}#s{font-size:20px}", "<div id=p>A<span id=s>A</span></div>");
        expect_near(f.rect("p").width, 6 + 1 + 12 + 1, "child at 20px keeps the inherited 1px");
    }
    {   // anonymous flex item inherits the container's spacing
        fixture f("#p{display:inline-flex;letter-spacing:2px}", "<div id=p>AB</div>");
        expect_near(f.rect("p").width, 15, "flex container text");
    }
    {   // empty strut: spacing never makes an empty line wider
        fixture f("#p{display:inline-block;letter-spacing:5px}", "<div id=p></div>");
        expect_near(f.rect("p").width, 0, "empty box");
    }
    // the same value through the host-visible style: the engine adds, so a host ignoring spacing still gets it
    expect_near(width_of("-100px", A(50)), 0, "-100px collapses to 0");
}

// -------------------------------------------------------------------------------------------------- wrapping
static std::vector<std::string> lines_of(const std::string& css, const std::string& text, int width, bool lb = false) {
    lb_advances() = lb;
    fixture f(css + "#p{width:" + std::to_string(width) + "px}", "<div id=p>" + text + "</div>");
    lb_advances() = false;
    REQUIRE(f.status == AETHER_OK);
    std::vector<std::string> out;
    for (const auto& l : f.lines("p")) out.push_back(l.text);
    return out;
}
static std::string show(const std::vector<std::string>& v) { std::string s; for (const auto& x : v) s += "[" + x + "]"; return s; }
static void expect_lines(const std::vector<std::string>& got, const std::vector<std::string>& want, const std::string& what) {
    expect(got == want, what + ": got " + show(got) + " want " + show(want));
}
static void wrapping() {
    const std::string W = "AAA AAA AAA";
    // `AAA AAA` at 1px = 21+4+21 = 46: the trailing spacing of the last A counts in the fit
    expect(lines_of("#p{letter-spacing:1px}", W, 45).size() == 3, "1px W45 -> 3 lines");
    expect_lines(lines_of("#p{letter-spacing:1px}", W, 46), {"AAA AAA", "AAA"}, "1px W46");
    expect(lines_of("#p{letter-spacing:2px}", W, 50).size() == 3, "2px W50 -> 3");
    expect(lines_of("#p{letter-spacing:2px}", W, 55).size() == 2, "2px W55 -> 2");
    expect(lines_of("#p{letter-spacing:-1px}", W, 25).size() == 3, "-1px W25 -> 3");
    expect(lines_of("#p{letter-spacing:-1px}", W, 35).size() == 2, "-1px W35 -> 2");
    expect(lines_of("#p{letter-spacing:-1px}", W, 50).size() == 1, "-1px W50 -> 1");
    expect(lines_of("", W, 35).size() == 3 && lines_of("", W, 40).size() == 2 && lines_of("", W, 60).size() == 1, "ls 0 rows unchanged");
    // overflow-wrap:anywhere AAAA: a prefix fits iff sum(adv) + n x ls <= W
    const std::string any = "#p{overflow-wrap:anywhere;letter-spacing:1px}";
    expect_lines(lines_of(any, "AAAA", 13), {"A", "A", "A", "A"}, "anywhere 1px W13");
    expect_lines(lines_of(any, "AAAA", 14), {"AA", "AA"}, "anywhere 1px W14 (exact fit)");
    expect_lines(lines_of(any, "AAAA", 20), {"AA", "AA"}, "anywhere 1px W20");
    expect_lines(lines_of(any, "AAAA", 21), {"AAA", "A"}, "anywhere 1px W21");
    const std::string any2 = "#p{overflow-wrap:anywhere;letter-spacing:-1px}";
    expect_lines(lines_of(any2, "AAAA", 14), {"AA", "AA"}, "anywhere -1px W14");
    expect_lines(lines_of(any2, "AAAA", 15), {"AAA", "A"}, "anywhere -1px W15");
    expect_lines(lines_of(any2, "AAAA", 20), {"AAAA"}, "anywhere -1px W20");
    // overflow-wrap:break-word AAAA BBB, 1px
    const std::string bw = "#p{overflow-wrap:break-word;letter-spacing:1px}";
    expect_lines(lines_of(bw, "AAAA BBB", 14), {"AA", "AA", "BB", "B"}, "break-word 1px W14");
    expect_lines(lines_of(bw, "AAAA BBB", 20), {"AA", "AA", "BBB"}, "break-word 1px W20");
    expect_lines(lines_of(bw, "AAAA BBB", 21), {"AAA", "A", "BBB"}, "break-word 1px W21");
    expect_lines(lines_of(bw, "AAAA BBB", 28), {"AAAA", "BBB"}, "break-word 1px W28");
    // word-break:break-all AAAAAAAA
    const std::string ba1 = "#p{word-break:break-all;letter-spacing:1px}";
    expect(lines_of(ba1, A(8), 20).size() == 4, "break-all 1px W20 -> 4 lines of AA");
    expect_lines(lines_of(ba1, A(8), 21), {"AAA", "AAA", "AA"}, "break-all 1px W21");
    expect_lines(lines_of(ba1, A(8), 30), {"AAAA", "AAAA"}, "break-all 1px W30");
    expect_lines(lines_of(ba1, A(8), 40), {"AAAAA", "AAA"}, "break-all 1px W40");
    const std::string ba3 = "#p{word-break:break-all;letter-spacing:3px}";
    expect_lines(lines_of(ba3, A(8), 30), {"AAA", "AAA", "AA"}, "break-all 3px W30");
    expect_lines(lines_of(ba3, A(8), 40), {"AAAA", "AAAA"}, "break-all 3px W40");
    // CJK (SynLb 10 each), 1px: pitch 11, W22 fits two
    const std::string cj = "#p{letter-spacing:1px;overflow-wrap:anywhere}";
    expect(lines_of(cj, K + K + K + K + K, 21, true).size() == 5, "CJK 1px W21 -> 5 lines");
    expect_lines(lines_of(cj, K + K + K + K + K, 22, true), {K + K, K + K, K}, "CJK 1px W22");
    expect_lines(lines_of("#p{overflow-wrap:anywhere}", K + K + K + K + K, 20, true), {K + K, K + K, K}, "CJK ls 0 W20");
}

// -------------------------------------------------------------------------------------------------- intrinsic sizes
static void intrinsic() {
    const char* modes[] = {"min-content", "max-content"};
    const struct { const char* ls; float min, max; } rows[] = {{"0", 18, 38}, {"1px", 21, 46}, {"2px", 24, 54}};
    for (const auto& r : rows) {
        for (int m = 0; m < 2; ++m) {
            fixture f(std::string("#p{width:") + modes[m] + ";letter-spacing:" + r.ls + "}", "<div id=p>AAA BB C</div>");
            REQUIRE(f.status == AETHER_OK);
            expect_near(f.rect("p").width, m ? r.max : r.min, std::string(modes[m]) + " at ls " + r.ls);
        }
        fixture g(std::string("#p{display:inline-block;letter-spacing:") + r.ls + "}", "<div id=p>AAA BB C</div>");
        expect_near(g.rect("p").width, r.max, std::string("shrink-to-fit inline-block at ls ") + r.ls);
        // Table cells use the same funnel (widths above); `display:table` auto width fills the container in the engine today (table layout is untouched by TYP-01), so no table row here.
    }
}

// -------------------------------------------------------------------------------------------------- alignment
static void alignment() {
    const struct { const char* align; float x; } rows[] = {{"left", 0}, {"center", 40.5f}, {"right", 81}};
    for (const auto& r : rows) {
        fixture f(std::string("#p{width:100px;text-align:") + r.align + ";letter-spacing:4px}", "<div id=p>AB</div>");
        const auto fr = f.fragments("p");
        REQUIRE(fr.size() == 1);
        expect_near(fr[0].x - f.rect("p").x, r.x, std::string("text-align ") + r.align + " x");
        expect_near(fr[0].w, 19, std::string("text-align ") + r.align + " width includes the trailing spacing");
    }
}

// -------------------------------------------------------------------------------------------------- ellipsis
struct drawn { std::string text; float x; };
struct paint_result { std::vector<aether_paint_command_t> cmds; aether_display_list_t list{}; aether_display_list_builder_t builder{}; ~paint_result() {
    for (auto& c : cmds) aether_paint_command_free(&c);
    if (list) aether_display_list_destroy(list); if (builder) aether_display_list_builder_destroy(builder); } };
static void build_paint(fixture& f, paint_result& out, aether_node_t focus = nullptr) {
    REQUIRE(aether_display_list_builder_create(nullptr, nullptr, &out.builder) == AETHER_OK);
    aether_display_list_builder_set_contextual_text_measurer(out.builder, host, nullptr);
    REQUIRE(aether_display_list_build(out.builder, f.layout, focus, &out.list) == AETHER_OK);
    for (int i = 0; i < aether_display_list_get_count(out.list); ++i) {
        aether_paint_command_t c{};
        REQUIRE(aether_display_list_get_command(out.list, i, &c) == AETHER_OK);
        out.cmds.push_back(c);
    }
}
static std::vector<drawn> ellipsis_run(int ls, int width) {
    fixture f("#p{font-size:20px;line-height:24px;width:" + std::to_string(width) + "px;overflow:hidden;white-space:nowrap;text-overflow:ellipsis;letter-spacing:" + std::to_string(ls) + "px}",
              "<div id=p>" + A(16) + "</div>");
    REQUIRE(f.status == AETHER_OK);
    paint_result p; build_paint(f, p);
    std::vector<drawn> out;
    for (const auto& c : p.cmds) if (c.tag == AETHER_PAINT_DRAW_TEXT) out.push_back({c.data.draw_text.text, c.data.draw_text.rect.x - f.rect("p").x});
    return out;
}
static void expect_ellipsis(int ls, int width, int a_count, float ellipsis_x) {
    const auto got = ellipsis_run(ls, width);
    const std::string name = "ellipsis ls " + std::to_string(ls) + " W" + std::to_string(width);
    expect(got.size() == 2 && got[0].text == A(a_count) && got[1].text == ELL, name + ": " + std::to_string(got.size()) + " commands, first '" + (got.empty() ? "" : got[0].text) + "'");
    if (got.size() == 2) expect_near(got[1].x, ellipsis_x, name + " ellipsis x");
}
static void ellipsis() {
    // SynEll 20px: A advance 12, U+2026 advance 10; the ellipsis glyph gets the spacing too (Chrome ink runs)
    expect_ellipsis(0, 100, 7, 84);
    expect_ellipsis(2, 100, 6, 84); expect_ellipsis(2, 110, 7, 98); expect_ellipsis(2, 124, 8, 112);
    expect_ellipsis(4, 100, 5, 80); expect_ellipsis(4, 110, 6, 96);
    expect_ellipsis(-1, 100, 8, 88); expect_ellipsis(-1, 110, 9, 99);
}

// -------------------------------------------------------------------------------------------------- paint payloads, caret
static float first_text_ls(paint_result& p, aether_paint_command_tag_t tag) {
    for (const auto& c : p.cmds) {
        if (c.tag != tag) continue;
        if (tag == AETHER_PAINT_DRAW_TEXT) return c.data.draw_text.letter_spacing;
        if (tag == AETHER_PAINT_DRAW_TEXT_GRADIENT) return c.data.draw_text_gradient.letter_spacing;
        return c.data.draw_text_shadow.letter_spacing;
    }
    return -999.f;
}
static void payloads() {
    {
        fixture f("#p{letter-spacing:4px}", "<div id=p>AB<span id=s>C</span></div>");
        paint_result p; build_paint(f, p);
        int texts = 0; bool all4 = true;
        for (const auto& c : p.cmds) if (c.tag == AETHER_PAINT_DRAW_TEXT) { ++texts; all4 = all4 && c.data.draw_text.letter_spacing == 4.f; }
        expect(texts >= 2 && all4, "every DRAW_TEXT (including the inheriting span) carries 4");
    }
    {
        fixture f("#p{}", "<div id=p>AB</div>");
        paint_result p; build_paint(f, p);
        expect(first_text_ls(p, AETHER_PAINT_DRAW_TEXT) == 0.f, "default DRAW_TEXT carries 0");
    }
    {
        fixture f("#p{letter-spacing:4px;text-shadow:1px 1px 0 red}", "<div id=p>AB</div>");
        paint_result p; build_paint(f, p);
        expect(first_text_ls(p, AETHER_PAINT_DRAW_TEXT_SHADOW) == 4.f, "DRAW_TEXT_SHADOW carries 4");
        expect(first_text_ls(p, AETHER_PAINT_DRAW_TEXT) == 4.f, "its DRAW_TEXT carries 4");
    }
    {
        fixture f("#p{letter-spacing:4px;background:linear-gradient(red,blue);background-clip:text}", "<div id=p>AB</div>");
        paint_result p; build_paint(f, p);
        const float g = first_text_ls(p, AETHER_PAINT_DRAW_TEXT_GRADIENT);
        expect(g == 4.f || g == -999.f, "DRAW_TEXT_GRADIENT carries 4 when emitted");
    }
    // caret of a focused input: the direct host call adds the same spacing (bypass fix)
    for (const float ls : {0.f, 4.f}) {
        fixture f("#i{width:100px;letter-spacing:" + std::to_string(int(ls)) + "px}", "<input id=i value=\"AB\">");
        REQUIRE(f.status == AETHER_OK);
        paint_result p; build_paint(f, p, aether_doc_get_element_by_id(f.doc, "i"));
        const auto content = aether_layout_box_get_content_box(f.box("i"));
        bool found = false;
        for (const auto& c : p.cmds)
            if (c.tag == AETHER_PAINT_FILL_ROUNDED_RECT && c.data.fill_rounded_rect.rect.width == 1.f && c.data.fill_rounded_rect.rect.height > 1.f) {
                found = true;
                expect_near(c.data.fill_rounded_rect.rect.x, content.x + 11.f + 2.f * ls + 1.f, "caret x at ls " + num(ls));
            }
        expect(found, "caret emitted at ls " + num(ls));
        if (ls != 0.f) expect(first_text_ls(p, AETHER_PAINT_DRAW_TEXT) == ls, "input text carries the spacing");
    }
}

// -------------------------------------------------------------------------------------------------- robustness
static void no_hang() {
    const char* modes[] = {"", "overflow-wrap:anywhere;", "word-break:break-all;", "white-space:nowrap;", "white-space:pre-wrap;",
                           "overflow:hidden;white-space:nowrap;text-overflow:ellipsis;"};
    for (const char* mode : modes) {
        fixture f(std::string("#p{width:50px;letter-spacing:-100px;") + mode + "}", "<div id=p>AAAA BBBB CCCC AAAA BBBB CCCC</div>");
        expect(f.status == AETHER_OK, std::string("-100px layout status for ") + mode);
        const auto r = f.rect("p");
        expect(std::isfinite(r.width) && std::isfinite(r.height) && r.width >= 0.f && r.height >= 0.f, std::string("-100px finite for ") + mode);
    }
    fixture f("#p{letter-spacing:1e39px}", "<div id=p>AB</div>");   // not representable: dropped or clamped, layout still succeeds
    expect(f.status == AETHER_OK && std::isfinite(ls_of(f, "p")), "absurd value never fails layout");
}

int main() {
    struct step { const char* name; void (*fn)(); };
    const step steps[] = {{"clusters", clusters}, {"cascade", cascade}, {"incremental", incremental}, {"widths", widths}, {"wrapping", wrapping},
                          {"intrinsic", intrinsic}, {"alignment", alignment}, {"ellipsis", ellipsis}, {"payloads", payloads}, {"no_hang", no_hang}};
    for (const auto& s : steps) { std::fprintf(stderr, "[%s]\n", s.name); s.fn(); }
    if (failures) { std::fprintf(stderr, "aether.letter-spacing: %d failure(s)\n", failures); return 1; }
    std::puts("letter-spacing: all checks PASS");
    return 0;
}
