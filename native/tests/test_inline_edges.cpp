// INL-01a: horizontal margin + border + padding of non-atomic inline elements take part in line layout.
// Rules (Blink third_party/blink/renderer/core/layout/inline/line_breaker.cc:4096 ComputeOpenTagResult, :4116
// HandleOpenTag, :4169 HandleCloseTag, :2625 RewindTrailingOpenTags) measured in Chrome 159 (headless, DPR 1, Arial
// 16px / line-height 20px; work/INL-01a/scratch and validator_scratch): the start edge (margin + border + padding of
// the start side) is added once, when the first non-space content of the box is placed (a break right after the open
// tag moves it to the next line); the end edge once, at the close tag; a word and the end edges that close right after
// it are one unit; slice semantics on wrapped boxes; percentages resolve against the containing block width and are 0
// in intrinsic sizes. The host double here has 8 px per character (also for a space) at 16px, so the numbers below are
// the same rules with that metric (each row names the Chrome case it mirrors); the real-Arial comparison is the visual
// fixture set tests/visual/fixtures/INL-01a. Gate: the LH-01 text-measure opt-in (layout_baseline_model), like LH-02.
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

struct frag { std::string text; float x, y; };

struct fixture {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t map{};
    aether_layout_engine_t engine{}; aether_layout_result_t layout{};
    // `parent_css` is appended to the #c rule (base: width 300px). `shell` 0 = #c in a block; 1 = #c is an item of a
    // column flex container (its height then comes from the height probe measure_inline_items_height).
    fixture(const std::string& parent_css, const std::string& children, bool opt_in, int shell = 0) {
        REQUIRE(aether_doc_create(&doc) == AETHER_OK);
        const std::string open = shell == 1 ? "<div id='o' style='display:flex;flex-direction:column'>" : "";
        const std::string close = shell == 1 ? "</div>" : "";
        const auto html = std::string("<!doctype html><html><body>") + open + "<div id='c'>" + children + "</div>" + close + "</body></html>";
        REQUIRE(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK);
        aether_style_runtime_options_t options{};
        aether_style_environment_t environment{800, 600, 1, 16, 0, 0, 0};
        REQUIRE(aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime) == AETHER_OK);
        int64_t sheet;
        const auto source = std::string("*{margin:0;padding:0} html,body,div{display:block} #c{width:300px;font-size:16px;line-height:20px;") + parent_css + "}";
        aether_style_runtime_add_stylesheet(runtime, source.c_str(), 0, "inl01a", &sheet, nullptr);
        aether_style_update_t* updates{};
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        REQUIRE(count >= 0); aether_style_updates_free(updates, count);
        aether_style_revision_t revision{};
        REQUIRE(aether_style_runtime_retain_revision(runtime, &revision) == AETHER_OK);
        REQUIRE(aether_style_revision_create_map(revision, &map) == AETHER_OK);
        aether_style_revision_destroy(revision);
        REQUIRE(aether_layout_create(nullptr, nullptr, &engine) == AETHER_OK);
        aether_layout_set_contextual_text_measurer(engine, host, nullptr);
        if (opt_in) aether_layout_set_text_measure_options(engine, AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
        REQUIRE(aether_layout_layout(engine, doc, map, 800, 600, nullptr, nullptr, &layout) == AETHER_OK);
    }
    aether_layout_box_t box(const char* id) {
        auto node = aether_doc_get_element_by_id(doc, id);
        return node ? aether_layout_result_find_primary_box(layout, node) : nullptr;
    }
    float height(const char* id) { return aether_layout_box_get_border_box(box(id)).height; }
    float width(const char* id) { return aether_layout_box_get_border_box(box(id)).width; }
    float left(const char* id) {
        auto b = box(id);
        return b ? aether_layout_box_get_border_box(b).x - aether_layout_box_get_border_box(box("c")).x : NAN;
    }
    float top(const char* id) {
        auto b = box(id);
        return b ? aether_layout_box_get_border_box(b).y - aether_layout_box_get_border_box(box("c")).y : NAN;
    }
    // The non-space text fragments that are direct children of #c, in order, relative to #c.
    std::vector<frag> frags() {
        std::vector<frag> out;
        auto c = box("c");
        const auto origin = aether_layout_box_get_border_box(c);
        for (int i = 0; i < aether_layout_box_get_child_count(c); ++i) {
            auto child = aether_layout_box_get_child(c, i);
            if (aether_layout_box_get_kind(child) != 2) continue;
            char* t = aether_layout_box_get_text(child);
            std::string text = t ? t : "";
            aether_string_free(t);
            if (text.find_first_not_of(' ') == std::string::npos) continue;
            out.push_back({text, aether_layout_box_get_x(child) - origin.x, aether_layout_box_get_y(child) - origin.y});
        }
        return out;
    }
    ~fixture() { aether_layout_result_destroy(layout); aether_layout_destroy(engine); aether_style_map_destroy(map); aether_style_runtime_destroy(runtime); aether_doc_destroy(doc); }
};

static int failures = 0;
static void check(float actual, float expected, const std::string& what) {
    if (std::isnan(actual) || std::fabs(actual - expected) > .01f) {
        std::fprintf(stderr, "FAIL %s: expected %.3f, got %.3f\n", what.c_str(), expected, actual);
        ++failures;
    }
}

// A row: container css, html, the non-space fragments in order (text, x, y) and the height of #c.
struct row {
    const char* name; const char* css; const char* html;
    std::vector<frag> frags; float height;
};

#define SP(css) "<span style=\"" css "\">"
static const std::vector<row>& rows() {
    static const std::vector<row> kRows = {
    // ---- single line: `x <span S>Hello</span> y`; x 0..8, space, Hello at 16 + lead, y at 64 + lead + trail (Chrome #1-#14)
    {"e1 padding 0 10px", "", "x " SP("padding:0 10px") "Hello</span> y", {{"x",0,0},{"Hello",26,0},{"y",84,0}}, 20},
    {"e2 border 2px solid", "", "x " SP("border:2px solid #000") "Hello</span> y", {{"x",0,0},{"Hello",18,0},{"y",68,0}}, 20},
    {"e3 margin 0 7px", "", "x " SP("margin:0 7px") "Hello</span> y", {{"x",0,0},{"Hello",23,0},{"y",78,0}}, 20},
    {"e4 pad10 + border2 + margin7", "", "x " SP("padding:0 10px;border:2px solid #000;margin:0 7px") "Hello</span> y", {{"x",0,0},{"Hello",35,0},{"y",102,0}}, 20},
    {"e5a padding-left only", "", "x " SP("padding-left:10px") "Hello</span> y", {{"x",0,0},{"Hello",26,0},{"y",74,0}}, 20},
    {"e5b padding-right only", "", "x " SP("padding-right:10px") "Hello</span> y", {{"x",0,0},{"Hello",16,0},{"y",74,0}}, 20},
    {"e5c border-left only", "", "x " SP("border-left:4px solid #000") "Hello</span> y", {{"x",0,0},{"Hello",20,0},{"y",68,0}}, 20},
    {"e6a em of the own font", "", "x " SP("padding:0 .5em") "Hello</span> y", {{"x",0,0},{"Hello",24,0},{"y",80,0}}, 20},
    {"e6b rem", "", "x " SP("padding:0 2rem") "Hello</span> y", {{"x",0,0},{"Hello",48,0},{"y",128,0}}, 20},
    {"e7 padding percent of the containing block", "", "x " SP("padding:0 10%") "Hello</span> y", {{"x",0,0},{"Hello",46,0},{"y",124,0}}, 20},
    {"e7b margin percent", "", "x " SP("margin:0 10%") "Hello</span> y", {{"x",0,0},{"Hello",46,0},{"y",124,0}}, 20},
    {"e8 negative margins", "", "x " SP("margin:0 -7px") "Hello</span> y", {{"x",0,0},{"Hello",9,0},{"y",50,0}}, 20},
    {"e9 nested padding", "", "x " SP("padding:0 10px") SP("padding:0 5px") "Hello</span></span> y", {{"x",0,0},{"Hello",31,0},{"y",94,0}}, 20},
    {"e10 empty box occupies its edges", "", "x" SP("padding:0 10px") "</span>y", {{"x",0,0},{"y",28,0}}, 20},
    {"e10b leading space after an empty box is dropped", "", SP("padding:0 10px") "</span> Hello", {{"Hello",20,0}}, 20},
    {"e10c one space kept after x and an empty box", "", "x" SP("padding:0 10px") "</span> Hello", {{"x",0,0},{"Hello",36,0}}, 20},
    {"e11a space before the close tag stays, the next one collapses", "", "x " SP("padding:0 10px") "Hello </span> y", {{"x",0,0},{"Hello",26,0},{"y",84,0}}, 20},
    {"e11b space after the open tag follows the edge", "", "x" SP("padding:0 10px") " Hello</span>", {{"x",0,0},{"Hello",26,0}}, 20},
    {"e11c space after the open tag collapses into the one before", "", "x " SP("padding:0 10px") " Hello</span>", {{"x",0,0},{"Hello",26,0}}, 20},
    {"e12 border style none takes no space", "", "x " SP("border:5px none") "Hello</span> y", {{"x",0,0},{"Hello",16,0},{"y",64,0}}, 20},
    {"e12b vertical padding only", "", "x " SP("padding:10px 0") "Hello</span> y", {{"x",0,0},{"Hello",16,0},{"y",64,0}}, 20},
    // ---- wrapping (which line carries which edge)
    {"e13 slice: start edge on the opening line only, end edge after the last word (Chrome 150px)", "width:150px",
        "aaaa bbbb " SP("padding:0 10px;border:2px solid #000;margin:0 7px") "cccc dddd eeee ffff</span> gggg",
        {{"aaaa",0,0},{"bbbb",40,0},{"cccc",99,0},{"dddd",0,20},{"eeee",40,20},{"ffff",80,20},{"gggg",0,40}}, 60},
    {"e14 the whole edge + word moves (Chrome 120px)", "width:120px", "aaaa " SP("padding-left:50px") "bbbb cccc dddd</span>",
        {{"aaaa",0,0},{"bbbb",50,20},{"cccc",0,40},{"dddd",40,40}}, 60},
    {"e15a break after the open tag moves the edge (R1, Chrome wrap_open_edge)", "width:120px", "aaaaaaaaaaaa " SP("padding:0 20px") "bbbb</span>",
        {{"aaaaaaaaaaaa",0,0},{"bbbb",20,20}}, 40},
    {"e15b the edge before a space moves too (Chrome wrap_open_exact)", "width:120px", "aaaaaaaaaaaa" SP("padding:0 20px") " bbbb</span>",
        {{"aaaaaaaaaaaa",0,0},{"bbbb",20,20}}, 40},
    {"e15c nothing earlier to break at: the edges overflow (R3b)", "width:120px", SP("padding:0 20px") "aaaaaaaaaaaa</span> bbbb cc",
        {{"aaaaaaaaaaaa",20,0},{"bbbb",0,20},{"cc",40,20}}, 40},
    {"e15d end edge overflows when the word is alone on the line (Chrome R3b)", "width:110px", SP("padding-right:30px") "aaaaaaaaaaa</span> bbbb",
        {{"aaaaaaaaaaa",0,0},{"bbbb",0,20}}, 40},
    {"e16a word + end edge are one unit (R3, Chrome cccc moves)", "width:120px", "aaaa bbbb " SP("padding-right:30px") "cccc</span> dddd",
        {{"aaaa",0,0},{"bbbb",40,0},{"cccc",0,20},{"dddd",70,20}}, 40},
    {"e16b a space before the close tag releases the edge (R3a)", "width:120px", "aaaa bbbb " SP("padding-right:30px") "cccc </span>dddd",
        {{"aaaa",0,0},{"bbbb",40,0},{"cccc",80,0},{"dddd",0,20}}, 40},
    {"e16c a negative end edge does not rescue the fit test (Chrome w15)", "width:110px", "aaaa bbbb " SP("margin-right:-30px") "cccc</span> dddd",
        {{"aaaa",0,0},{"bbbb",40,0},{"cccc",0,20},{"dddd",10,20}}, 40},
    {"e16d a negative start edge is applied before the fit test (Chrome x1)", "width:150px", "aaaa bbbb cccc " SP("margin-left:-30px") "dddd</span>",
        {{"aaaa",0,0},{"bbbb",40,0},{"cccc",80,0},{"dddd",90,0}}, 20},
    {"e17a a break inside the box ends the line with its start edge: br", "", "aa " SP("padding:0 10px") "bb<br>cc</span> dd",
        {{"aa",0,0},{"bb",34,0},{"cc",0,20},{"dd",34,20}}, 40},
    {"e17b a break before any content takes the start edge (Chrome w3)", "", "x" SP("padding:0 10px") "<br>yy</span>",
        {{"x",0,0},{"yy",0,20}}, 40},
    {"e17c pre newline takes the start edge (Chrome y4)", "", SP("padding:0 10px;white-space:pre") "\nbb</span> y",
        {{"bb",0,20},{"y",34,20}}, 40},
    {"e18a break-word: 35 chars, pad 10, width 100: pieces 11 / 12 / 11 / 1 (Chrome w2: last piece + end edge are one unit)", "width:100px",
        SP("padding:0 10px;overflow-wrap:break-word") "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa</span>",
        {{"aaaaaaaaaaa",10,0},{"aaaaaaaaaaaa",0,20},{"aaaaaaaaaaa",0,40},{"a",0,60}}, 80},
    {"e18b anywhere: same pieces (Chrome w1)", "width:100px",
        SP("padding:0 10px;overflow-wrap:anywhere") "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa</span>",
        {{"aaaaaaaaaaa",10,0},{"aaaaaaaaaaaa",0,20},{"aaaaaaaaaaa",0,40},{"a",0,60}}, 80},
    {"e18c unbreakable word overflows with its start edge", "width:150px", SP("padding:0 10px;border:2px solid #000") "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa</span>",
        {{"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",12,0}}, 20},
    {"e18d pre-wrap span wraps like a plain one", "width:100px", SP("padding:0 10px;white-space:pre-wrap") "aaaa bbbb cccc dddd</span>",
        {{"aaaa",10,0},{"bbbb",50,0},{"cccc",0,20},{"dddd",40,20}}, 40},
    {"e18e a huge start edge: the word overflows next to it, the next word wraps", "width:120px", SP("padding:0 100px") "Hello</span> x",
        {{"Hello",100,0},{"x",0,20}}, 40},
    {"e18f empty box at line start keeps its edge when a word follows (C4)", "width:100px", SP("padding:0 30px") "</span>bbbbbbbbbbb",
        {{"bbbbbbbbbbb",60,0}}, 20},
    {"e18g same with a space between (the space is dropped)", "width:100px", SP("padding:0 30px") "</span> bbbbbbbbbbb",
        {{"bbbbbbbbbbb",60,0}}, 20},
    // ---- atoms
    {"e19a span around an atom: the atom receives the start edge", "", SP("padding:0 10px") "<i id=ib style=\"display:inline-block;width:30px;height:20px\"></i></span> y",
        {{"y",58,5}}, 25},   // the empty inline-block sits on the baseline (LH-02): the line is 20 + descent 5
    {"e19b atom + both edges wrap together", "width:120px", "aaaa bbbb cccc " SP("padding:0 10px") "<i id=ib style=\"display:inline-block;width:20px;height:20px\"></i></span> dd",
        {{"aaaa",0,0},{"bbbb",40,0},{"cccc",80,0},{"dd",48,25}}, 45},
    // ---- alignment (the width includes the edges)
    {"e20a text-align:center", "text-align:center", SP("padding:0 10px") "Hello</span>", {{"Hello",130,0}}, 20},
    {"e20b text-align:right", "text-align:right", SP("padding:0 10px") "Hello</span>", {{"Hello",250,0}}, 20},
    {"e20c text-align:right, a space before the close tag is removed at the line end (Chrome w4)", "text-align:right", SP("padding:0 10px") "Hello </span>", {{"Hello",250,0}}, 20},
    // ---- documented divergences from Chrome: glue across item boundaries (INL-01a2) and nowrap units
    {"X1 expected divergence: glue across items (Chrome keeps bbbb on line 1, y3/v28: break only at the space)", "width:100px", "aaaaaa" SP("padding-left:30px") "bbbb</span> cc",
        {{"aaaaaa",0,0},{"bbbb",30,20},{"cc",70,20}}, 40},
    {"X2 expected divergence: adjacent boxes without a space (Chrome wraps bbbb and cccc together, y3)", "width:100px", "aaaa " SP("padding-right:10px") "bbbb</span>" SP("padding-right:10px") "cccc</span> d",
        {{"aaaa",0,0},{"bbbb",40,0},{"cccc",0,20},{"d",50,20}}, 40},
    {"X3 expected divergence: a nowrap box does not move whole to the next line (Chrome v16: cccc at 10 on line 2)", "width:150px", "aaaa bbbb " SP("padding:0 10px;white-space:nowrap") "cccc dddd eeee</span>",
        {{"aaaa",0,0},{"bbbb",40,0},{"cccc",90,0},{"dddd",130,0},{"eeee",170,0}}, 20},
    {"X4 expected divergence: an empty padded box alone does not create a line (Chrome 20 px)", "", SP("padding:0 10px") "</span>", {}, 0},
    };
    return kRows;
}

// Intrinsic sizes: (name, container css, html, id, width, height); percentages are 0 in the intrinsic size.
struct irow { const char* name; const char* css; const char* html; const char* id; float width; float height; };
static const irow kIRows[] = {
    {"i1 shrink-to-fit inline-block includes the edges (Chrome 81.375)", "", "<span id=ib style=\"display:inline-block\">x " SP("padding:0 10px") "Hello</span> y</span>", "ib", 92, 20},
    {"i2 percent padding is 0 for the intrinsic size, resolved once laid out: y wraps (Chrome 61.375)", "", "<span id=ib style=\"display:inline-block\">x " SP("padding:0 10%") "Hello</span> y</span>", "ib", 72, 40},
    {"i3 space before the close tag: the edge is its own fragment", "", "<span id=ib style=\"display:inline-block\">x " SP("padding:0 10px") "Hello </span>y</span>", "ib", 92, 20},
    {"i4 negative edges are merged into the word (Chrome w8)", "", "<span id=ib style=\"display:inline-block\">x" SP("margin:0 -7px") "Hello</span>y</span>", "ib", 42, 20},
    {"i5 flex item min-content = Hello + edges (Chrome 56.469)", "display:flex;width:60px", "<div id=ib>aa " SP("padding:0 10px") "Hello</span> bb</div>", "ib", 60, 60},
    {"i6 min-content of a wrapping box: the widest word + one edge", "", "<span id=ib style=\"display:inline-block;width:min-content\">aa " SP("padding:0 10px") "bb cc</span></span>", "ib", 26, 60},
    {"i7 min-content of a nowrap box: edge + whole text + edge (Chrome w5; the nowrap box stays on line 1: divergence X3)", "", "<span id=ib style=\"display:inline-block;width:min-content\">aa " SP("padding:0 10px;white-space:nowrap") "bb cc</span></span>", "ib", 60, 20},
    {"i8 max-content with margin and border", "", "<span id=ib style=\"display:inline-block\">" SP("margin:0 7px;border:2px solid #000;padding:0 10px") "Hello</span></span>", "ib", 78, 20},
};

int main() {
    for (const auto& r : rows()) {
        // The same row with the height decided by the final layout (block) and by the probe (column flex item).
        for (int shell = 0; shell < 2; ++shell) {
            const std::string name = std::string(r.name) + (shell ? " [probe]" : "");
            fixture f(r.css, r.html, true, shell);
            const auto got = f.frags();
            if (shell == 0) {
                if (got.size() != r.frags.size()) {
                    std::fprintf(stderr, "FAIL %s: expected %zu fragments, got %zu\n", name.c_str(), r.frags.size(), got.size());
                    ++failures;
                } else {
                    for (size_t i = 0; i < got.size(); ++i) {
                        if (got[i].text != r.frags[i].text) {
                            std::fprintf(stderr, "FAIL %s: fragment %zu text '%s' != '%s'\n", name.c_str(), i, got[i].text.c_str(), r.frags[i].text.c_str());
                            ++failures;
                        }
                        check(got[i].x, r.frags[i].x, name + " '" + r.frags[i].text + "' x");
                        check(got[i].y, r.frags[i].y, name + " '" + r.frags[i].text + "' y");
                    }
                }
            }
            check(f.height("c"), r.height, name + " #c height");
        }
    }
    // Atom positions (the span around an atom: the atom sits after the start edge).
    {
        fixture f("", SP("padding:0 10px") "<i id=ib style=\"display:inline-block;width:30px;height:20px\"></i></span> y", true);
        check(f.left("ib"), 10, "e19a atom x");
    }
    {
        fixture f("width:120px", "aaaa bbbb cccc " SP("padding:0 10px") "<i id=ib style=\"display:inline-block;width:20px;height:20px\"></i></span> dd", true);
        check(f.left("ib"), 10, "e19b atom x on line 2");
        check(f.top("ib"), 20, "e19b atom y");
    }
    for (const auto& r : kIRows) {
        fixture f(r.css, r.html, true);
        check(f.width(r.id), r.width, std::string(r.name) + " width");
        check(f.height(r.id), r.height, std::string(r.name) + " height");
    }
    // LH-02b co-existence: a span with its own strut AND edges; an edge-only box inside a strut box must not pop it.
    {
        fixture f("line-height:normal", "Hello <span id=b style=\"font-size:8px;line-height:24px;padding:0 10px\"><span id=i style=\"display:inline-block;width:1em;height:1em;line-height:1;background:#f00\"></span></span> x", true);
        check(f.height("c"), 24, "e25 strut + edges: line height (LH-02b)");
        check(f.top("i"), 6, "e25 strut + edges: icon top (LH-02b)");
        check(f.left("i"), 58, "e25 strut + edges: icon x = Hello + space + start edge");
    }
    {
        fixture f("line-height:normal", "Hello <span id=b style=\"font-size:8px;line-height:24px\"><span style=\"padding:0 10px\"><span id=i style=\"display:inline-block;width:1em;height:1em;line-height:1;background:#f00\"></span></span></span> x", true);
        check(f.height("c"), 24, "e25b edge-only box inside a strut box: line height");
        check(f.top("i"), 6, "e25b edge-only box inside a strut box: icon top");
    }
    // Gate: without the LH-01 opt-in the old geometry stays (padding of a plain span is ignored), also with a margin-only
    // paragraph, which on an opted-in host moves from the source-unit resolver to the legacy loop (e3: Hello at 23).
    {
        fixture f("", "x " SP("padding:0 10px") "Hello</span> y", false);
        const auto got = f.frags();
        REQUIRE(got.size() == 3);
        check(got[1].x, 16, "gate off: padding ignored");
        check(got[2].x, 64, "gate off: following text");
    }
    {
        fixture f("", "x " SP("margin:0 7px") "Hello</span> y", false);
        const auto got = f.frags();
        REQUIRE(got.size() == 3);
        check(got[1].x, 16, "gate off: margin-only paragraph (source-unit resolver) ignores the margin");
    }
    {
        fixture f("", "x " SP("margin:0 7px") "Hello</span> y", true);
        const auto got = f.frags();
        REQUIRE(got.size() == 3);
        check(got[1].x, 23, "gate on: margin-only paragraph uses the legacy loop with the margin");
    }
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("inline edges PASS");
    return 0;
}
