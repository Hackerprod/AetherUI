// P0-07: text-overflow: ellipsis in inline layout. The numbers come from headless Chrome 159 measurements of the
// synthetic font (A=6 B=5 C=4 space=3, U+2026 = 5, integer advances, font:10px/12px; advances scale with font-size).
// The rows run through the source-unit resolver (alphanumeric text), the hanging resolver (pre-wrap with punctuation)
// and the legacy per-token loop (punctuation / non-ASCII text, padded inline wrappers).
#include "text_break_test_support.h"

using namespace tbt;

static int failures = 0;
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }

static const std::string ELL = "\xE2\x80\xA6";
static std::string A(int n) { return rep("A", n); }

struct drawn { std::string text; float x, y, w, font_size; };

// Text commands of the display list (hidden boxes emit nothing), in paint order.
static std::vector<drawn> paint(fixture& f) {
    std::vector<drawn> out;
    aether_display_list_builder_t builder{}; aether_display_list_t list{};
    REQUIRE(aether_display_list_builder_create(nullptr, nullptr, &builder) == AETHER_OK);
    REQUIRE(aether_display_list_build(builder, f.layout, nullptr, &list) == AETHER_OK);
    for (int i = 0; i < aether_display_list_get_count(list); ++i) {
        aether_paint_command_t command{};
        REQUIRE(aether_display_list_get_command(list, i, &command) == AETHER_OK);
        if (command.tag == AETHER_PAINT_DRAW_TEXT)
            out.push_back({command.data.draw_text.text, command.data.draw_text.rect.x, command.data.draw_text.rect.y,
                           command.data.draw_text.rect.width, command.data.draw_text.font_size});
        aether_paint_command_free(&command);
    }
    aether_display_list_destroy(list); aether_display_list_builder_destroy(builder);
    return out;
}
static std::string joined(const std::vector<drawn>& v) { std::string s; for (const auto& d : v) s += d.text; return s; }
static bool has_ellipsis(const std::vector<drawn>& v) { for (const auto& d : v) if (d.text == ELL) return true; return false; }
static const drawn* find(const std::vector<drawn>& v, const std::string& text) {
    for (const auto& d : v) if (d.text == text) return &d;
    return nullptr;
}

static const char* BASE = "overflow:hidden;white-space:nowrap;text-overflow:ellipsis;";
static std::string P(int width, const std::string& extra = "") {
    return "#p{width:" + std::to_string(width) + "px;" + BASE + extra + "}";
}
static aether_node_t node(fixture& f, const char* id) { return aether_doc_get_element_by_id(f.doc, id); }
static float overflow_x(fixture& f, const char* id) { return aether_layout_box_get_scrollable_overflow_x(f.box(id)); }

// Asserts the drawn text of #p as {text, x} pairs (x relative to the border box of #p).
struct want { std::string text; float x; };
static void check_paint(const std::string& name, fixture& f, const std::vector<want>& wants) {
    expect(f.status == AETHER_OK, name + ": layout status");
    if (f.status != AETHER_OK) return;
    const auto got = paint(f);
    const float ox = f.rect("p").x, oy = f.rect("p").y; (void)oy;
    std::string dump;
    for (const auto& d : got) dump += "'" + d.text + "'@" + std::to_string(d.x - ox) + " ";
    expect(got.size() == wants.size(), name + ": " + std::to_string(got.size()) + " text commands, expected " + std::to_string(wants.size()) + ": " + dump);
    for (size_t i = 0; i < std::min(got.size(), wants.size()); ++i) {
        expect(got[i].text == wants[i].text, name + ": text " + std::to_string(i) + " '" + got[i].text + "' != '" + wants[i].text + "'");
        expect(near(got[i].x - ox, wants[i].x), name + ": x of '" + wants[i].text + "' " + std::to_string(got[i].x - ox) + " != " + std::to_string(wants[i].x));
    }
}

// Every row also runs on the legacy loop: a "." word forces it (the text is then followed by an extra token).
static void rows_basic() {
    {   fixture f(P(100), "<div id=p>" + A(30) + "</div>");
        check_paint("A30 w100", f, {{A(15), 0}, {ELL, 90}});
        expect(near(overflow_x(f, "p"), 80.f), "A30 w100: scrollWidth stays 180 (overflow " + std::to_string(overflow_x(f, "p")) + ")");
        const auto d = paint(f);
        expect(d.size() == 2 && near(d[0].w, 90.f) && near(d[1].w, 5.f), "A30 w100: widths 90 + 5");
        expect(near(d[1].y, d[0].y), "A30 w100: ellipsis on the line of the text");
    }
    {   fixture f(P(100), "<div id=p>" + A(16) + "</div>"); check_paint("A16 w100 fits", f, {{A(16), 0}}); }
    {   fixture f(P(100), "<div id=p>" + A(17) + "</div>"); check_paint("A17 w100", f, {{A(15), 0}, {ELL, 90}}); }
    {   fixture f(P(120), "<div id=p>" + A(20) + "</div>"); check_paint("A20 w120 equality fits", f, {{A(20), 0}}); }
    {   fixture f(P(119), "<div id=p>" + A(20) + "</div>"); check_paint("A20 w119", f, {{A(19), 0}, {ELL, 114}}); }
    {   fixture f(P(40), "<div id=p>AAA BBB CCC AAA BBB CCC AAA</div>");
        check_paint("words w40", f, {{"AAA", 0}, {" ", 18}, {"BB", 21}, {ELL, 31}}); }
    {   fixture f(P(27), "<div id=p>AAA BBB</div>");   // the first word after the space does not fit at all
        check_paint("AAA BBB w27", f, {{"AAA", 0}, {" ", 18}, {ELL, 21}}); }
    // legacy twin: a punctuation word forces the per-token loop
    {   fixture f(P(100), "<div id=p>" + A(30) + " .</div>"); check_paint("legacy A30 w100", f, {{A(15), 0}, {ELL, 90}}); }
    {   fixture f(P(40), "<div id=p>AAA BBB CCC.</div>"); check_paint("legacy words w40", f, {{"AAA", 0}, {" ", 18}, {"BB", 21}, {ELL, 31}}); }
    {   fixture f(P(27), "<div id=p>AAA BBB.</div>"); check_paint("legacy AAA BBB. w27", f, {{"AAA", 0}, {" ", 18}, {ELL, 21}}); }
    {   fixture f(P(100), "<div id=p><span style='padding:0 .001px'>" + A(30) + "</span></div>");
        const auto d = paint(f); expect(joined(d) == A(15) + ELL, "padded inline wrapper (legacy loop): " + joined(d)); }
}

static void rows_atoms() {
    const std::string chip = "#chip{display:inline-block;width:10px;height:10px;background:#f88}";
    {   fixture f(P(40) + chip, "<div id=p>AAA <i id=chip></i>BBB</div>");
        expect(f.status == AETHER_OK, "chip10 status");
        check_paint("chip10 before the cut", f, {{"AAA", 0}, {" ", 18}, {ELL, 31}});
        expect(near(f.rect("chip").x - f.rect("p").x, 21.f) && near(f.rect("chip").width, 10.f), "chip10 geometry");
        expect(aether_layout_result_hit_test(f.layout, f.rect("chip").x + 5, f.rect("chip").y + 5) == node(f, "chip"), "chip10 painted: hit test returns the chip");
        expect(near(overflow_x(f, "p"), 6.f), "chip10: scrollable extent still counts BBB (" + std::to_string(overflow_x(f, "p")) + ")");
    }
    {   fixture f(P(40) + "#chip{display:inline-block;width:16px;height:10px;background:#f88}", "<div id=p>AAA <i id=chip></i>BBB</div>");
        check_paint("chip16 hidden (partly visible)", f, {{"AAA", 0}, {" ", 18}, {ELL, 21}});
        const auto hit = aether_layout_result_hit_test(f.layout, f.rect("chip").x + 5, f.rect("chip").y + 5);
        expect(hit == node(f, "p"), "chip16 hidden (partly visible): hit test returns the container");
        aether_input_hit_part_t part{}; aether_node_t owner{};
        expect(aether_layout_result_hit_test_input(f.layout, f.map, f.rect("chip").x + 5, f.rect("chip").y + 5, nullptr, nullptr, &part, &owner) == AETHER_OK &&
               owner == node(f, "p"), "chip16 hidden (partly visible): input hit test returns the container");
    }
    {   fixture f(P(40) + "#chip{display:inline-block;width:60px;height:10px;background:#f88}", "<div id=p><i id=chip></i>BBB</div>");
        check_paint("first atom kept", f, {{ELL, 60}});
        expect(aether_layout_result_hit_test(f.layout, f.rect("chip").x + 5, f.rect("chip").y + 5) == node(f, "chip"), "first atom: painted and hit-testable");
    }
}

static void rows_min_one() {
    for (int w : {4, 9}) {
        fixture f(P(w), "<div id=p>AAAA</div>");
        check_paint("AAAA w" + std::to_string(w), f, {{"A", 0}, {ELL, 6}});
    }
    {   fixture f("#p{width:0;padding:0 6px;" + std::string(BASE) + "}", "<div id=p>AAAA</div>");
        check_paint("width 0 + padding", f, {{"A", 6}, {ELL, 12}}); }
}

static void rows_flex() {
    const std::string item = "#i{flex:1 1 120px;min-width:0;" + std::string(BASE) + "}#s{width:50px}#p{display:flex;width:200px}";
    {   fixture f(item, "<div id=p><div id=i>" + A(30) + "</div><div id=s>x</div></div>");
        expect(near(f.rect("i").width, 150.f), "flex item width 150 (" + std::to_string(f.rect("i").width) + ")");
        const auto d = paint(f);
        const auto* e = find(d, ELL); const auto* t = find(d, A(24));
        expect(t && e && near(e->x - f.rect("i").x, 144.f), "flex item: 24 A + ellipsis at 144");
    }
    {   fixture f("#i{flex:1 1 120px;" + std::string(BASE) + "}#s{width:50px}#p{display:flex;width:200px}", "<div id=p><div id=i>" + A(30) + "</div><div id=s>x</div></div>");
        const auto d = paint(f);
        expect(find(d, A(24)) && find(d, ELL), "flex item without min-width:0 but overflow:hidden: same (automatic minimum is 0)"); }
    {   fixture f("#p{display:flex;width:100px;" + std::string(BASE) + "}", "<div id=p>" + A(30) + "</div>");
        const auto d = paint(f);
        expect(d.size() == 1 && d[0].text == A(30) && !has_ellipsis(d), "flex container with direct text: the anonymous item is overflow:visible, no ellipsis"); }
    {   fixture f("#p{display:flex;width:100px;" + std::string(BASE) + "}", "<div id=p><span>" + A(30) + "</span></div>");
        const auto d = paint(f);
        expect(d.size() == 1 && !has_ellipsis(d), "flex container with a span child: no ellipsis"); }
}

static void rows_boxes() {
    {   fixture f(P(100, "padding:0 10px;"), "<div id=p>" + A(30) + "</div>");
        check_paint("padding 0 10px", f, {{A(15), 10}, {ELL, 100}}); }
    {   fixture f(P(100, "white-space:pre;"), "<div id=p>" + A(30) + "\n" + A(10) + "</div>");
        const auto d = paint(f);
        expect(d.size() == 3 && d[0].text == A(15) && d[1].text == ELL && d[2].text == A(10), "pre lines: line 1 truncated, line 2 untouched (" + joined(d) + ")");
        if (d.size() == 3) expect(near(d[2].w, 60.f) && near(d[2].y - d[0].y, 12.f), "pre line 2 geometry");
        expect(near(f.rect("p").height, 24.f), "pre height 24"); }
    {   fixture f(P(100, "white-space:pre;"), "<div id=p>" + A(10) + "\n" + A(30) + "\n" + A(10) + "</div>");
        const auto d = paint(f);
        expect(joined(d) == A(10) + A(15) + ELL + A(10), "three lines: only the middle one is cut (" + joined(d) + ")"); }
    {   fixture f(P(40, "white-space:normal;height:24px;"), "<div id=p>AAAAAAAAAAAA BBB</div>");
        const auto d = paint(f);
        expect(joined(d).find(A(5) + ELL) != std::string::npos && find(d, "BBB") && !find(d, A(12)), "normal wrap: overlong word line cut, line 2 untouched (" + joined(d) + ")");
        const auto* e = find(d, ELL); const auto* b = find(d, "BBB");
        expect(e && near(e->x - f.rect("p").x, 30.f) && b && near(b->y - f.rect("p").y, 12.f), "normal wrap geometry"); }
}

static void rows_overflow_matrix() {
    for (const char* overflow : {"hidden", "clip", "auto", "scroll", "overflow-x:hidden"}) {
        const std::string decl = std::string(overflow).find(':') == std::string::npos ? std::string("overflow:") + overflow : overflow;
        fixture f("#p{width:100px;white-space:nowrap;text-overflow:ellipsis;" + decl + "}", "<div id=p>" + A(30) + "</div>");
        expect(has_ellipsis(paint(f)), std::string("overflow ") + overflow + " ellipsizes");
    }
    {   fixture f("#p{width:100px;white-space:nowrap;text-overflow:ellipsis;overflow:visible}", "<div id=p>" + A(30) + "</div>");
        check_paint("overflow:visible", f, {{A(30), 0}}); }
    {   fixture f("#p{width:100px;white-space:nowrap;overflow:hidden}", "<div id=p>" + A(30) + "</div>");
        check_paint("no text-overflow", f, {{A(30), 0}}); }
    {   fixture f("#p{width:100px;white-space:nowrap;overflow:hidden;text-overflow:clip}", "<div id=p>" + A(30) + "</div>");
        check_paint("text-overflow:clip", f, {{A(30), 0}}); }
    {   fixture f(P(100, "direction:rtl;"), "<div id=p>" + A(30) + "</div>");
        expect(f.status == AETHER_OK && !has_ellipsis(paint(f)), "direction:rtl is skipped, no failure"); }
}

static void rows_alignment() {
    {   fixture f(P(100, "text-align:center;"), "<div id=p>AAA</div>"); check_paint("center fits", f, {{"AAA", 41}}); }
    for (const char* align : {"center", "right"}) {
        fixture f(P(100, std::string("text-align:") + align + ";"), "<div id=p>" + A(30) + "</div>");
        check_paint(std::string("overflow + ") + align, f, {{A(15), 0}, {ELL, 90}});
    }
}

static void rows_styles() {
    {   fixture f(P(40) + "#p span{font-size:20px}", "<div id=p><span>" + A(8) + "</span></div>");
        const auto d = paint(f);
        expect(d.size() == 2 && d[0].text == "AA" && near(d[0].w, 24.f) && near(d[0].font_size, 20.f), "span font: AA with the span font (" + joined(d) + ")");
        if (d.size() == 2) expect(d[1].text == ELL && near(d[1].x - f.rect("p").x, 24.f) && near(d[1].w, 5.f) && near(d[1].font_size, 10.f),
                                  "ellipsis in the container style (10px), at 24, width 5");
    }
    {   fixture f("#p{width:41px;font-size:20px;" + std::string(BASE) + "}", "<div id=p>" + A(10) + "</div>");
        const auto d = paint(f);
        expect(d.size() == 2 && d[0].text == "AA" && d[1].text == ELL && near(d[1].x - f.rect("p").x, 24.f) && near(d[1].w, 10.f) && near(d[1].font_size, 20.f),
               "container 20px: AA + ellipsis x24 w10"); }
    {   fixture f(P(50), "<div id=p>AAA<b>" + rep("B", 12) + "</b></div>");
        const auto d = paint(f);
        expect(d.size() == 3 && d[0].text == "AAA" && d[1].text == rep("B", 5) && d[2].text == ELL && near(d[2].x - f.rect("p").x, 43.f),
               "AAA + five B + ellipsis x43 (" + joined(d) + ")"); }
}

static void rows_hit() {
    fixture f(P(100), "<div id=p>" + A(30) + "</div>");
    const auto r = f.rect("p");
    const auto hit = [&](float x) { return aether_layout_result_hit_test(f.layout, r.x + x, r.y + 5); };
    expect(hit(93) == node(f, "p"), "hit over the ellipsis returns the container");
    expect(hit(40) == node(f, "p"), "hit over the kept text returns the container");
    expect(hit(97) == node(f, "p"), "hit over the empty tail returns the container");
    expect(hit(150) != node(f, "p"), "hit outside the box does not return the container");
    {   // text-overflow:clip / no ellipsis: the clipped overflow is not hit-testable either (Chrome parity)
        fixture c("#p{width:100px;overflow:hidden;white-space:nowrap}", "<div id=p>" + A(30) + "</div>");
        const auto cr = c.rect("p");
        expect(aether_layout_result_hit_test(c.layout, cr.x + 126, cr.y + 5) != node(c, "p"), "clipped overflow is not hit-testable (clip)");
    }
    {   // the same inside a column flex container (the shape of the visual fixture rows)
        fixture c("#col{display:flex;flex-direction:column;align-items:flex-start}#col>div{margin:0 0 6px 0}#p{width:100px;overflow:hidden;white-space:nowrap;font-size:10px}",
                  "<div id=col><div id=q>x</div><div id=p>" + A(30) + "</div></div>");
        const auto cr = c.rect("p");
        expect(aether_layout_result_hit_test(c.layout, cr.x + 126, cr.y + 5) != node(c, "p"), "clipped overflow of a flex item is not hit-testable");
    }
    for (float x : {93.f, 40.f}) {
        aether_input_hit_part_t part{}; aether_node_t owner{};
        expect(aether_layout_result_hit_test_input(f.layout, f.map, r.x + x, r.y + 5, nullptr, nullptr, &part, &owner) == AETHER_OK &&
               part == AETHER_INPUT_HIT_CONTENT && owner == node(f, "p"), "input hit returns the container");
    }
    // the ellipsis box belongs to the container (hit owner / lookup)
    const auto frs = f.fragments("p");
    expect(frs.size() == 2 && frs[1].text == ELL, "enumeration sees the kept prefix and the ellipsis box");
    // a snapshot clone keeps the hidden flag (chip hidden, then cloned)
    fixture g(P(40) + "#chip{display:inline-block;width:16px;height:10px}", "<div id=p>AAA <i id=chip></i>BBB</div>");
    aether_layout_result_t clone{};
    expect(aether_layout_clone_snapshot(g.layout, &clone) == AETHER_OK && clone, "clone snapshot");
    if (clone) {
        const auto rect = g.rect("chip");
        expect(aether_layout_result_hit_test(clone, rect.x + 5, rect.y + 5) == node(g, "p"), "clone keeps the hidden chip hidden");
        aether_layout_result_destroy(clone);
    }
}

static void rows_whitespace() {
    // pre-wrap trailing spaces hang and never trigger the ellipsis (Chrome); pre spaces do count
    {   fixture f(P(100, "white-space:pre-wrap;"), "<div id=p>" + A(16) + "   </div>");
        const auto d = paint(f); expect(!has_ellipsis(d), "pre-wrap hanging spaces: no ellipsis (" + joined(d) + ")"); }
    {   fixture f(P(100, "white-space:pre-wrap;"), "<div id=p>" + A(15) + ".   </div>");
        const auto d = paint(f); expect(!has_ellipsis(d), "pre-wrap hanging spaces after punctuation (hanging resolver): no ellipsis (" + joined(d) + ")"); }
    {   fixture f(P(100, "white-space:pre;"), "<div id=p>" + A(16) + "   </div>");
        const auto d = paint(f); expect(has_ellipsis(d) && d[0].text == A(15), "pre spaces count: ellipsis (" + joined(d) + ")"); }
    {   fixture f(P(100), "<div id=p>AAAA   </div>"); const auto d = paint(f);
        expect(!has_ellipsis(d), "trailing collapsible space: no ellipsis"); }
    {   fixture f(P(96), "<div id=p>" + A(16) + " </div>"); const auto d = paint(f);
        expect(!has_ellipsis(d), "collapsible trailing space beyond the limit does not count"); }
}

static void rows_clusters() {
    const std::string e_acute = u8({'e', 0x0301});
    const std::string family = u8({0x1F468, 0x200D, 0x1F469, 0x200D, 0x1F467});
    {   fixture f(P(50), "<div id=p>" + rep(e_acute, 20) + "</div>");
        const auto d = paint(f);
        expect(d.size() == 2 && d[0].text == rep(e_acute, 9) && d[1].text == ELL && near(d[1].x - f.rect("p").x, 45.f),
               "combining clusters stay whole: 9 clusters + ellipsis (" + joined(d) + ")"); }
    {   fixture f(P(40), "<div id=p>" + rep(family, 5) + "</div>");
        const auto d = paint(f);
        expect(d.size() == 2 && d[0].text == rep(family, 2) && d[1].text == ELL, "ZWJ family clusters stay whole"); }
    {   host_log().clear(); host_logging() = true;
        fixture f(P(100), "<div id=p>" + A(20000) + "</div>");
        host_logging() = false;
        const auto d = paint(f);
        expect(f.status == AETHER_OK && d.size() == 2 && d[0].text == A(15) && d[1].text == ELL, "20000 character token completes and is cut");
        expect(host_log().size() <= 64, "20000 character token: host calls bounded (" + std::to_string(host_log().size()) + ")"); }
}

// text-overflow:clip / absent are byte-identical to the pre-change behaviour: the same text commands, and with
// ellipsis on FITTING lines no extra host call at all (the ellipsis is measured lazily).
static void rows_zero_cost() {
    const std::vector<std::pair<std::string, std::string>> pages = {
        {"#p{width:200px;overflow:hidden;white-space:nowrap}", "<div id=p>AAA BBB CCC</div>"},
        {"#p{width:200px;overflow:hidden;white-space:normal}", "<div id=p>AAA BBB CCC AAA BBB CCC AAA BBB CCC AAA BBB CCC AAA BBB CCC AAA</div>"},
        {"#p{width:200px;overflow:hidden;white-space:nowrap}", "<div id=p>AAA, BBB. CC!</div>"},
        {"#p{width:200px;overflow:hidden;white-space:pre-wrap}", "<div id=p>AAA BBB\nCCC   </div>"},
    };
    for (const auto& page : pages) {
        std::vector<std::string> plain, ellipsis;
        host_log().clear(); host_logging() = true; { fixture f(page.first, page.second); expect(f.status == AETHER_OK, "zero cost clip"); } plain = host_log();
        host_log().clear(); { fixture f(page.first + "#p{text-overflow:ellipsis}", page.second); expect(f.status == AETHER_OK, "zero cost ellipsis"); } ellipsis = host_log();
        host_logging() = false;
        expect(plain == ellipsis, "ellipsis on fitting lines makes zero extra host calls: " + page.second);
    }
}

// Shrink-to-fit boxes (inline-block, flex item without a declared width): a text that exactly fits has no ellipsis.
static void rows_shrink_to_fit() {
    const std::string decl = "overflow:hidden;text-overflow:ellipsis;white-space:nowrap;";
    {   fixture f("#c{display:inline-block;" + decl + "}", "<div id=w><div id=c>AAA BBB</div></div>");
        const auto d = paint(f);
        expect(d.size() == 3 && !has_ellipsis(d) && near(f.rect("c").width, 36.f), "auto-width inline-block: exact fit, no ellipsis (" + joined(d) + ")"); }
    {   fixture f("#c{display:inline-block;max-width:30px;" + decl + "}", "<div id=w><div id=c>AAA BBB</div></div>");
        const auto d = paint(f);
        expect(near(f.rect("c").width, 30.f) && joined(d) == "AAA " + ELL, "inline-block max-width below max-content: ellipsis (" + joined(d) + ")"); }
    {   fixture f("#p{display:flex;width:300px}#i{" + decl + "}", "<div id=p><div id=i>AAA BBB</div></div>");
        const auto d = paint(f);
        expect(!has_ellipsis(d) && near(f.rect("i").width, 36.f), "flex item without declared width: exact fit, no ellipsis"); }
    {   fixture f("#p{display:flex;width:300px}#i{" + decl + "}#j{width:290px}", "<div id=p><div id=i>AAA BBB</div><div id=j>x</div></div>");
        const auto d = paint(f);
        expect(has_ellipsis(d), "flex item shrunk below max-content: ellipsis (" + joined(d) + ")"); }
    {   fixture f("#c{display:inline-block;" + decl + "}", "<div id=w><div id=c>AAA, BBB</div></div>");   // legacy loop
        const auto d = paint(f);
        expect(!has_ellipsis(d), "legacy loop shrink-to-fit exact fit: no ellipsis (" + joined(d) + ")"); }
}

// A table cell whose engine width already holds its nowrap text is unchanged: zero extra host calls (P1-10 untouched).
static void rows_table() {
    const std::string table = "table{display:table}tr{display:table-row}td{display:table-cell}";
    const std::string cell = "<table><tr><td id=c>AAAA BBBB</td></tr></table>";
    std::vector<std::string> plain, ellipsis;
    host_log().clear(); host_logging() = true;
    { fixture f(table + "#c{overflow:hidden;white-space:nowrap}", cell); expect(f.status == AETHER_OK, "table clip status"); plain = host_log(); }
    host_log().clear();
    { fixture f(table + "#c{overflow:hidden;white-space:nowrap;text-overflow:ellipsis}", cell);
      expect(f.status == AETHER_OK && !has_ellipsis(paint(f)), "table cell: no ellipsis, width holds the text"); ellipsis = host_log(); }
    host_logging() = false;
    expect(plain == ellipsis, "table cell with text-overflow: ellipsis makes zero extra host calls");
}

int main() {
    rows_basic();
    rows_atoms();
    rows_min_one();
    rows_flex();
    rows_boxes();
    rows_overflow_matrix();
    rows_alignment();
    rows_styles();
    rows_hit();
    rows_whitespace();
    rows_clusters();
    rows_zero_cost();
    rows_shrink_to_fit();
    rows_table();
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("PASS text overflow layout");
    return 0;
}
