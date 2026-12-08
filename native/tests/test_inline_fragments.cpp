// INL-01b phase 1: inline box fragments (one record per element and line) published by the layout engine.
// Blink model (third_party/blink/renderer/core, measured in Chrome 159, headless, DPR 1, Arial 16px / line-height 20px;
// work/INL-01B/scratch c1/v1/v2/v3.json): getBoundingClientRect folds gfx::RectF::Union over the quads of the element
// (dom/element.cc:3642-3668, ui/gfx/geometry/rect_f.cc:135-144); the quads are the box fragments of the lines
// (layout/layout_inline.cc:404-475). A boxed inline box is the FONT content box of its own font (rounded ascent + descent, never the
// line-height) widened by its vertical border + padding (layout/inline/inline_box_state.cc:527-583), horizontally the span of its first
// and last leaf widened by its own and the nested boxes' margin / border / padding (:905-985). A culled box takes the union of its
// children. The line-trailing collapsible space is emptied (inline/line_breaker.cc:2650-2700). A <br> is a zero-width control item of
// the enclosing font (inline/logical_line_builder.cc:240-275, 440-452).
// The host double has 8 px per character at 16px (and size/2 in general) and Arial-like rounded ascent / descent (A = round(.9053 s),
// D = round(.2119 s): 14 / 3 at 16px, 9 / 2 at 10px, 27 / 6 at 30px), so a plain span in a 20px line is {y 1, h 17} exactly like Chrome.
// Every expected number below is derived from those rules (each row names the Chrome case it mirrors); the real-Arial comparison is the
// visual fixture set tests/visual/fixtures/INL-01b.
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include <aether/aether_contextual_layout.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define REQUIRE(condition) do { if (!(condition)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); std::abort(); } } while (false)

static aether_text_metrics_t host(const char* text, const aether_computed_style_t* style, float used, float max_width, void*) {
    (void)max_width;
    const float size = style->font_size;
    const float a = std::floor(.9053f * size + .5f), d = std::floor(.2119f * size + .5f), g = std::floor(.0327f * size + .5f);
    const float height = used < 0.f ? a + d + g : used;
    const float baseline = a + std::floor((height - (a + d)) / 2.f);
    const std::string s = text ? text : "";
    if (s.empty()) return {0.f, height, baseline};
    return {static_cast<float>(s.size()) * size * .5f, height, baseline};
}
static int g_metric_calls = 0;
static aether_status_t font_metrics(const aether_computed_style_t* style, aether_font_metrics_t* out, void*) {
    ++g_metric_calls;
    out->ascent = std::floor(.9053f * style->font_size + .5f);
    out->descent = std::floor(.2119f * style->font_size + .5f);
    out->x_height = .519f * style->font_size;
    return AETHER_OK;
}

struct rect { float x, y, w, h; };
struct frag { rect r; uint32_t flags; aether_thicknessf border, padding; };

struct fixture {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t map{};
    aether_layout_engine_t engine{}; aether_layout_result_t layout{};
    // `shell`: 0 = #c in a block; otherwise the html is used as given (the caller writes its own #c).
    fixture(const std::string& parent_css, const std::string& children, bool opt_in = true, bool metrics = true, bool raw = false, bool fragments = true) {
        REQUIRE(aether_doc_create(&doc) == AETHER_OK);
        const auto html = raw ? std::string("<!doctype html><html><body>") + children + "</body></html>"
                              : std::string("<!doctype html><html><body><div id='c'>") + children + "</div></body></html>";
        REQUIRE(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK);
        aether_style_runtime_options_t options{};
        aether_style_environment_t environment{800, 600, 1, 16, 0, 0, 0};
        REQUIRE(aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime) == AETHER_OK);
        int64_t sheet;
        const auto source = std::string("*{margin:0;padding:0} html,body,div{display:block} table{display:table} tbody{display:table-row-group} tr{display:table-row} td{display:table-cell} #c{width:300px;font-size:16px;line-height:20px;") + parent_css + "}";
        aether_style_runtime_add_stylesheet(runtime, source.c_str(), 0, "inl01b", &sheet, nullptr);
        aether_style_update_t* updates{};
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        REQUIRE(count >= 0); aether_style_updates_free(updates, count);
        aether_style_revision_t revision{};
        REQUIRE(aether_style_runtime_retain_revision(runtime, &revision) == AETHER_OK);
        REQUIRE(aether_style_revision_create_map(revision, &map) == AETHER_OK);
        aether_style_revision_destroy(revision);
        REQUIRE(aether_layout_create(nullptr, nullptr, &engine) == AETHER_OK);
        aether_layout_set_contextual_text_measurer(engine, host, nullptr);
        if (metrics) REQUIRE(aether_layout_set_font_metrics(engine, font_metrics, nullptr) == AETHER_OK);
        if (opt_in) aether_layout_set_text_measure_options(engine, AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE | (fragments ? AETHER_TEXT_MEASURE_INLINE_FRAGMENTS : 0u));
        REQUIRE(aether_layout_layout(engine, doc, map, 800, 600, nullptr, nullptr, &layout) == AETHER_OK);
    }
    aether_layout_box_t box(const char* id) {
        auto node = aether_doc_get_element_by_id(doc, id);
        return node ? aether_layout_result_find_primary_box(layout, node) : nullptr;
    }
    // The fragments of element `id`, relative to the border box of #c.
    std::vector<frag> frags(const char* id, aether_layout_result_t result = nullptr) {
        auto node = aether_doc_get_element_by_id(doc, id);
        REQUIRE(node);
        if (!result) result = layout;
        const auto origin = aether_layout_box_get_border_box(aether_layout_result_find_primary_box(result, aether_doc_get_element_by_id(doc, "c")));
        std::vector<frag> out;
        const int count = aether_layout_result_get_inline_fragment_count(result, node);
        for (int i = 0; i < count; ++i) {
            aether_inline_fragment_t f{}; f.size = sizeof(f);
            REQUIRE(aether_layout_result_get_inline_fragment(result, node, i, &f) == AETHER_OK);
            out.push_back({{f.border_box.x - origin.x, f.border_box.y - origin.y, f.border_box.width, f.border_box.height}, f.flags, f.border, f.padding});
        }
        return out;
    }
    ~fixture() { aether_layout_result_destroy(layout); aether_layout_destroy(engine); aether_style_map_destroy(map); aether_style_runtime_destroy(runtime); aether_doc_destroy(doc); }
};

static int failures = 0;
static void note(const std::string& what) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; }
static bool close_to(float a, float b) { return !std::isnan(a) && std::fabs(a - b) <= .02f; }

struct want { const char* id; std::vector<rect> rects; };
struct row { const char* name; const char* css; std::string html; std::vector<want> wants; };

static void check_rows(const std::vector<frag>& got, const want& w, const std::string& name) {
    if (got.size() != w.rects.size()) {
        note(name + " #" + w.id + ": expected " + std::to_string(w.rects.size()) + " fragments, got " + std::to_string(got.size()));
        for (const auto& g : got) std::fprintf(stderr, "    got [%.3f,%.3f,%.3f,%.3f] flags %u\n", g.r.x, g.r.y, g.r.w, g.r.h, g.flags);
        return;
    }
    for (size_t i = 0; i < got.size(); ++i) {
        const auto& g = got[i].r; const auto& e = w.rects[i];
        if (!close_to(g.x, e.x) || !close_to(g.y, e.y) || !close_to(g.w, e.w) || !close_to(g.h, e.h))
            note(name + " #" + w.id + "[" + std::to_string(i) + "]: expected [" + std::to_string(e.x) + "," + std::to_string(e.y) + "," +
                 std::to_string(e.w) + "," + std::to_string(e.h) + "] got [" + std::to_string(g.x) + "," + std::to_string(g.y) + "," +
                 std::to_string(g.w) + "," + std::to_string(g.h) + "]");
    }
}

// The same text with every collapsible space written as a tab outside of tags: the tab sends the run through the legacy loop
// (the source-unit resolver admits only [A-Za-z0-9 \r\n]) with identical geometry, so one row proves two of the three paths.
static std::string tabbed(const std::string& html) {
    std::string out; bool tag = false;
    for (const char c : html) {
        if (c == '<') tag = true;
        out.push_back(!tag && c == ' ' ? '\t' : c);
        if (c == '>') tag = false;
    }
    return out;
}

#define SP(css) "<span style=\"" css "\">"
#define CHIP "padding:4px 9px;border:1px solid #000"
static std::vector<row> rows() {
    return {
    // ---- single line (Chrome c1: plain, lh40, span lh60, 10px / 30px, chip, vpad, margin, background)
    {"plain: the font box, not the 20px line (Chrome y 1 h 17)", "", "x <span id=s>Hello</span> y", {{"s", {{16, 1, 40, 17}}}}},
    {"block line-height 40: only the baseline moves (Chrome y 11 h 17)", "line-height:40px", "x <span id=s>Hello</span> y", {{"s", {{16, 11, 40, 17}}}}},
    {"span line-height 60 (Chrome y 21 h 17)", "", "x <span id=s style=\"line-height:60px\">Hello</span> y", {{"s", {{16, 21, 40, 17}}}}},
    {"span font-size 10px: own ascent / descent (Chrome h 11 y 6)", "", "x <span id=s style=\"font-size:10px\">Hello</span> y", {{"s", {{16, 6, 25, 11}}}}},
    {"span font-size 30px sticks out of the line (Chrome h 33 y -7)", "", "x <span id=s style=\"font-size:30px\">Hello</span> y", {{"s", {{16, -7, 75, 33}}}}},
    {"padding 4px 9px + border 1px: 17 + 2 * 5 high, 20 wider (Chrome -4 / 27)", "", "x <span id=s style=\"" CHIP "\">Hello</span> y", {{"s", {{16, -4, 60, 27}}}}},
    {"padding 10px 0: vertical padding paints outside the line (Chrome y -9 h 37)", "", "x <span id=s style=\"padding:10px 0\">Hello</span> y", {{"s", {{16, -9, 40, 37}}}}},
    {"margin 10px 0 does not change the rect (Chrome y 1 h 17)", "", "x <span id=s style=\"margin:10px 0\">Hello</span> y", {{"s", {{16, 1, 40, 17}}}}},
    {"margin 0 7px: margin excluded, the text moves", "", "x <span id=s style=\"margin:0 7px\">Hello</span> y", {{"s", {{23, 1, 40, 17}}}}},
    {"background only (Chrome y 1 h 17)", "", "x <span id=s style=\"background:#eee\">Hello</span> y", {{"s", {{16, 1, 40, 17}}}}},
    // ---- wrapping
    {"wrapped chip: start edge on the first fragment, end edge on the last, vertical padding on both (Chrome [80,-4,42,27],[0,16,107,27])", "width:120px",
        "aaaa bbbb <span id=s style=\"" CHIP "\">cccc dddd eeee</span>", {{"s", {{0, 16, 82, 27}, {0, 36, 42, 27}}}}},
    {"wrapped background span: one rect per line, the line-end space excluded (Chrome [80,1,32,17],[0,21,97,17])", "width:120px",
        "aaaa bbbb <span id=s style=\"background:#eee\">cccc dddd</span>", {{"s", {{80, 1, 32, 17}, {0, 21, 32, 17}}}}},
    // ---- nesting (Chrome nest, nest_pad, big)
    {"nested boxes that start and end at the same leaf accumulate their edges", "",
        "<span id=o style=\"padding:0 5px\"><span id=i style=\"padding:0 3px\">x</span></span>", {{"o", {{0, 1, 24, 17}}}, {"i", {{5, 1, 14, 17}}}}},
    {"a culled outer takes the union of the padded inner fragment (Chrome nest_pad: both [.., -4, .., 27])", "",
        "<span id=o><span id=i style=\"padding:5px 8px\">Hello</span></span>", {{"o", {{0, -4, 56, 27}}}, {"i", {{0, -4, 56, 27}}}}},
    {"an outer whose child has another font gets its own font box (Chrome big: outer y 6 h 17, inner y -7 h 33)", "",
        "<span id=o><span id=i style=\"font-size:30px\">Hello</span></span>", {{"o", {{0, 6, 75, 17}}}, {"i", {{0, -7, 75, 33}}}}},
    {"a grandchild with another font does NOT box the grandparent: it unites the padded child", "",
        "<span id=g>a<span id=p style=\"padding:5px 8px\"><span id=h style=\"font-size:30px\">H</span></span></span>",
        {{"g", {{0, 1, 39, 27}}}, {"p", {{8, 1, 31, 27}}}, {"h", {{16, -7, 15, 33}}}}},
    // ---- atomic child (Chrome ib)
    {"a box that holds an atomic inline gets its font box, not the union (Chrome y 26 h 17)", "",
        "<span id=s>a <i id=ib style=\"display:inline-block;width:30px;height:40px\"></i> b</span>", {{"s", {{0, 26, 62, 17}}}}},
    // ---- trailing collapsible space (Chrome v2.json t1-t10: real line-end cases)
    {"t1 line-end space excluded", "width:80px", "aaaa <span id=s>bbbb </span>cccc", {{"s", {{40, 1, 32, 17}}}}},
    {"t2 two spaces collapse to the same", "width:80px", "aaaa <span id=s>bbbb </span> cccc", {{"s", {{40, 1, 32, 17}}}}},
    {"t3 nested: the ancestor excludes the space too", "width:80px", "aaaa <span id=o><i id=i>bbbb </i></span>cccc", {{"o", {{40, 1, 32, 17}}}, {"i", {{40, 1, 32, 17}}}}},
    {"t4 a padded span that no longer fits wraps whole; the end edge follows the text, not the dropped space (Chrome [0,21,47.6,17])", "width:76px",
        "aaaa <span id=s style=\"padding:0 6px\">bbbb </span>cccc", {{"s", {{0, 21, 44, 17}}}}},
    {"t5 the space after the close tag is not the span's", "width:80px", "aaaa <span id=s>bbbb</span> cccc", {{"s", {{40, 1, 32, 17}}}}},
    {"t6 an inner dropped space ends the ancestor at the last visible content (Chrome o [40,..] ∪ [80,..,8])", "width:90px",
        "aaaa <span id=o>bbbb <span id=i>x </span></span>cccc dddd", {{"o", {{40, 1, 48, 17}}}, {"i", {{80, 1, 8, 17}}}}},
    {"t7 pre-wrap keeps the hung space (Chrome two rects, union [40,..,40])", "width:80px;white-space:pre-wrap", "aaaa <span id=s>bbbb </span>cccc", {{"s", {{40, 1, 40, 17}}}}},
    {"t8 right aligned: the trailing space takes no part (Chrome [44.4,1,35.6,17])", "width:80px;text-align:right", "aaaa <span id=s>bbbb </span>cccc", {{"s", {{48, 1, 32, 17}}}}},
    {"t9 space before a <br> excluded; the br sits at the end of the visible content", "", "aaaa <span id=s>bbbb </span><br id=b>cccc",
        {{"s", {{40, 1, 32, 17}}}, {"b", {{72, 1, 0, 17}}}}},
    {"t10 mid-line space kept (Chrome s [40,1,40,17])", "", "aaaa <span id=s>bbbb </span><span id=u>x</span>", {{"s", {{40, 1, 40, 17}}}, {"u", {{80, 1, 8, 17}}}}},
    {"rewind: an open tag at the wrap point goes to the next line, no empty rect on line 1 (Chrome [0,21,72,17])", "width:110px",
        "aaaa bbbb <span id=s>cccc dddd</span>", {{"s", {{0, 21, 72, 17}}}}},
    // ---- <br> (Chrome v2/v3: b1 [26.7,1,0,17], b2 [0,21,0,17], leading br [0,1,0,17], 30px span br [33.4,-7,0,33])
    {"br: zero-width rect after the trailing-space removal", "", "aaa <br id=b>cc", {{"b", {{24, 1, 0, 17}}}}},
    {"two br: the second is on an EMPTY line", "", "aaa<br id=b1><br id=b2>cc", {{"b1", {{24, 1, 0, 17}}}, {"b2", {{0, 21, 0, 17}}}}},
    {"a leading br", "", "<br id=b>cc", {{"b", {{0, 1, 0, 17}}}}},
    {"br takes the enclosing font", "", "<span id=s style=\"font-size:30px\">aa<br id=b></span>x", {{"s", {{0, -7, 30, 33}}}, {"b", {{30, -7, 0, 33}}}}},
    {"br inside a span: the span has one rect per line, the zero rect does not widen it (Chrome [31,1,17.8,17],[0,21,16,17])", "",
        "aa <span id=s>bb <br id=b>cc</span>", {{"s", {{24, 1, 16, 17}, {0, 21, 16, 17}}}, {"b", {{40, 1, 0, 17}}}}},
    {"a span that only holds a br", "", "<span id=s><br id=b></span>x", {{"s", {{0, 1, 0, 17}}}, {"b", {{0, 1, 0, 17}}}}},
    {"a span with two br: one fragment per line", "", "<span id=s><br id=b1><br id=b2></span>x", {{"s", {{0, 1, 0, 17}, {0, 21, 0, 17}}}}},
    {"br closes a padded box: the end edge precedes the break", "", "<span id=s style=\"padding:0 5px\">aa</span><br id=b>x", {{"s", {{0, 1, 26, 17}}}, {"b", {{26, 1, 0, 17}}}}},
    // ---- start edge placement (INL-01a edges + Blink HandleOpenTag / RewindTrailingOpenTags; golden pages, fixtures INL-01a edges_single s22 / s27, edges_wrap s3)
    {"a collapsible space right after the open tag follows the start edge: the box starts at the space (Chrome 66.9 wide, x 8)", "",
        "x<span id=s style=\"padding:0 10px\"> <i id=ib style=\"display:inline-block;width:6px;height:6px\"></i>Hello</span> y", {{"s", {{8, 1, 74, 17}}}}},
    {"a preserved newline right after the open tag takes the start edge: one rectangle per line (Chrome union 37 high)", "",
        "<span id=s style=\"padding:0 10px;white-space:pre\">\nbb</span> y", {{"s", {{0, 1, 10, 17}, {0, 21, 26, 17}}}}},
    {"the open tag and the line-end space before the first word move to the next line together (Chrome [0,..,75.6]: start edge on line 2)", "width:120px",
        "aaaaaaaaaaaa<span id=s style=\"padding:0 20px\"> bbbb</span> y", {{"s", {{0, 21, 72, 17}}}}},
    // ---- block in inline: nothing is published (Chrome includes the anonymous block quad)
    {"an element with a block child publishes nothing", "", "x <span id=a>aa <div style=\"width:100px;height:30px\"></div> bb</span> y", {{"a", {}}}},
    };
}

static void run_rows(bool tab_variant, bool pre_wrap_variant) {
    for (const auto& r : rows()) {
        std::string css = r.css, html = r.html;
        if (tab_variant) html = tabbed(html);
        if (pre_wrap_variant) {
            // the hanging resolver: only rows without a trailing / wrapping space are comparable
            if (std::string(r.name).find("plain") != 0) continue;
            css += ";white-space:pre-wrap";
        }
        if (std::getenv("AETHER_TEST_VERBOSE")) std::fprintf(stderr, "row %s\n", r.name);
        fixture f(css, html);
        const std::string name = std::string(tab_variant ? "[legacy loop] " : pre_wrap_variant ? "[hanging resolver] " : "[source units] ") + r.name;
        for (const auto& w : r.wants) check_rows(f.frags(w.id), w, name);
    }
}

static void check(bool ok, const std::string& what) { if (!ok) note(what); }

int main() {
    std::fprintf(stderr, "start\n");
    { const auto r = rows(); std::fprintf(stderr, "rows %zu\n", r.size()); }
    run_rows(false, false);
    run_rows(true, false);
    run_rows(false, true);

    // flags and sliced edges of the wrapped chip
    {
        fixture f("width:120px", "aaaa bbbb <span id=s style=\"" CHIP "\">cccc dddd eeee</span>");
        const auto s = f.frags("s");
        check(s.size() == 2, "chip fragments");
        if (s.size() == 2) {
            check(s[0].flags == (AETHER_INLINE_FRAGMENT_FIRST | AETHER_INLINE_FRAGMENT_BOXED), "chip first flags");
            check(s[1].flags == (AETHER_INLINE_FRAGMENT_LAST | AETHER_INLINE_FRAGMENT_BOXED), "chip last flags");
            check(s[0].border.left == 1 && s[0].border.right == 0 && s[0].border.top == 1 && s[0].border.bottom == 1, "chip first border slice");
            check(s[0].padding.left == 9 && s[0].padding.right == 0 && s[0].padding.top == 4, "chip first padding slice");
            check(s[1].border.left == 0 && s[1].border.right == 1, "chip last border slice");
            check(s[1].padding.left == 0 && s[1].padding.right == 9, "chip last padding slice");
        }
    }
    // a culled box carries no BOXED flag; the br fragment carries BR
    {
        fixture f("", "aa <span id=s>bb<br id=b></span>");
        const auto s = f.frags("s"), b = f.frags("b");
        check(s.size() == 1 && s[0].flags == (AETHER_INLINE_FRAGMENT_FIRST | AETHER_INLINE_FRAGMENT_LAST), "culled span flags");
        check(b.size() == 1 && (b[0].flags & AETHER_INLINE_FRAGMENT_BR) != 0, "br flag");
    }
    // vertical-align:middle moves the box with its baseline shift (Chrome: y 1.844 h 17 with Arial's x-height 8.3; the double uses .519 * size)
    {
        fixture f("", "x <span id=s style=\"vertical-align:middle;font-size:10px;padding:2px 6px;border:1px solid #000\">y</span>");
        const auto s = f.frags("s");
        check(s.size() == 1, "middle fragment");
        if (s.size() == 1) {
            check(close_to(s[0].r.h, 17.f), "middle height " + std::to_string(s[0].r.h));
            check(s[0].r.y > 1.5f && s[0].r.y < 2.2f, "middle y follows the baseline shift " + std::to_string(s[0].r.y));
        }
    }
    // vertical-align on a child boxes the parent (own font box), a padded child alone does not
    {
        fixture f("", "<span id=o>a<span id=i style=\"vertical-align:super\">b</span></span>");
        const auto o = f.frags("o");
        check(o.size() == 1 && (o[0].flags & AETHER_INLINE_FRAGMENT_BOXED) != 0, "a child with vertical-align boxes the parent");
    }
    {
        fixture f("", "<span id=o>a<span id=i style=\"padding:0 4px\">b</span></span>");
        const auto o = f.frags("o");
        check(o.size() == 1 && (o[0].flags & AETHER_INLINE_FRAGMENT_BOXED) == 0, "a padded child alone does not box the parent");
    }
    {
        fixture f("", "<span id=o>a<span id=i style=\"margin:0 4px\">b</span></span>");
        const auto o = f.frags("o");
        check(o.size() == 1 && (o[0].flags & AETHER_INLINE_FRAGMENT_BOXED) != 0, "a child with a margin boxes the parent");
    }
    // the children of a block are shifted one by one after the lines are built: button centring, a table cell, a flex item. The fragment
    // must keep its distance to the text box of its run (the same markup without the shift gives the reference distance).
    {
        const auto distance = [](const char* markup, const char* container) {
            fixture f("", markup, true, true, true);
            const auto owner = f.box(container);
            REQUIRE(owner);
            float text_y = NAN;
            for (int i = 0; i < aether_layout_box_get_child_count(owner); ++i) {
                auto child = aether_layout_box_get_child(owner, i);
                if (aether_layout_box_get_kind(child) == 2) text_y = aether_layout_box_get_y(child);
            }
            const auto node = aether_doc_get_element_by_id(f.doc, "s");
            REQUIRE(aether_layout_result_get_inline_fragment_count(f.layout, node) == 1);
            aether_inline_fragment_t g{}; g.size = sizeof(g);
            REQUIRE(aether_layout_result_get_inline_fragment(f.layout, node, 0, &g) == AETHER_OK);
            return std::make_pair(text_y, g.border_box.y - text_y);
        };
        const char* base = "font-size:16px;line-height:20px;padding:0;border:0";
        const auto b0 = distance((std::string("<button id=bt style=\"display:block;") + base + "\"><span id=s>Hello</span></button>").c_str(), "bt");
        const auto b1 = distance((std::string("<button id=bt style=\"display:block;height:60px;") + base + "\"><span id=s>Hello</span></button>").c_str(), "bt");
        check(b1.first > b0.first + 10.f, "the button content was centred (text y " + std::to_string(b1.first) + " vs " + std::to_string(b0.first) + ")");
        check(close_to(b0.second, b1.second), "button centring moves the fragment with its text: distance " + std::to_string(b1.second) + " vs " + std::to_string(b0.second));
        const auto t0 = distance((std::string("<table style=\"border-spacing:0\"><tr><td id=td style=\"vertical-align:middle;") + base + "\"><span id=s>Hello</span></td></tr></table>").c_str(), "td");
        const auto t1 = distance((std::string("<table style=\"border-spacing:0\"><tr><td id=td style=\"height:60px;vertical-align:middle;") + base + "\"><span id=s>Hello</span></td></tr></table>").c_str(), "td");
        check(t1.first > t0.first + 10.f, "the cell content was centred (text y " + std::to_string(t1.first) + " vs " + std::to_string(t0.first) + ")");
        check(close_to(t0.second, t1.second), "table cell centring moves the fragment with its text: distance " + std::to_string(t1.second) + " vs " + std::to_string(t0.second));
    }
    {
        fixture f("", "<div style=\"display:flex;align-items:center;height:80px;font-size:16px;line-height:20px\"><div style=\"margin-top:7px\"><span id=s>Hello</span></div></div>", true, true, true);
        const auto node = aether_doc_get_element_by_id(f.doc, "s");
        REQUIRE(aether_layout_result_get_inline_fragment_count(f.layout, node) == 1);
        aether_inline_fragment_t g{}; g.size = sizeof(g);
        REQUIRE(aether_layout_result_get_inline_fragment(f.layout, node, 0, &g) == AETHER_OK);
        // 80px container, 20px line + 7px margin: the item is centred => text top = (80 - 27) / 2 + 7 = 33.5, font box +1
        check(close_to(g.border_box.y, 34.5f), "flex centring moves the fragment " + std::to_string(g.border_box.y));
    }
    {
        fixture f("", "Hello <span id=s style=\"font-size:0;line-height:1\"><i id=ib style=\"display:inline-block;width:1em;height:1em;line-height:1\"></i></span> x");
        const auto v = f.frags("s");
        check(v.size() == 1 && v[0].r.h == 0.f, "a font-size:0 box has no font height (Chrome: height 0)");
    }
    // a result clone keeps the fragments (anchors are remapped)
    {
        fixture f("", "aa <span id=s style=\"" CHIP "\">bb</span> cc");
        aether_layout_result_t copy{};
        REQUIRE(aether_layout_clone_snapshot(f.layout, &copy) == AETHER_OK);
        const auto a = f.frags("s"), b = f.frags("s", copy);
        check(a.size() == 1 && b.size() == 1 && close_to(a[0].r.x, b[0].r.x) && close_to(a[0].r.y, b[0].r.y) && close_to(a[0].r.w, b[0].r.w), "clone keeps the fragments");
        aether_layout_result_destroy(copy);
    }
    // gate: a host without the text-measure opt-in (Cairo / JS bridge) publishes nothing; a host without the font callback uses the strut pair
    {
        fixture f("", "aa <span id=s style=\"" CHIP "\">bb</span><br id=b> cc", false);
        check(f.frags("s").empty() && f.frags("b").empty(), "a host without the line model publishes no fragment");
    }
    {
        // the Chrome line model without the INL-01b bit records nothing and makes no font metrics call for plain inline content
        g_metric_calls = 0;
        fixture f("", "aa <span id=s style=\"" CHIP "\">bb</span><br id=b> cc", true, true, false, false);
        check(f.frags("s").empty() && f.frags("b").empty(), "the line model without AETHER_TEXT_MEASURE_INLINE_FRAGMENTS publishes no fragment");
        check(g_metric_calls == 0, "no font metrics call without the bit (got " + std::to_string(g_metric_calls) + ")");
    }
    {
        fixture f("", "x <span id=s>Hello</span> y", true, false);
        const auto s = f.frags("s");
        check(s.size() == 1 && std::fabs(s[0].r.h - 17.f) <= 3.f && std::fabs(s[0].r.y - 1.f) <= 2.f, "strut fallback within the documented error");
    }
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("ok");
    return 0;
}
