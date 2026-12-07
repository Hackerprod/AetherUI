// G5: CSS 2.1 8.3.1 margin collapsing parity. Every table row is a visual fixture (tests/visual/fixtures/G5/<name>.html)
// with the border boxes Chrome 159 measured for it (tests/visual/expected/G5), laid out here by the engine at the same
// viewport. Rows whose names end in _pad keep a 1px body padding so that the body itself does not collapse with its first
// child (that root rule is G5b); text is not part of this table (see the dedicated cases below).
#include <aether/aether.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static unsigned failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s\n", what.c_str()); }
}
static aether_text_metrics_t measure(const char* text, const aether_computed_style_t*, float, void*) {
    return {float(std::strlen(text)) * 10, 10, 8};
}
struct Rect { const char* id; float x, y, w, h; };
struct Case { const char* name; int vw, vh; std::string html, css; std::vector<Rect> rects; };

struct Page {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t map{};
    aether_layout_engine_t engine{}; aether_layout_result_t result{}; int64_t sheet{};
    aether_status_t status = AETHER_OK;
    Page(const std::string& html, const std::string& css, int vw, int vh, bool fixture_reset = true) {
        if (aether_doc_create(&doc) != AETHER_OK) std::exit(2);
        if (aether_doc_parse_html(doc, ("<html><body>" + html + "</body></html>").c_str()) != AETHER_OK) std::exit(2);
        aether_style_environment_t env{float(vw), float(vh), 1, 16, 0, 0, 0};
        if (aether_style_runtime_create(nullptr, &env, nullptr, nullptr, &runtime) != AETHER_OK) std::exit(2);
        if (aether_layout_create(measure, nullptr, &engine) != AETHER_OK) std::exit(2);
        // The engine UA stylesheet is not installed here: make the structural elements blocks like Chrome's UA does.
        const std::string sheet_css = std::string(fixture_reset ? "html,body,div{display:block}" : "") + css;
        if (aether_style_runtime_add_stylesheet(runtime, sheet_css.c_str(), 0, "g5", &sheet, nullptr) != AETHER_OK) std::exit(2);
        aether_style_update_t* updates{};
        int n = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        if (n < 0) std::exit(2);
        aether_style_updates_free(updates, n);
        if (aether_style_runtime_create_resolved_style_map(runtime, doc, &map) != AETHER_OK) std::exit(2);
        status = aether_layout_layout(engine, doc, map, float(vw), float(vh), nullptr, nullptr, &result);
    }
    ~Page() { aether_layout_result_destroy(result); aether_layout_destroy(engine); aether_style_map_destroy(map);
              aether_style_runtime_destroy(runtime); aether_doc_destroy(doc); }
    bool box(const char* id, aether_rectf& out) {
        auto node = std::strcmp(id, "body") == 0 ? aether_doc_get_body(doc) : aether_doc_get_element_by_id(doc, id);
        if (!node || !result) return false;
        auto b = aether_layout_result_find_primary_box(result, node);
        if (!b) return false;
        out = aether_layout_box_get_border_box(b);
        return true;
    }
};
static bool near(float a, float b) { return std::fabs(a - b) < .01f; }

static const std::vector<Case>& cases() {
    static const std::vector<Case> table = {
    {"abs_float_first",400,700,R"HTML(<div id="p1" class="p"><div id="ab" style="position:absolute;margin-top:50px;width:10px;height:10px;background:#000"></div><div id="c1" class="c"></div></div><div id="p2" class="p" style="margin-top:5px"><div id="ab2" style="position:relative;top:3px;margin-top:10px;height:10px;background:#8c8"></div></div>)HTML",
      R"HTML(body{margin:0}
.p{background:#cde}
.c{margin:20px 0;height:10px;background:#e88})HTML",
      {{"body",0,20,400,40},{"p1",0,20,400,10},{"ab",0,70,10,10},{"c1",0,20,400,10},{"p2",0,50,400,10},{"ab2",0,53,400,10}}},
    {"abs_float_first_pad",400,700,R"HTML(<div id="p1" class="p"><div id="ab" style="position:absolute;margin-top:50px;width:10px;height:10px;background:#000"></div><div id="c1" class="c"></div></div><div id="p2" class="p" style="margin-top:5px"><div id="ab2" style="position:relative;top:3px;margin-top:10px;height:10px;background:#8c8"></div></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.p{background:#cde}
.c{margin:20px 0;height:10px;background:#e88})HTML",
      {{"body",0,0,400,61},{"p1",0,21,400,10},{"ab",0,71,10,10},{"c1",0,21,400,10},{"p2",0,51,400,10},{"ab2",0,54,400,10}}},
    {"anchors_after_first",400,300,R"HTML(<div id="p" style="position:relative"><div id="c1" class="c" style="margin-top:30px"></div><div id="c2" class="c" style="margin-top:10px"></div><div id="ab" style="position:absolute;width:10px;height:10px;background:#00f"></div><div id="c3" class="c"></div><div id="ab2" style="position:absolute;width:10px;height:10px;background:#0a0"></div></div>)HTML",
      R"HTML(html,body{line-height:20px}

body{margin:0;padding:1px 0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,102},{"p",0,31,400,70},{"c1",0,31,400,20},{"c2",0,61,400,20},{"ab",0,81,10,10},{"c3",0,81,400,20},{"ab2",0,101,10,10}}},
    {"body_default",400,700,R"HTML(<div id="c1" class="c"></div>)HTML",
      R"HTML(body{margin:8px}
.c{margin-top:20px;margin-bottom:20px;height:20px;background:#e88})HTML",
      {{"body",8,20,384,20},{"c1",8,20,384,20}}},
    {"body_minheight_vh",400,300,R"HTML(<div id="c1" class="c" style="margin-top:30px"></div><div id="c2" class="c"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88}
body{min-height:100vh})HTML",
      {{"body",0,30,400,300},{"c1",0,30,400,20},{"c2",0,50,400,20}}},
    {"body_neg_bottom",400,300,R"HTML(<div id="c1" class="c" style="margin-bottom:-30px"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88}
body{margin:10px})HTML",
      {{"body",10,10,380,20},{"c1",10,10,380,20}}},
    {"body_overflow_hidden",400,300,R"HTML(<div id="c1" class="c" style="margin-top:30px"></div><div id="c2" class="c"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88}
body{overflow:hidden})HTML",
      {{"body",0,30,400,40},{"c1",0,30,400,20},{"c2",0,50,400,20}}},
    {"body_overflow_x",400,300,R"HTML(<div id="c1" class="c" style="margin-top:30px"></div><div id="c2" class="c"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88}
body{overflow-x:hidden})HTML",
      {{"body",0,30,400,40},{"c1",0,30,400,20},{"c2",0,50,400,20}}},
    {"body_small_child",400,700,R"HTML(<div id="c1" class="c"></div>)HTML",
      R"HTML(body{margin:30px}
.c{margin-top:10px;margin-bottom:5px;height:20px;background:#e88})HTML",
      {{"body",30,30,340,20},{"c1",30,30,340,20}}},
    {"empty_bfc",400,300,R"HTML(<div id="a" class="c" style="margin-bottom:10px"></div><div id="e" style="overflow:hidden;margin:30px 0;background:#00f"></div><div id="b" class="c" style="margin-top:5px"></div><div id="f" style="display:flex;margin:30px 0"></div><div id="d" class="c" style="margin-top:5px"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,180},{"a",0,0,400,20},{"e",0,50,400,0},{"b",0,80,400,20},{"f",0,130,400,0},{"d",0,160,400,20}}},
    {"empty_bfc_pad",400,300,R"HTML(<div id="a" class="c" style="margin-bottom:10px"></div><div id="e" style="overflow:hidden;margin:30px 0;background:#00f"></div><div id="b" class="c" style="margin-top:5px"></div><div id="f" style="display:flex;margin:30px 0"></div><div id="d" class="c" style="margin-top:5px"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,181},{"a",0,1,400,20},{"e",0,51,400,0},{"b",0,81,400,20},{"f",0,131,400,0},{"d",0,161,400,20}}},
    {"empty_collapse",400,700,R"HTML(<div id="a" class="a" style="margin-bottom:15px"></div><div id="e1" class="e1"></div><div id="b" class="b" style="margin-top:20px"></div><div id="e2" class="e2"></div><div id="b2" class="b"></div><div id="e3" style="margin:40px 0"></div><div id="e4" style="margin:25px 0"></div><div id="b3" class="b" style="margin-top:5px"></div>)HTML",
      R"HTML(body{margin:0}
.a{height:20px;background:#e88;margin:0}
.e1{margin:10px 0 30px}
.e2{margin:-5px 0 12px}
.b{height:20px;background:#8c8})HTML",
      {{"body",0,0,400,157},{"a",0,0,400,20},{"e1",0,35,400,0},{"b",0,50,400,20},{"e2",0,65,400,0},{"b2",0,77,400,20},{"e3",0,137,400,0},{"e4",0,137,400,0},{"b3",0,137,400,20}}},
    {"empty_collapse_pad",400,700,R"HTML(<div id="a" class="a" style="margin-bottom:15px"></div><div id="e1" class="e1"></div><div id="b" class="b" style="margin-top:20px"></div><div id="e2" class="e2"></div><div id="b2" class="b"></div><div id="e3" style="margin:40px 0"></div><div id="e4" style="margin:25px 0"></div><div id="b3" class="b" style="margin-top:5px"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.a{height:20px;background:#e88;margin:0}
.e1{margin:10px 0 30px}
.e2{margin:-5px 0 12px}
.b{height:20px;background:#8c8})HTML",
      {{"body",0,0,400,158},{"a",0,1,400,20},{"e1",0,36,400,0},{"b",0,51,400,20},{"e2",0,66,400,0},{"b2",0,78,400,20},{"e3",0,138,400,0},{"e4",0,138,400,0},{"b3",0,138,400,20}}},
    {"empty_grid_table",400,300,R"HTML(<div id="a" class="c" style="margin-bottom:10px"></div><div id="g" style="display:grid;margin:30px 0"></div><div id="b" class="c" style="margin-top:5px"></div>)HTML",
      R"HTML(html,body{line-height:20px}

body{margin:0;padding:1px 0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,102},{"a",0,1,400,20},{"g",0,51,400,0},{"b",0,81,400,20}}},
    {"empty_in_parent",400,700,R"HTML(<div id="p1" class="p"><div id="e1" style="margin:30px 0 10px"></div></div><div id="b1" class="b" style="margin-top:15px"></div><div id="p2" class="p"><div id="e2" style="margin:20px 0"></div><div id="x2" class="b"></div></div><div id="b2" class="b"></div>)HTML",
      R"HTML(body{margin:0}
.p{background:#cde}
.b{height:20px;background:#8c8})HTML",
      {{"body",0,30,400,80},{"p1",0,30,400,0},{"e1",0,30,400,0},{"b1",0,30,400,20},{"p2",0,70,400,20},{"e2",0,70,400,0},{"x2",0,70,400,20},{"b2",0,90,400,20}}},
    {"empty_in_parent_pad",400,700,R"HTML(<div id="p1" class="p"><div id="e1" style="margin:30px 0 10px"></div></div><div id="b1" class="b" style="margin-top:15px"></div><div id="p2" class="p"><div id="e2" style="margin:20px 0"></div><div id="x2" class="b"></div></div><div id="b2" class="b"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.p{background:#cde}
.b{height:20px;background:#8c8})HTML",
      {{"body",0,0,400,111},{"p1",0,31,400,0},{"e1",0,31,400,0},{"b1",0,31,400,20},{"p2",0,71,400,20},{"e2",0,71,400,0},{"x2",0,71,400,20},{"b2",0,91,400,20}}},
    {"empty_then_block_then_empty",400,300,R"HTML(<div id="p" style="background:#ccf"><div id="e1" style="margin:30px 0 10px"></div><div id="c1" class="c" style="margin-top:20px;margin-bottom:12px"></div><div id="e2" style="margin:8px 0"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(html,body{line-height:20px}

body{margin:0;padding:1px 0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,84},{"p",0,31,400,20},{"e1",0,31,400,0},{"c1",0,31,400,20},{"e2",0,63,400,0},{"s",0,63,400,20}}},
    {"empty_then_text",400,300,R"HTML(<div id="p" style="background:#ccf;margin-top:5px"><div id="e" style="margin:30px 0 10px"></div>text</div><div id="s" class="c"></div>)HTML",
      R"HTML(html,body{line-height:20px}

body{margin:0;padding:1px 0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,72},{"p",0,31,400,20},{"e",0,31,400,0},{"s",0,51,400,20}}},
    {"empty_with_abs_child",400,700,R"HTML(<div id="a" class="b" style="margin-bottom:6px"></div><div id="r" style="position:relative;margin-bottom:6px"><div id="ab" style="position:absolute;left:0;top:-12px;width:10px;height:10px;background:#000"></div></div><div id="b" class="b"></div>)HTML",
      R"HTML(body{margin:0}
.b{height:20px;background:#8c8})HTML",
      {{"body",0,0,400,46},{"a",0,0,400,20},{"r",0,26,400,0},{"ab",0,14,10,10},{"b",0,26,400,20}}},
    {"empty_with_abs_child_pad",400,700,R"HTML(<div id="a" class="b" style="margin-bottom:6px"></div><div id="r" style="position:relative;margin-bottom:6px"><div id="ab" style="position:absolute;left:0;top:-12px;width:10px;height:10px;background:#000"></div></div><div id="b" class="b"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.b{height:20px;background:#8c8})HTML",
      {{"body",0,0,400,47},{"a",0,1,400,20},{"r",0,27,400,0},{"ab",0,15,10,10},{"b",0,27,400,20}}},
    {"first_with_siblings",400,700,R"HTML(<div id="p1" class="p"><div id="c1" class="c" style="margin-top:30px"></div><div id="c2" class="c" style="margin-top:10px"></div><div id="c3" class="c" style="margin-bottom:25px"></div></div><div id="s1" class="s"></div>)HTML",
      R"HTML(body{margin:0;padding:1px 0}
.p{background:#cde}
.c{height:20px;background:#e88}
.s{height:10px;background:#8c8})HTML",
      {{"body",0,0,400,137},{"p1",0,31,400,70},{"c1",0,31,400,20},{"c2",0,61,400,20},{"c3",0,81,400,20},{"s1",0,126,400,10}}},
    {"fixed_and_min",400,700,R"HTML(<div id="p1" class="p" style="height:50px"><div id="c1" class="c"></div></div><div id="s1" class="s"></div><div id="p2" class="p" style="min-height:50px"><div id="c2" class="c"></div></div><div id="s2" class="s"></div><div id="p3" class="p" style="max-height:20px"><div id="c3" class="c"></div></div><div id="s3" class="s"></div>)HTML",
      R"HTML(body{margin:0}
.c{margin:20px 0;height:10px;background:#e88}
.p{background:#cde}
.s{height:5px;background:#8c8})HTML",
      {{"body",0,20,400,185},{"p1",0,20,400,50},{"c1",0,20,400,10},{"s1",0,70,400,5},{"p2",0,95,400,50},{"c2",0,95,400,10},{"s2",0,145,400,5},{"p3",0,170,400,10},{"c3",0,170,400,10},{"s3",0,200,400,5}}},
    {"fixed_and_min_pad",400,700,R"HTML(<div id="p1" class="p" style="height:50px"><div id="c1" class="c"></div></div><div id="s1" class="s"></div><div id="p2" class="p" style="min-height:50px"><div id="c2" class="c"></div></div><div id="s2" class="s"></div><div id="p3" class="p" style="max-height:20px"><div id="c3" class="c"></div></div><div id="s3" class="s"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{margin:20px 0;height:10px;background:#e88}
.p{background:#cde}
.s{height:5px;background:#8c8})HTML",
      {{"body",0,0,400,206},{"p1",0,21,400,50},{"c1",0,21,400,10},{"s1",0,71,400,5},{"p2",0,96,400,50},{"c2",0,96,400,10},{"s2",0,146,400,5},{"p3",0,171,400,10},{"c3",0,171,400,10},{"s3",0,201,400,5}}},
    {"fixed_in_body",400,300,R"HTML(<div id="c1" class="c" style="margin-top:30px"></div><div id="fx" style="position:fixed;top:0;left:0;width:10px;height:10px;background:#00f"></div><div id="ab" style="position:absolute;top:0;left:20px;width:10px;height:10px;background:#0a0"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,30,400,20},{"c1",0,30,400,20},{"fx",0,0,10,10},{"ab",20,0,10,10}}},
    {"fixed_in_body_pad",400,300,R"HTML(<div id="c1" class="c" style="margin-top:30px"></div><div id="fx" style="position:fixed;top:0;left:0;width:10px;height:10px;background:#00f"></div><div id="ab" style="position:absolute;top:0;left:20px;width:10px;height:10px;background:#0a0"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,51},{"c1",0,31,400,20},{"fx",0,0,10,10},{"ab",20,0,10,10}}},
    {"flex_grid_children",400,700,R"HTML(<div id="f" class="p" style="display:flex"><div id="fi" style="margin-top:15px"><div id="fc" class="c"></div></div></div><div id="s1" class="s"></div><div id="p2" class="p"><div id="fl" style="display:flex;margin-top:25px;margin-bottom:30px;height:10px;background:#fc8"></div></div><div id="s2" class="s"></div>)HTML",
      R"HTML(body{margin:0}
.c{margin:20px 0;height:10px;background:#e88}
.p{background:#cde}
.s{height:5px;background:#8c8})HTML",
      {{"body",0,0,400,140},{"f",0,0,400,65},{"fi",0,15,0,50},{"fc",0,35,0,10},{"s1",0,65,400,5},{"p2",0,95,400,10},{"fl",0,95,400,10},{"s2",0,135,400,5}}},
    {"flex_grid_children_pad",400,700,R"HTML(<div id="f" class="p" style="display:flex"><div id="fi" style="margin-top:15px"><div id="fc" class="c"></div></div></div><div id="s1" class="s"></div><div id="p2" class="p"><div id="fl" style="display:flex;margin-top:25px;margin-bottom:30px;height:10px;background:#fc8"></div></div><div id="s2" class="s"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{margin:20px 0;height:10px;background:#e88}
.p{background:#cde}
.s{height:5px;background:#8c8})HTML",
      {{"body",0,0,400,141},{"f",0,1,400,65},{"fi",0,16,0,50},{"fc",0,36,0,10},{"s1",0,66,400,5},{"p2",0,96,400,10},{"fl",0,96,400,10},{"s2",0,136,400,5}}},
    {"html_and_body_overflow",400,300,R"HTML(<div id="c1" class="c" style="margin-top:30px"></div><div id="c2" class="c"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88}
html,body{overflow-x:hidden})HTML",
      {{"body",0,0,400,70},{"c1",0,30,400,20},{"c2",0,50,400,20}}},
    {"html_overflow_only",400,300,R"HTML(<div id="c1" class="c" style="margin-top:30px"></div><div id="c2" class="c"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88}
html{overflow:hidden})HTML",
      {{"body",0,30,400,40},{"c1",0,30,400,20},{"c2",0,50,400,20}}},
    {"html_root",400,700,R"HTML(<div id="c1" class="c"></div>)HTML",
      R"HTML(html{background:#ddd}
body{margin:20px;background:#fff}
.c{margin-top:50px;height:20px;background:#e88})HTML",
      {{"body",20,50,360,20},{"c1",20,50,360,20}}},
    {"last_child_through",400,700,R"HTML(<div id="p1" class="p" style="margin-bottom:10px"><div id="c1" class="c" style="margin-bottom:40px"></div></div><div id="s1" class="s"></div><div id="p2" class="p"><div id="c2" class="c"></div><div id="e2" style="margin:5px 0 30px"></div></div><div id="s2" class="s"></div>)HTML",
      R"HTML(body{margin:0;padding:1px 0}
.p{background:#cde}
.c{height:20px;background:#e88}
.s{height:10px;background:#8c8})HTML",
      {{"body",0,0,400,132},{"p1",0,1,400,20},{"c1",0,1,400,20},{"s1",0,61,400,10},{"p2",0,71,400,20},{"c2",0,71,400,20},{"e2",0,96,400,0},{"s2",0,121,400,10}}},
    {"minheight_start",400,300,R"HTML(<div id="p" style="min-height:60px;background:#ccf"><div id="c1" class="c" style="margin:20px 0"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,20,400,80},{"p",0,20,400,60},{"c1",0,20,400,20},{"s",0,80,400,20}}},
    {"minheight_start_pad",400,300,R"HTML(<div id="p" style="min-height:60px;background:#ccf"><div id="c1" class="c" style="margin:20px 0"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,101},{"p",0,21,400,60},{"c1",0,21,400,20},{"s",0,81,400,20}}},
    {"neg_bfc",400,300,R"HTML(<div id="p" style="overflow:hidden;background:#ccf"><div id="c1" class="c" style="margin-bottom:-30px"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,20},{"p",0,0,400,0},{"c1",0,0,400,20},{"s",0,0,400,20}}},
    {"neg_bfc_pad",400,300,R"HTML(<div id="p" style="overflow:hidden;background:#ccf"><div id="c1" class="c" style="margin-bottom:-30px"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,21},{"p",0,1,400,0},{"c1",0,1,400,20},{"s",0,1,400,20}}},
    {"neg_first_siblings",400,300,R"HTML(<div id="p" style="background:#ccf"><div id="c1" class="c" style="margin-top:-15px"></div><div id="c2" class="c"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,-15,400,60},{"p",0,-15,400,40},{"c1",0,-15,400,20},{"c2",0,5,400,20},{"s",0,25,400,20}}},
    {"neg_first_siblings_pad",400,300,R"HTML(<div id="p" style="background:#ccf"><div id="c1" class="c" style="margin-top:-15px"></div><div id="c2" class="c"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,46},{"p",0,-14,400,40},{"c1",0,-14,400,20},{"c2",0,6,400,20},{"s",0,26,400,20}}},
    {"neg_padded",400,300,R"HTML(<div id="p" style="padding:5px;background:#ccf"><div id="c1" class="c" style="margin-bottom:-30px"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,30},{"p",0,0,400,10},{"c1",5,5,390,20},{"s",0,10,400,20}}},
    {"neg_padded_pad",400,300,R"HTML(<div id="p" style="padding:5px;background:#ccf"><div id="c1" class="c" style="margin-bottom:-30px"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,31},{"p",0,1,400,10},{"c1",5,6,390,20},{"s",0,11,400,20}}},
    {"neg_start_padded_bfc",400,300,R"HTML(<div id="p" style="overflow:hidden;background:#ccf"><div id="c1" class="c" style="margin-top:-30px"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,20},{"p",0,0,400,0},{"c1",0,-30,400,20},{"s",0,0,400,20}}},
    {"neg_start_padded_bfc_pad",400,300,R"HTML(<div id="p" style="overflow:hidden;background:#ccf"><div id="c1" class="c" style="margin-top:-30px"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,21},{"p",0,1,400,0},{"c1",0,-29,400,20},{"s",0,1,400,20}}},
    {"negative_mixed",400,700,R"HTML(<div id="p1" class="p"><div id="c1" class="c" style="margin:-10px 0 -20px"></div></div><div id="s1" class="s" style="margin-top:30px"></div><div id="p2" class="p" style="margin-top:20px"><div id="c2" class="c" style="margin-top:-8px;margin-bottom:12px"></div></div><div id="s2" class="s" style="margin-top:-15px"></div><div id="p3" class="p"><div id="c3" class="c" style="margin:-12px 0 -12px"></div></div><div id="s3" class="s" style="margin-top:-30px"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88}
.p{background:#cde}
.s{height:10px;background:#8c8})HTML",
      {{"body",0,-10,400,67},{"p1",0,-10,400,20},{"c1",0,-10,400,20},{"s1",0,20,400,10},{"p2",0,42,400,20},{"c2",0,42,400,20},{"s2",0,59,400,10},{"p3",0,57,400,20},{"c3",0,57,400,20},{"s3",0,47,400,10}}},
    {"negative_mixed_pad",400,700,R"HTML(<div id="p1" class="p"><div id="c1" class="c" style="margin:-10px 0 -20px"></div></div><div id="s1" class="s" style="margin-top:30px"></div><div id="p2" class="p" style="margin-top:20px"><div id="c2" class="c" style="margin-top:-8px;margin-bottom:12px"></div></div><div id="s2" class="s" style="margin-top:-15px"></div><div id="p3" class="p"><div id="c3" class="c" style="margin:-12px 0 -12px"></div></div><div id="s3" class="s" style="margin-top:-30px"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88}
.p{background:#cde}
.s{height:10px;background:#8c8})HTML",
      {{"body",0,0,400,58},{"p1",0,-9,400,20},{"c1",0,-9,400,20},{"s1",0,21,400,10},{"p2",0,43,400,20},{"c2",0,43,400,20},{"s2",0,60,400,10},{"p3",0,58,400,20},{"c3",0,58,400,20},{"s3",0,48,400,10}}},
    {"negative_siblings",400,700,R"HTML(<div id="a" class="c" style="margin-bottom:30px"></div><div id="b" class="c" style="margin-top:-10px;margin-bottom:-15px"></div><div id="c" class="c" style="margin-top:-20px"></div><div id="d" class="c" style="margin-top:12px;margin-bottom:-12px"></div><div id="e" class="c" style="margin-top:-12px"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,100},{"a",0,0,400,20},{"b",0,40,400,20},{"c",0,40,400,20},{"d",0,72,400,20},{"e",0,80,400,20}}},
    {"negative_siblings_pad",400,700,R"HTML(<div id="a" class="c" style="margin-bottom:30px"></div><div id="b" class="c" style="margin-top:-10px;margin-bottom:-15px"></div><div id="c" class="c" style="margin-top:-20px"></div><div id="d" class="c" style="margin-top:12px;margin-bottom:-12px"></div><div id="e" class="c" style="margin-top:-12px"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,101},{"a",0,1,400,20},{"b",0,41,400,20},{"c",0,41,400,20},{"d",0,73,400,20},{"e",0,81,400,20}}},
    {"nested_chain",400,700,R"HTML(<div id="a"><div id="b"><div id="c"></div></div></div><div id="s1" class="s"></div>)HTML",
      R"HTML(body{margin:0}
#a,#b{background:#cde}
#c{margin:40px 0 15px;height:20px;background:#e88}
#a{margin-top:10px;margin-bottom:5px}
#b{margin-top:25px}
.s{height:10px;background:#8c8;margin-top:3px})HTML",
      {{"body",0,40,400,45},{"a",0,40,400,20},{"b",0,40,400,20},{"c",0,40,400,20},{"s1",0,75,400,10}}},
    {"nested_chain_pad",400,700,R"HTML(<div id="a"><div id="b"><div id="c"></div></div></div><div id="s1" class="s"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
#a,#b{background:#cde}
#c{margin:40px 0 15px;height:20px;background:#e88}
#a{margin-top:10px;margin-bottom:5px}
#b{margin-top:25px}
.s{height:10px;background:#8c8;margin-top:3px})HTML",
      {{"body",0,0,400,86},{"a",0,41,400,20},{"b",0,41,400,20},{"c",0,41,400,20},{"s1",0,76,400,10}}},
    {"no_collapse_rows",400,900,R"HTML(<div id="r_pad" style="position:relative;margin-bottom:6px"><div id="p_pad" class="p" style="padding-top:1px;padding-bottom:1px"><div id="c_pad" class="c"></div></div></div><div id="r_bord" style="position:relative;margin-bottom:6px"><div id="p_bord" class="p" style="border-top:1px solid #333;border-bottom:1px solid #333"><div id="c_bord" class="c"></div></div></div><div id="r_ovh" style="position:relative;margin-bottom:6px"><div id="p_ovh" class="p" style="overflow:hidden"><div id="c_ovh" class="c"></div></div></div><div id="r_flex" style="position:relative;margin-bottom:6px"><div id="p_flex" class="p" style="display:flex;flex-direction:column"><div id="c_flex" class="c"></div></div></div><div id="r_grid" style="position:relative;margin-bottom:6px"><div id="p_grid" class="p" style="display:grid"><div id="c_grid" class="c"></div></div></div><div id="r_fixed" style="position:relative;margin-bottom:6px"><div id="p_fixed" class="p" style="height:60px"><div id="c_fixed" class="c"></div></div></div>)HTML",
      R"HTML(body{margin:0}
.c{margin:20px 0;height:10px;background:#e88}
.p{background:#cde;margin:0})HTML",
      {{"body",0,0,400,358},{"r_pad",0,0,400,52},{"p_pad",0,0,400,52},{"c_pad",0,21,400,10},{"r_bord",0,58,400,52},{"p_bord",0,58,400,52},{"c_bord",0,79,400,10},{"r_ovh",0,116,400,50},{"p_ovh",0,116,400,50},{"c_ovh",0,136,400,10},{"r_flex",0,172,400,50},{"p_flex",0,172,400,50},{"c_flex",0,192,400,10},{"r_grid",0,228,400,50},{"p_grid",0,228,400,50},{"c_grid",0,248,400,10},{"r_fixed",0,298,400,60},{"p_fixed",0,298,400,60},{"c_fixed",0,298,400,10}}},
    {"no_collapse_rows_pad",400,900,R"HTML(<div id="r_pad" style="position:relative;margin-bottom:6px"><div id="p_pad" class="p" style="padding-top:1px;padding-bottom:1px"><div id="c_pad" class="c"></div></div></div><div id="r_bord" style="position:relative;margin-bottom:6px"><div id="p_bord" class="p" style="border-top:1px solid #333;border-bottom:1px solid #333"><div id="c_bord" class="c"></div></div></div><div id="r_ovh" style="position:relative;margin-bottom:6px"><div id="p_ovh" class="p" style="overflow:hidden"><div id="c_ovh" class="c"></div></div></div><div id="r_flex" style="position:relative;margin-bottom:6px"><div id="p_flex" class="p" style="display:flex;flex-direction:column"><div id="c_flex" class="c"></div></div></div><div id="r_grid" style="position:relative;margin-bottom:6px"><div id="p_grid" class="p" style="display:grid"><div id="c_grid" class="c"></div></div></div><div id="r_fixed" style="position:relative;margin-bottom:6px"><div id="p_fixed" class="p" style="height:60px"><div id="c_fixed" class="c"></div></div></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{margin:20px 0;height:10px;background:#e88}
.p{background:#cde;margin:0})HTML",
      {{"body",0,0,400,359},{"r_pad",0,1,400,52},{"p_pad",0,1,400,52},{"c_pad",0,22,400,10},{"r_bord",0,59,400,52},{"p_bord",0,59,400,52},{"c_bord",0,80,400,10},{"r_ovh",0,117,400,50},{"p_ovh",0,117,400,50},{"c_ovh",0,137,400,10},{"r_flex",0,173,400,50},{"p_flex",0,173,400,50},{"c_flex",0,193,400,10},{"r_grid",0,229,400,50},{"p_grid",0,229,400,50},{"c_grid",0,249,400,10},{"r_fixed",0,299,400,60},{"p_fixed",0,299,400,60},{"c_fixed",0,299,400,10}}},
    {"relative_first",400,300,R"HTML(<div id="p" style="background:#ccf"><div id="c1" class="c" style="position:relative;margin-top:20px"></div><div id="c2" class="c"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,20,400,60},{"p",0,20,400,40},{"c1",0,20,400,20},{"c2",0,40,400,20},{"s",0,60,400,20}}},
    {"relative_first_pad",400,300,R"HTML(<div id="p" style="background:#ccf"><div id="c1" class="c" style="position:relative;margin-top:20px"></div><div id="c2" class="c"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,81},{"p",0,21,400,40},{"c1",0,21,400,20},{"c2",0,41,400,20},{"s",0,61,400,20}}},
    {"root_bottom",400,700,R"HTML(<div id="c1" class="c"></div>)HTML",
      R"HTML(html{background:#ddd}
body{margin:10px 0 10px;background:#fff}
.c{margin:50px 0;height:20px;background:#e88})HTML",
      {{"body",0,50,400,20},{"c1",0,50,400,20}}},
    {"scroll_first",400,300,R"HTML(<div id="p" style="overflow:auto;height:60px;background:#ccf"><div id="c1" class="c" style="margin-top:20px"></div></div><div id="s" class="c" style="margin-top:5px"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,85},{"p",0,0,400,60},{"c1",0,20,400,20},{"s",0,65,400,20}}},
    {"scroll_first_pad",400,300,R"HTML(<div id="p" style="overflow:auto;height:60px;background:#ccf"><div id="c1" class="c" style="margin-top:20px"></div></div><div id="s" class="c" style="margin-top:5px"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,86},{"p",0,1,400,60},{"c1",0,21,400,20},{"s",0,66,400,20}}},
    {"tall_root",400,300,R"HTML(<div id="c1" class="c" style="margin-top:50px;margin-bottom:40px;height:400px"></div>)HTML",
      R"HTML(body{margin:0}
.c{height:20px;background:#e88}
body{margin:10px})HTML",
      {{"body",10,50,380,400},{"c1",10,50,380,400}}},
    {"through_mixed_sign",400,300,R"HTML(<div id="a" class="c" style="margin-bottom:5px"></div><div id="p"><div id="e" style="margin:30px 0 -10px"></div></div><div id="b" class="c" style="margin-top:-4px"></div>)HTML",
      R"HTML(html,body{line-height:20px}

body{margin:0;padding:1px 0}
.c{height:20px;background:#e88})HTML",
      {{"body",0,0,400,62},{"a",0,1,400,20},{"p",0,41,400,0},{"e",0,41,400,0},{"b",0,41,400,20}}},
    {"through_parent",400,700,R"HTML(<div id="p1" class="p"><div id="c1" class="c"></div></div><div id="s1" class="s"></div>)HTML",
      R"HTML(body{margin:0}
.p{background:#cde}
.c{margin-top:30px;margin-bottom:25px;height:20px;background:#e88}
.s{height:10px;background:#8c8})HTML",
      {{"body",0,30,400,55},{"p1",0,30,400,20},{"c1",0,30,400,20},{"s1",0,75,400,10}}},
    {"through_parent_pad",400,700,R"HTML(<div id="p1" class="p"><div id="c1" class="c"></div></div><div id="s1" class="s"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.p{background:#cde}
.c{margin-top:30px;margin-bottom:25px;height:20px;background:#e88}
.s{height:10px;background:#8c8})HTML",
      {{"body",0,0,400,86},{"p1",0,31,400,20},{"c1",0,31,400,20},{"s1",0,76,400,10}}},
    };
    return table;
}

int main() {
    for (const auto& c : cases()) {
        Page page(c.html, c.css, c.vw, c.vh);
        check(page.status == AETHER_OK, std::string(c.name) + ": layout status");
        for (const auto& r : c.rects) {
            aether_rectf b{};
            if (!page.box(r.id, b)) { check(false, std::string(c.name) + " #" + r.id + ": no box"); continue; }
            const bool ok = near(b.x, r.x) && near(b.y, r.y) && near(b.width, r.w) && near(b.height, r.h);
            if (!ok) std::fprintf(stderr, "  %s #%s engine=(%g,%g,%g,%g) chrome=(%g,%g,%g,%g)\n", c.name, r.id,
                                  b.x, b.y, b.width, b.height, r.x, r.y, r.w, r.h);
            check(ok, std::string(c.name) + " #" + r.id);
        }
    }
    // Robustness: a huge margin on a first child collapses through the parent (the new lead/trail arithmetic); the layout must
    // behave as before the change, i.e. either succeed with finite geometry or fail atomically, never crash or half-succeed.
    for (const char* margin : {"margin-top:3e38px", "margin-bottom:3e38px", "margin-top:-3e38px"}) {
        const std::string html = std::string("<div id='p'><div id='c' style='height:10px;") + margin + "'></div></div>";
        Page page(html, "body{margin:0;padding-top:1px}", 400, 300);
        aether_rectf b{};
        if (page.status == AETHER_OK) {
            const bool found = page.box("c", b);
            check(found && std::isfinite(b.y) && std::isfinite(b.height), std::string("huge margin ") + margin + ": finite geometry");
        } else check(page.result == nullptr, std::string("huge margin ") + margin + ": failure is atomic");
    }
    // Document extent (G5b): the viewport scrolls the root's margin box, i.e. the collapsed top and bottom margin and the
    // body padding are part of the scrollable height (Chrome scrollHeight 490 for margin 50/40 around a 400px block).
    struct ScrollCase { const char* name; const char* html; const char* css; int vw, vh; float overflow_y; };
    for (const ScrollCase& c : {
            ScrollCase{"collapsed margins in scroll height", "<div id='c' style='margin-top:50px;margin-bottom:40px;height:400px'></div>", "body{margin:10px}", 400, 300, 190.f},
            ScrollCase{"body padding in scroll height", "<div id='c' style='height:100px'></div>", "body{margin:0;padding:20px}", 400, 100, 40.f},
            ScrollCase{"fits: no overflow", "<div id='c' style='height:50px'></div>", "body{margin:10px}", 400, 300, 0.f}}) {
        Page page(c.html, c.css, c.vw, c.vh);
        auto root = page.result ? aether_layout_result_get_root(page.result) : nullptr;
        const float got = root ? aether_layout_box_get_scrollable_overflow_y(root) : -1.f;
        if (!near(got, c.overflow_y)) std::fprintf(stderr, "  %s: scrollable_overflow_y=%g expected %g\n", c.name, got, c.overflow_y);
        check(near(got, c.overflow_y), std::string("root scroll height: ") + c.name);
    }
    std::printf("margin-collapse-parity checks=%u failures=%u\n", checks, failures);
    return failures ? 1 : 0;
}
