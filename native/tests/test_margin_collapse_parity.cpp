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
        auto node = aether_doc_get_element_by_id(doc, id);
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
    {"abs_float_first_pad",400,700,R"HTML(<div id="p1" class="p"><div id="ab" style="position:absolute;margin-top:50px;width:10px;height:10px;background:#000"></div><div id="c1" class="c"></div></div><div id="p2" class="p" style="margin-top:5px"><div id="ab2" style="position:relative;top:3px;margin-top:10px;height:10px;background:#8c8"></div></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.p{background:#cde}
.c{margin:20px 0;height:10px;background:#e88})HTML",
      {{"p1",0,21,400,10},{"ab",0,71,10,10},{"c1",0,21,400,10},{"p2",0,51,400,10},{"ab2",0,54,400,10}}},
    {"anchors_after_first",400,300,R"HTML(<div id="p" style="position:relative"><div id="c1" class="c" style="margin-top:30px"></div><div id="c2" class="c" style="margin-top:10px"></div><div id="ab" style="position:absolute;width:10px;height:10px;background:#00f"></div><div id="c3" class="c"></div><div id="ab2" style="position:absolute;width:10px;height:10px;background:#0a0"></div></div>)HTML",
      R"HTML(html,body{line-height:20px}

body{margin:0;padding:1px 0}
.c{height:20px;background:#e88})HTML",
      {{"p",0,31,400,70},{"c1",0,31,400,20},{"c2",0,61,400,20},{"ab",0,81,10,10},{"c3",0,81,400,20},{"ab2",0,101,10,10}}},
    {"empty_bfc_pad",400,300,R"HTML(<div id="a" class="c" style="margin-bottom:10px"></div><div id="e" style="overflow:hidden;margin:30px 0;background:#00f"></div><div id="b" class="c" style="margin-top:5px"></div><div id="f" style="display:flex;margin:30px 0"></div><div id="d" class="c" style="margin-top:5px"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"a",0,1,400,20},{"e",0,51,400,0},{"b",0,81,400,20},{"f",0,131,400,0},{"d",0,161,400,20}}},
    {"empty_collapse_pad",400,700,R"HTML(<div id="a" class="a" style="margin-bottom:15px"></div><div id="e1" class="e1"></div><div id="b" class="b" style="margin-top:20px"></div><div id="e2" class="e2"></div><div id="b2" class="b"></div><div id="e3" style="margin:40px 0"></div><div id="e4" style="margin:25px 0"></div><div id="b3" class="b" style="margin-top:5px"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.a{height:20px;background:#e88;margin:0}
.e1{margin:10px 0 30px}
.e2{margin:-5px 0 12px}
.b{height:20px;background:#8c8})HTML",
      {{"a",0,1,400,20},{"e1",0,36,400,0},{"b",0,51,400,20},{"e2",0,66,400,0},{"b2",0,78,400,20},{"e3",0,138,400,0},{"e4",0,138,400,0},{"b3",0,138,400,20}}},
    {"empty_grid_table",400,300,R"HTML(<div id="a" class="c" style="margin-bottom:10px"></div><div id="g" style="display:grid;margin:30px 0"></div><div id="b" class="c" style="margin-top:5px"></div>)HTML",
      R"HTML(html,body{line-height:20px}

body{margin:0;padding:1px 0}
.c{height:20px;background:#e88})HTML",
      {{"a",0,1,400,20},{"g",0,51,400,0},{"b",0,81,400,20}}},
    {"empty_in_parent_pad",400,700,R"HTML(<div id="p1" class="p"><div id="e1" style="margin:30px 0 10px"></div></div><div id="b1" class="b" style="margin-top:15px"></div><div id="p2" class="p"><div id="e2" style="margin:20px 0"></div><div id="x2" class="b"></div></div><div id="b2" class="b"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.p{background:#cde}
.b{height:20px;background:#8c8})HTML",
      {{"p1",0,31,400,0},{"e1",0,31,400,0},{"b1",0,31,400,20},{"p2",0,71,400,20},{"e2",0,71,400,0},{"x2",0,71,400,20},{"b2",0,91,400,20}}},
    {"empty_then_block_then_empty",400,300,R"HTML(<div id="p" style="background:#ccf"><div id="e1" style="margin:30px 0 10px"></div><div id="c1" class="c" style="margin-top:20px;margin-bottom:12px"></div><div id="e2" style="margin:8px 0"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(html,body{line-height:20px}

body{margin:0;padding:1px 0}
.c{height:20px;background:#e88})HTML",
      {{"p",0,31,400,20},{"e1",0,31,400,0},{"c1",0,31,400,20},{"e2",0,63,400,0},{"s",0,63,400,20}}},
    {"empty_then_text",400,300,R"HTML(<div id="p" style="background:#ccf;margin-top:5px"><div id="e" style="margin:30px 0 10px"></div>text</div><div id="s" class="c"></div>)HTML",
      R"HTML(html,body{line-height:20px}

body{margin:0;padding:1px 0}
.c{height:20px;background:#e88})HTML",
      {{"p",0,31,400,20},{"e",0,31,400,0},{"s",0,51,400,20}}},
    {"empty_with_abs_child_pad",400,700,R"HTML(<div id="a" class="b" style="margin-bottom:6px"></div><div id="r" style="position:relative;margin-bottom:6px"><div id="ab" style="position:absolute;left:0;top:-12px;width:10px;height:10px;background:#000"></div></div><div id="b" class="b"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.b{height:20px;background:#8c8})HTML",
      {{"a",0,1,400,20},{"r",0,27,400,0},{"ab",0,15,10,10},{"b",0,27,400,20}}},
    {"first_with_siblings",400,700,R"HTML(<div id="p1" class="p"><div id="c1" class="c" style="margin-top:30px"></div><div id="c2" class="c" style="margin-top:10px"></div><div id="c3" class="c" style="margin-bottom:25px"></div></div><div id="s1" class="s"></div>)HTML",
      R"HTML(body{margin:0;padding:1px 0}
.p{background:#cde}
.c{height:20px;background:#e88}
.s{height:10px;background:#8c8})HTML",
      {{"p1",0,31,400,70},{"c1",0,31,400,20},{"c2",0,61,400,20},{"c3",0,81,400,20},{"s1",0,126,400,10}}},
    {"fixed_and_min_pad",400,700,R"HTML(<div id="p1" class="p" style="height:50px"><div id="c1" class="c"></div></div><div id="s1" class="s"></div><div id="p2" class="p" style="min-height:50px"><div id="c2" class="c"></div></div><div id="s2" class="s"></div><div id="p3" class="p" style="max-height:20px"><div id="c3" class="c"></div></div><div id="s3" class="s"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{margin:20px 0;height:10px;background:#e88}
.p{background:#cde}
.s{height:5px;background:#8c8})HTML",
      {{"p1",0,21,400,50},{"c1",0,21,400,10},{"s1",0,71,400,5},{"p2",0,96,400,50},{"c2",0,96,400,10},{"s2",0,146,400,5},{"p3",0,171,400,10},{"c3",0,171,400,10},{"s3",0,201,400,5}}},
    {"fixed_in_body_pad",400,300,R"HTML(<div id="c1" class="c" style="margin-top:30px"></div><div id="fx" style="position:fixed;top:0;left:0;width:10px;height:10px;background:#00f"></div><div id="ab" style="position:absolute;top:0;left:20px;width:10px;height:10px;background:#0a0"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"c1",0,31,400,20},{"fx",0,0,10,10},{"ab",20,0,10,10}}},
    {"flex_grid_children_pad",400,700,R"HTML(<div id="f" class="p" style="display:flex"><div id="fi" style="margin-top:15px"><div id="fc" class="c"></div></div></div><div id="s1" class="s"></div><div id="p2" class="p"><div id="fl" style="display:flex;margin-top:25px;margin-bottom:30px;height:10px;background:#fc8"></div></div><div id="s2" class="s"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{margin:20px 0;height:10px;background:#e88}
.p{background:#cde}
.s{height:5px;background:#8c8})HTML",
      {{"f",0,1,400,65},{"fi",0,16,0,50},{"fc",0,36,0,10},{"s1",0,66,400,5},{"p2",0,96,400,10},{"fl",0,96,400,10},{"s2",0,136,400,5}}},
    {"inline_block_pad",400,300,R"HTML(<div id="ib" style="display:inline-block;background:#cfc"><div id="c1" class="c" style="margin-top:20px;width:50px"></div></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"ib",0,1,50,40},{"c1",0,21,50,20}}},
    {"last_child_through",400,700,R"HTML(<div id="p1" class="p" style="margin-bottom:10px"><div id="c1" class="c" style="margin-bottom:40px"></div></div><div id="s1" class="s"></div><div id="p2" class="p"><div id="c2" class="c"></div><div id="e2" style="margin:5px 0 30px"></div></div><div id="s2" class="s"></div>)HTML",
      R"HTML(body{margin:0;padding:1px 0}
.p{background:#cde}
.c{height:20px;background:#e88}
.s{height:10px;background:#8c8})HTML",
      {{"p1",0,1,400,20},{"c1",0,1,400,20},{"s1",0,61,400,10},{"p2",0,71,400,20},{"c2",0,71,400,20},{"e2",0,96,400,0},{"s2",0,121,400,10}}},
    {"minheight_start_pad",400,300,R"HTML(<div id="p" style="min-height:60px;background:#ccf"><div id="c1" class="c" style="margin:20px 0"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"p",0,21,400,60},{"c1",0,21,400,20},{"s",0,81,400,20}}},
    {"neg_bfc_pad",400,300,R"HTML(<div id="p" style="overflow:hidden;background:#ccf"><div id="c1" class="c" style="margin-bottom:-30px"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"p",0,1,400,0},{"c1",0,1,400,20},{"s",0,1,400,20}}},
    {"neg_first_siblings_pad",400,300,R"HTML(<div id="p" style="background:#ccf"><div id="c1" class="c" style="margin-top:-15px"></div><div id="c2" class="c"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"p",0,-14,400,40},{"c1",0,-14,400,20},{"c2",0,6,400,20},{"s",0,26,400,20}}},
    {"neg_padded_pad",400,300,R"HTML(<div id="p" style="padding:5px;background:#ccf"><div id="c1" class="c" style="margin-bottom:-30px"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"p",0,1,400,10},{"c1",5,6,390,20},{"s",0,11,400,20}}},
    {"neg_start_padded_bfc_pad",400,300,R"HTML(<div id="p" style="overflow:hidden;background:#ccf"><div id="c1" class="c" style="margin-top:-30px"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"p",0,1,400,0},{"c1",0,-29,400,20},{"s",0,1,400,20}}},
    {"negative_mixed_pad",400,700,R"HTML(<div id="p1" class="p"><div id="c1" class="c" style="margin:-10px 0 -20px"></div></div><div id="s1" class="s" style="margin-top:30px"></div><div id="p2" class="p" style="margin-top:20px"><div id="c2" class="c" style="margin-top:-8px;margin-bottom:12px"></div></div><div id="s2" class="s" style="margin-top:-15px"></div><div id="p3" class="p"><div id="c3" class="c" style="margin:-12px 0 -12px"></div></div><div id="s3" class="s" style="margin-top:-30px"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88}
.p{background:#cde}
.s{height:10px;background:#8c8})HTML",
      {{"p1",0,-9,400,20},{"c1",0,-9,400,20},{"s1",0,21,400,10},{"p2",0,43,400,20},{"c2",0,43,400,20},{"s2",0,60,400,10},{"p3",0,58,400,20},{"c3",0,58,400,20},{"s3",0,48,400,10}}},
    {"negative_siblings_pad",400,700,R"HTML(<div id="a" class="c" style="margin-bottom:30px"></div><div id="b" class="c" style="margin-top:-10px;margin-bottom:-15px"></div><div id="c" class="c" style="margin-top:-20px"></div><div id="d" class="c" style="margin-top:12px;margin-bottom:-12px"></div><div id="e" class="c" style="margin-top:-12px"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"a",0,1,400,20},{"b",0,41,400,20},{"c",0,41,400,20},{"d",0,73,400,20},{"e",0,81,400,20}}},
    {"nested_chain_pad",400,700,R"HTML(<div id="a"><div id="b"><div id="c"></div></div></div><div id="s1" class="s"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
#a,#b{background:#cde}
#c{margin:40px 0 15px;height:20px;background:#e88}
#a{margin-top:10px;margin-bottom:5px}
#b{margin-top:25px}
.s{height:10px;background:#8c8;margin-top:3px})HTML",
      {{"a",0,41,400,20},{"b",0,41,400,20},{"c",0,41,400,20},{"s1",0,76,400,10}}},
    {"no_collapse_rows_pad",400,900,R"HTML(<div id="r_pad" style="position:relative;margin-bottom:6px"><div id="p_pad" class="p" style="padding-top:1px;padding-bottom:1px"><div id="c_pad" class="c"></div></div></div><div id="r_bord" style="position:relative;margin-bottom:6px"><div id="p_bord" class="p" style="border-top:1px solid #333;border-bottom:1px solid #333"><div id="c_bord" class="c"></div></div></div><div id="r_ovh" style="position:relative;margin-bottom:6px"><div id="p_ovh" class="p" style="overflow:hidden"><div id="c_ovh" class="c"></div></div></div><div id="r_flex" style="position:relative;margin-bottom:6px"><div id="p_flex" class="p" style="display:flex;flex-direction:column"><div id="c_flex" class="c"></div></div></div><div id="r_grid" style="position:relative;margin-bottom:6px"><div id="p_grid" class="p" style="display:grid"><div id="c_grid" class="c"></div></div></div><div id="r_fixed" style="position:relative;margin-bottom:6px"><div id="p_fixed" class="p" style="height:60px"><div id="c_fixed" class="c"></div></div></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{margin:20px 0;height:10px;background:#e88}
.p{background:#cde;margin:0})HTML",
      {{"r_pad",0,1,400,52},{"p_pad",0,1,400,52},{"c_pad",0,22,400,10},{"r_bord",0,59,400,52},{"p_bord",0,59,400,52},{"c_bord",0,80,400,10},{"r_ovh",0,117,400,50},{"p_ovh",0,117,400,50},{"c_ovh",0,137,400,10},{"r_flex",0,173,400,50},{"p_flex",0,173,400,50},{"c_flex",0,193,400,10},{"r_grid",0,229,400,50},{"p_grid",0,229,400,50},{"c_grid",0,249,400,10},{"r_fixed",0,299,400,60},{"p_fixed",0,299,400,60},{"c_fixed",0,299,400,10}}},
    {"relative_first_pad",400,300,R"HTML(<div id="p" style="background:#ccf"><div id="c1" class="c" style="position:relative;margin-top:20px"></div><div id="c2" class="c"></div></div><div id="s" class="c"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"p",0,21,400,40},{"c1",0,21,400,20},{"c2",0,41,400,20},{"s",0,61,400,20}}},
    {"scroll_first_pad",400,300,R"HTML(<div id="p" style="overflow:auto;height:60px;background:#ccf"><div id="c1" class="c" style="margin-top:20px"></div></div><div id="s" class="c" style="margin-top:5px"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.c{height:20px;background:#e88})HTML",
      {{"p",0,1,400,60},{"c1",0,21,400,20},{"s",0,66,400,20}}},
    {"through_mixed_sign",400,300,R"HTML(<div id="a" class="c" style="margin-bottom:5px"></div><div id="p"><div id="e" style="margin:30px 0 -10px"></div></div><div id="b" class="c" style="margin-top:-4px"></div>)HTML",
      R"HTML(html,body{line-height:20px}

body{margin:0;padding:1px 0}
.c{height:20px;background:#e88})HTML",
      {{"a",0,1,400,20},{"p",0,41,400,0},{"e",0,41,400,0},{"b",0,41,400,20}}},
    {"through_parent_pad",400,700,R"HTML(<div id="p1" class="p"><div id="c1" class="c"></div></div><div id="s1" class="s"></div>)HTML",
      R"HTML(body{margin:0;padding-top:1px}
.p{background:#cde}
.c{margin-top:30px;margin-bottom:25px;height:20px;background:#e88}
.s{height:10px;background:#8c8})HTML",
      {{"p1",0,31,400,20},{"c1",0,31,400,20},{"s1",0,76,400,10}}},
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
    std::printf("margin-collapse-parity checks=%u failures=%u\n", checks, failures);
    return failures ? 1 : 0;
}
