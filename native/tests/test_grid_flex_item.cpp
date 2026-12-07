// GRID-FLEX-01: a flex container that is a grid item in a row that needs content measurement (auto, fr, minmax(auto),
// min/max-content) used to fail the whole layout call with status -2 ("Invalid used gap": 0 * NaN with the indefinite
// content height of the speculative grid measurement; the same NaN reference also threw in the flex main-size resolver
// for px-only calc()/min()). Every expected number below was measured in Chrome 159 (headless, DPR 1) from the same
// HTML (b, c, d are 10x10 boxes unless the css says otherwise), except the rows marked "derived" (synthetic text,
// 10 px per character, 20 px lines). Boxes are border boxes (x, y, width, height). Every case also asserts that the layout
// call returns AETHER_OK. Not covered here (pre-existing, unrelated to the -2, different in Chrome): a flex container as
// a float or table-cell child with a px-calc height (shrink-to-fit float width, missing table-cell box), see the report.
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {
int failures = 0, checks = 0;
std::string active = "setup";
void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s: %s\n", active.c_str(), what.c_str()); }
}
void require(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL infrastructure %s: %s\n", active.c_str(), what); std::exit(2); }
}
aether_text_metrics_t measure(const char* text, const aether_computed_style_t*, float, void*) {
    return {10.f * static_cast<float>(std::strlen(text)), 20.f, 15.f};
}
const char* reset = "*{margin:0;padding:0;border:0;box-sizing:border-box;}html,body,div,span{display:block;}body{width:400px;}";

struct Page {
    aether_doc_t doc = nullptr; aether_style_runtime_t runtime = nullptr; aether_style_map_t map = nullptr;
    aether_layout_engine_t engine = nullptr; aether_layout_result_t layout = nullptr;
    int layout_status = 0;
    Page(const std::string& html, const std::string& css, float viewport_width = 640, float viewport_height = 480) {
        require(aether_doc_create(&doc) == AETHER_OK, "doc");
        require(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK, "parse");
        aether_style_runtime_options_t options{};
        aether_style_environment_t env{viewport_width, viewport_height, 1, 16, 0, 0, 0};
        require(aether_style_runtime_create(&options, &env, nullptr, nullptr, &runtime) == AETHER_OK, "runtime");
        const std::string sheet = std::string(reset) + css;
        int64_t id = 0;
        require(aether_style_runtime_add_stylesheet(runtime, sheet.c_str(), 0, "grid-flex.css", &id, nullptr) == AETHER_OK, "sheet");
        aether_style_update_t* updates = nullptr;
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        require(count >= 0, "resolve subtree");
        aether_style_updates_free(updates, count);
        require(aether_style_runtime_create_resolved_style_map(runtime, doc, &map) == AETHER_OK, "style map");
        require(aether_layout_create(measure, nullptr, &engine) == AETHER_OK, "engine");
        layout_status = aether_layout_layout(engine, doc, map, viewport_width, viewport_height, nullptr, nullptr, &layout);
    }
    ~Page() {
        if (layout) aether_layout_result_destroy(layout);
        aether_layout_destroy(engine); aether_style_map_destroy(map);
        aether_style_runtime_destroy(runtime); aether_doc_destroy(doc);
    }
    aether_rectf rect(const char* id) const {
        auto* node = aether_doc_get_element_by_id(doc, id);
        auto* box = node && layout ? aether_layout_result_find_primary_box(layout, node) : nullptr;
        if (!box) return {NAN, NAN, NAN, NAN};
        return aether_layout_box_get_border_box(box);
    }
};
bool near(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }
void expect(const Page& page, const char* id, float x, float y, float w, float h, float tolerance = 0.02f) {
    const auto r = page.rect(id);
    const bool ok = near(r.x, x, tolerance) && near(r.y, y, tolerance) && near(r.width, w, tolerance) && near(r.height, h, tolerance);
    if (!ok) std::fprintf(stderr, "  %s %s actual %g,%g %gx%g expected %g,%g %gx%g\n", active.c_str(), id, r.x, r.y, r.width, r.height, x, y, w, h);
    check(ok, id);
}

struct Box { const char* id; float x, y, w, h; };
struct Case { const char* name; const char* css; const char* html; std::vector<Box> boxes; };

// Chrome-measured table (generated from the Chrome JSON of the proposal and validation scratch runs).
const Case cases[] = {
    {"repro", "#p{display:grid}#a{display:flex}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}}},
    {"grid_flex_row", "#p{display:grid}#a{display:flex}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}}},
    {"grid_flex_col", "#p{display:grid}#a{display:flex;flex-direction:column}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}}},
    {"grid_flex_wrap", "#p{display:grid}#a{display:flex;flex-wrap:wrap}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}}},
    {"grid_flex_rev", "#p{display:grid}#a{display:flex;flex-direction:row-reverse}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 390, 0, 10, 10}}},
    {"grid_flex_colrev", "#p{display:grid}#a{display:flex;flex-direction:column-reverse}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}}},
    {"grid_inlineflex", "#p{display:grid}#a{display:inline-flex}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}}},
    {"grid_flex_fixedh", "#p{display:grid}#a{display:flex;height:30px}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 30}, {"a", 0, 0, 400, 30}, {"b", 0, 0, 10, 10}}},
    {"grid_flex_gap", "#p{display:grid}#a{display:flex;gap:5px}#b,#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}, {"c", 15, 0, 10, 10}}},
    {"grid_flex_pcth", "#p{display:grid}#a{display:flex}#b{width:10px;height:50%}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 0}, {"a", 0, 0, 400, 0}, {"b", 0, 0, 10, 0}}},
    {"grid_rows_px", "#p{display:grid;grid-template-rows:50px}#a{display:flex}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 50}, {"a", 0, 0, 400, 50}, {"b", 0, 0, 10, 10}}},
    {"grid_rows_fr", "#p{display:grid;grid-template-rows:1fr}#a{display:flex}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}}},
    {"grid_rows_minmax", "#p{display:grid;grid-template-rows:minmax(20px,auto)}#a{display:flex}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 20}, {"a", 0, 0, 400, 20}, {"b", 0, 0, 10, 10}}},
    {"grid_rows_pxh", "#p{display:grid;height:100px;grid-template-rows:50px 1fr}#a{display:flex}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 100}, {"a", 0, 0, 400, 50}, {"b", 0, 0, 10, 10}}},
    {"grid_flex_abs", "#p{display:grid}#a{display:flex;position:relative}#b{position:absolute;width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 0}, {"a", 0, 0, 400, 0}, {"b", 0, 0, 10, 10}}},
    {"grid_flex_empty", "#p{display:grid}#a{display:flex}", "<div id=p><div id=a></div></div>", {{"p", 0, 0, 400, 0}, {"a", 0, 0, 400, 0}}},
    {"grid_flex_nest", "#p{display:grid}#a{display:flex}#b{display:flex}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b><div id=c></div></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}, {"c", 0, 0, 10, 10}}},
    {"grid_flex_nest2", "#p{display:grid}#a{display:flex;flex-direction:column}#b{display:flex}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b><div id=c></div></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 400, 10}, {"c", 0, 0, 10, 10}}},
    {"grid_in_flex_in_grid", "#p{display:grid}#a{display:flex}#b{display:grid}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b><div id=c></div></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}, {"c", 0, 0, 10, 10}}},
    {"flex_grid_flex", "#p{display:flex}#a{display:grid}#b{display:flex}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b><div id=c></div></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 10, 10}, {"b", 0, 0, 10, 10}, {"c", 0, 0, 10, 10}}},
    {"flex_flex_in_grid_col", "#p{display:flex;flex-direction:column}#a{display:grid}#b{display:flex}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b><div id=c></div></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 400, 10}, {"c", 0, 0, 10, 10}}},
    {"grid_grid_flex", "#p{display:grid}#a{display:grid}#b{display:flex}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b><div id=c></div></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 400, 10}, {"c", 0, 0, 10, 10}}},
    {"grid_rowgap", "#p{display:grid;row-gap:7px}#a,#b{display:flex}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=c></div></div><div id=b></div></div>", {{"p", 0, 0, 400, 17}, {"a", 0, 0, 400, 10}, {"b", 0, 17, 400, 0}, {"c", 0, 0, 10, 10}}},
    {"grid_colgap_pct", "#p{display:grid;column-gap:5%}#a{display:flex}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=c></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"c", 0, 0, 10, 10}}},
    {"flex_gap_pct_inGrid", "#p{display:grid}#a{display:flex;gap:10%}#b,#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}, {"c", 50, 0, 10, 10}}},
    {"g_basis_calc_col", "#p{display:grid}#a{display:flex;flex-direction:column}#b{flex-basis:calc(50% + 10px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 0}, {"a", 0, 0, 400, 0}, {"b", 0, 0, 10, 0}}},
    {"g_basis_calc_row", "#p{display:grid}#a{display:flex}#b{flex-basis:calc(50% + 10px);height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 210, 10}}},
    {"g_basis_pct_col", "#p{display:grid}#a{display:flex;flex-direction:column}#b{flex-basis:50%;width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 0}, {"a", 0, 0, 400, 0}, {"b", 0, 0, 10, 0}}},
    {"g_h_calc", "#p{display:grid}#a{display:flex}#b{width:10px;height:calc(50% + 10px)}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 0}, {"a", 0, 0, 400, 0}, {"b", 0, 0, 10, 10}}},
    {"g_minh_pct", "#p{display:grid}#a{display:flex}#b{width:10px;height:10px;min-height:50%}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}}},
    {"g_maxh_pct", "#p{display:grid}#a{display:flex}#b{width:10px;height:10px;max-height:50%}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 5}}},
    {"g_pad_calc", "#p{display:grid}#a{display:flex;padding:calc(10% + 2px)}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 94}, {"a", 0, 0, 400, 94}, {"b", 42, 42, 10, 10}}},
    {"g_pad_pct", "#p{display:grid}#a{display:flex;padding:5%}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 50}, {"a", 0, 0, 400, 50}, {"b", 20, 20, 10, 10}}},
    {"g_mar_pct", "#p{display:grid}#a{display:flex}#b{width:10px;height:10px;margin:5%}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 50}, {"a", 0, 0, 400, 50}, {"b", 20, 20, 10, 10}}},
    {"g_rowgap_calc", "#p{display:grid}#a{display:flex;flex-wrap:wrap;row-gap:calc(10% + 3px)}#b,#c{width:300px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 23}, {"a", 0, 0, 400, 23}, {"b", 0, 0, 300, 10}, {"c", 0, 15.2969, 300, 10}}},
    {"g_rowgap_pct_wrap", "#p{display:grid}#a{display:flex;flex-wrap:wrap;row-gap:10%}#b,#c{width:300px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 20}, {"a", 0, 0, 400, 20}, {"b", 0, 0, 300, 10}, {"c", 0, 12, 300, 10}}},
    {"g_colgap_calc_col", "#p{display:grid}#a{display:flex;flex-direction:column;row-gap:calc(10% + 3px)}#b,#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 23}, {"a", 0, 0, 400, 23}, {"b", 0, 0, 10, 8.85938}, {"c", 0, 14.1562, 10, 8.84375}}},
    {"g_colgap_pct_col", "#p{display:grid}#a{display:flex;flex-direction:column;gap:10%}#b,#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 20}, {"a", 0, 0, 400, 20}, {"b", 0, 0, 10, 9}, {"c", 0, 11, 10, 9}}},
    {"g_flexgrow", "#p{display:grid}#a{display:flex}#b{flex:1;height:10px}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 390, 10}, {"c", 390, 0, 10, 10}}},
    {"g_alignstretch", "#p{display:grid}#a{display:flex}#b{width:10px}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}, {"c", 10, 0, 10, 10}}},
    {"g_col_grow", "#p{display:grid}#a{display:flex;flex-direction:column;height:50px}#b{flex:1;width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 50}, {"a", 0, 0, 400, 50}, {"b", 0, 0, 10, 50}}},
    {"g_span_flex", "#p{display:grid;grid-template-columns:100px 100px}#a{display:flex;grid-column:span 2}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=c></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 200, 10}, {"c", 0, 0, 10, 10}}},
    {"g_minmax_content", "#p{display:grid;grid-template-rows:min-content}#a{display:flex}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=c></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"c", 0, 0, 10, 10}}},
    {"g_maxc_content", "#p{display:grid;grid-template-rows:max-content}#a{display:flex}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=c></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"c", 0, 0, 10, 10}}},
    {"g_autoflow_rows", "#p{display:grid;grid-auto-rows:auto}#a,#b{display:flex}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=c></div></div><div id=b><div id=d style=\"width:10px;height:20px\"></div></div></div>", {{"p", 0, 0, 400, 30}, {"a", 0, 0, 400, 10}, {"b", 0, 10, 400, 20}, {"c", 0, 0, 10, 10}, {"d", 0, 10, 10, 20}}},
    {"g_flex_in_ib", "#p{display:grid}#a{display:inline-block}#b{display:flex}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b><div id=c></div></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 400, 10}, {"c", 0, 0, 10, 10}}},
    {"V_col_pxgap", "#p{display:grid}#a{display:flex;flex-direction:column;gap:10px}#b,#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 30}, {"a", 0, 0, 400, 30}, {"b", 0, 0, 10, 10}, {"c", 0, 20, 10, 10}}},
    {"V_col_rowgap_only", "#p{display:grid}#a{display:flex;flex-direction:column;row-gap:6px;column-gap:4px}#b,#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 26}, {"a", 0, 0, 400, 26}, {"b", 0, 0, 10, 10}, {"c", 0, 16, 10, 10}}},
    {"V_wrap_gaps", "#p{display:grid}#a{display:flex;flex-wrap:wrap;row-gap:6px;column-gap:4px;width:100px}#b,#c,#d{width:60px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div><div id=d></div></div></div>", {{"p", 0, 0, 400, 42}, {"a", 0, 0, 100, 42}, {"b", 0, 0, 60, 10}, {"c", 0, 16, 60, 10}, {"d", 0, 32, 60, 10}}},
    {"V_wrap_gap_em", "#p{display:grid}#a{display:flex;flex-wrap:wrap;gap:1em;width:100px;font-size:10px}#b,#c,#d{width:60px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div><div id=d></div></div></div>", {{"p", 0, 0, 400, 50}, {"a", 0, 0, 100, 50}, {"b", 0, 0, 60, 10}, {"c", 0, 20, 60, 10}, {"d", 0, 40, 60, 10}}},
    {"V_wrap_gap_calcpx", "#p{display:grid}#a{display:flex;flex-wrap:wrap;row-gap:calc(4px + 3px);width:100px}#b,#c{width:60px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 27}, {"a", 0, 0, 100, 27}, {"b", 0, 0, 60, 10}, {"c", 0, 17, 60, 10}}},
    {"V_wrap_gap_calcmix", "#p{display:grid}#a{display:flex;flex-wrap:wrap;row-gap:calc(8px + 10%);width:100px}#b,#c{width:60px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 28}, {"a", 0, 0, 100, 28}, {"b", 0, 0, 60, 10}, {"c", 0, 20.7969, 60, 10}}},
    {"V_wrap_gap_min", "#p{display:grid}#a{display:flex;flex-wrap:wrap;row-gap:min(8px,10%);width:100px}#b,#c{width:60px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 20}, {"a", 0, 0, 100, 20}, {"b", 0, 0, 60, 10}, {"c", 0, 12, 60, 10}}},
    {"V_wrap_gap_max", "#p{display:grid}#a{display:flex;flex-wrap:wrap;row-gap:max(8px,10%);width:100px}#b,#c{width:60px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 28}, {"a", 0, 0, 100, 28}, {"b", 0, 0, 60, 10}, {"c", 0, 18, 60, 10}}},
    {"V_col_gap_calcpx", "#p{display:grid}#a{display:flex;flex-direction:column;gap:calc(2px*3)}#b,#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 26}, {"a", 0, 0, 400, 26}, {"b", 0, 0, 10, 10}, {"c", 0, 16, 10, 10}}},
    {"V_nested_col_gap", "#p{display:grid}#a{display:flex;flex-direction:column;gap:5px}#b{display:flex;flex-direction:column;gap:3px}#c,#d{width:10px;height:10px}#e{width:10px;height:10px}", "<div id=p><div id=a><div id=b><div id=c></div><div id=d></div></div><div id=e></div></div></div>", {{"p", 0, 0, 400, 38}, {"a", 0, 0, 400, 38}, {"b", 0, 0, 400, 23}, {"c", 0, 0, 10, 10}, {"d", 0, 13, 10, 10}, {"e", 0, 28, 10, 10}}},
    {"V_grid_gap_in_flex_in_grid", "#p{display:grid}#a{display:flex;flex-direction:column;gap:5px}#b{display:grid;row-gap:4px}#c,#d{width:10px;height:10px}", "<div id=p><div id=a><div id=b><div id=c></div><div id=d></div></div></div></div>", {{"p", 0, 0, 400, 24}, {"a", 0, 0, 400, 24}, {"b", 0, 0, 400, 24}, {"c", 0, 0, 10, 10}, {"d", 0, 14, 10, 10}}},
    {"V_two_rows_col_gap", "#p{display:grid;row-gap:9px}#a,#b{display:flex;flex-direction:column;gap:5px}#c,#d{width:10px;height:10px}", "<div id=p><div id=a><div id=c></div><div id=d></div></div><div id=b><div id=e style=\"width:10px;height:10px\"></div></div></div>", {{"p", 0, 0, 400, 44}, {"a", 0, 0, 400, 25}, {"b", 0, 34, 400, 10}, {"c", 0, 0, 10, 10}, {"d", 0, 15, 10, 10}, {"e", 0, 34, 10, 10}}},
    {"V_ib_flex_col_gap", "#p{display:grid}#a{display:inline-block}#b{display:flex;flex-direction:column;gap:5px}#c,#d{width:10px;height:10px}", "<div id=p><div id=a><div id=b><div id=c></div><div id=d></div></div></div></div>", {{"p", 0, 0, 400, 25}, {"a", 0, 0, 400, 25}, {"b", 0, 0, 400, 25}, {"c", 0, 0, 10, 10}, {"d", 0, 15, 10, 10}}},
    {"H_pct_h_col_gap", "#p{display:grid}#a{display:flex;flex-direction:column;gap:5px}#b{height:50%;width:10px}#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 4.28125}, {"c", 0, 9.28125, 10, 5.71875}}},
    {"H_flexbasis_pct_row", "#p{display:grid}#a{display:flex}#b{flex-basis:50%;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 200, 10}}},
    {"H_flexbasis_calc_col_gap", "#p{display:grid}#a{display:flex;flex-direction:column;gap:4px}#b,#c{flex-basis:calc(50% + 10px);width:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 4}, {"a", 0, 0, 400, 4}, {"b", 0, 0, 10, 0}, {"c", 0, 4, 10, 0}}},
    {"H_maxh_pct_col", "#p{display:grid}#a{display:flex;flex-direction:column;gap:4px}#b,#c{max-height:50%;width:10px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 24}, {"a", 0, 0, 400, 24}, {"b", 0, 0, 10, 10}, {"c", 0, 14, 10, 10}}},
    {"H_overflow_auto", "#p{display:grid}#a{display:flex;flex-direction:column;overflow:auto;gap:4px}#b,#c{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 24}, {"a", 0, 0, 400, 24}, {"b", 0, 0, 10, 10}, {"c", 0, 14, 10, 10}}},
    {"H_minh_pct_col", "#p{display:grid}#a{display:flex;flex-direction:column;gap:4px}#b,#c{min-height:50%;width:10px;height:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 24}, {"a", 0, 0, 400, 24}, {"b", 0, 0, 10, 12}, {"c", 0, 16, 10, 12}}},
    {"H_height_pct_a", "#p{display:grid}#a{display:flex;height:50%}#b{width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 5}, {"b", 0, 0, 10, 10}}},
    {"H_flex_in_flex_col_gap_in_grid", "#p{display:grid}#a{display:flex;gap:3px}#b{display:flex;flex-direction:column;gap:6px}#c,#d{width:10px;height:10px}", "<div id=p><div id=a><div id=b><div id=c></div><div id=d></div></div></div></div>", {{"p", 0, 0, 400, 26}, {"a", 0, 0, 400, 26}, {"b", 0, 0, 10, 26}, {"c", 0, 0, 10, 10}, {"d", 0, 16, 10, 10}}},
    {"H_grid_item_in_grid_flex", "#p{display:grid;grid-template-columns:1fr 1fr;gap:5px}#a,#b{display:flex;flex-direction:column;gap:4px}#c,#d{width:10px;height:10px}", "<div id=p><div id=a><div id=c></div><div id=d></div></div><div id=b><div id=e style=\"width:10px;height:30px\"></div></div></div>", {{"p", 0, 0, 400, 30}, {"a", 0, 0, 197.5, 30}, {"b", 202.5, 0, 197.5, 30}, {"c", 0, 0, 10, 10}, {"d", 0, 14, 10, 10}, {"e", 202.5, 0, 10, 30}}},
    {"B_calc_px_col", "#p{display:grid}#a{display:flex;flex-direction:column}#b{flex-basis:calc(10px + 5px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"B_calc_em_col", "#p{display:grid}#a{display:flex;flex-direction:column;font-size:10px}#b{flex-basis:calc(1em + 5px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"B_min_px_col", "#p{display:grid}#a{display:flex;flex-direction:column}#b{flex-basis:min(10px,20px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}}},
    {"B_max_pct_col", "#p{display:grid}#a{display:flex;flex-direction:column}#b{flex-basis:max(10px,5%);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 0}, {"a", 0, 0, 400, 0}, {"b", 0, 0, 10, 0}}},
    {"B_calc_px_row_h", "#p{display:grid}#a{display:flex}#b{flex-basis:calc(10px + 5px);height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 15, 10}}},
    {"B_calc_h_px", "#p{display:grid}#a{display:flex;flex-direction:column}#b{height:calc(10px + 5px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"B_calc_pct0", "#p{display:grid}#a{display:flex;flex-direction:column}#b{flex-basis:calc(10px + 0%);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 0}, {"a", 0, 0, 400, 0}, {"b", 0, 0, 10, 0}}},
    {"B_mixed_pct_px_col", "#p{display:grid}#a{display:flex;flex-direction:column}#b{flex-basis:calc(10px + 50%);width:10px}#c{flex-basis:20px;width:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 20}, {"a", 0, 0, 400, 20}, {"b", 0, 0, 10, 10}, {"c", 0, 10, 10, 10}}},
    {"B_col_wrap_calc_basis", "#p{display:grid}#a{display:flex;flex-direction:column;flex-wrap:wrap}#b{flex-basis:calc(30% + 2px);width:10px}#c{flex-basis:calc(10px + 5px);width:10px}", "<div id=p><div id=a><div id=b></div><div id=c></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 6.5}, {"c", 200, 0, 10, 15}}},
    {"C_block_h_calc", "#p{display:grid}#a{height:calc(10px + 5px);width:10px}", "<div id=p><div id=a></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 10, 15}}},
    {"C_block_in_item_h_calc", "#p{display:grid}#a{display:block}#b{height:calc(10px + 5px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"C_block_minh_calc", "#p{display:grid}#a{display:block;min-height:calc(10px + 5px)}", "<div id=p><div id=a></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}}},
    {"C_block_maxh_calc", "#p{display:grid}#a{display:block;max-height:calc(10px + 5px);height:30px}", "<div id=p><div id=a></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}}},
    {"C_row_item_h_calc", "#p{display:grid}#a{display:flex}#b{height:calc(10px + 5px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"C_row_item_minh_calc", "#p{display:grid}#a{display:flex}#b{min-height:calc(10px + 5px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"C_row_item_maxh_calc", "#p{display:grid}#a{display:flex}#b{max-height:calc(10px + 5px);width:10px;height:30px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"C_col_item_minh_calc", "#p{display:grid}#a{display:flex;flex-direction:column}#b{min-height:calc(10px + 5px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"C_col_item_maxh_calc", "#p{display:grid}#a{display:flex;flex-direction:column}#b{max-height:calc(10px + 5px);width:10px;height:30px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"C_col_item_h_px", "#p{display:grid}#a{display:flex;flex-direction:column}#b{height:15px;width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"C_col_item_basis_px", "#p{display:grid}#a{display:flex;flex-direction:column}#b{flex-basis:15px;width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"C_col_item_basis_em", "#p{display:grid}#a{display:flex;flex-direction:column;font-size:10px}#b{flex-basis:2em;width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 20}, {"a", 0, 0, 400, 20}, {"b", 0, 0, 10, 20}}},
    {"C_col_item_h_calc_em", "#p{display:grid}#a{display:flex;flex-direction:column;font-size:10px}#b{height:calc(2em + 1px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 21}, {"a", 0, 0, 400, 21}, {"b", 0, 0, 10, 21}}},
    {"C_col_item_h_min", "#p{display:grid}#a{display:flex;flex-direction:column}#b{height:min(10px,20px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}}},
    {"C_col_item_h_clamp", "#p{display:grid}#a{display:flex;flex-direction:column}#b{height:clamp(5px,10px,20px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 10}, {"a", 0, 0, 400, 10}, {"b", 0, 0, 10, 10}}},
    {"C_abs_top_calc", "#p{display:grid}#a{display:flex;position:relative}#b{position:absolute;top:calc(2px + 3px);width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 0}, {"a", 0, 0, 400, 0}, {"b", 0, 5, 10, 10}}},
    {"C_abs_bottom_calc", "#p{display:grid}#a{display:block;position:relative;height:20px}#b{position:absolute;bottom:calc(2px + 3px);width:10px;height:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 20}, {"a", 0, 0, 400, 20}, {"b", 0, 5, 10, 10}}},
    {"C_grid_inner_calc_h", "#p{display:grid}#a{display:grid}#b{height:calc(10px + 5px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"C_grid_item_h_calc_outer", "#p{display:grid}#a{height:calc(10px + 5px);display:flex}#b{width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"C_flexcol_in_block_calc", "#p{display:block}#a{display:flex;flex-direction:column}#b{height:calc(10px + 5px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"C_flexcol_in_flexcol_calc", "#p{display:flex;flex-direction:column}#a{display:flex;flex-direction:column}#b{height:calc(10px + 5px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 400, 15}, {"b", 0, 0, 10, 15}}},
    {"C_flexcol_in_flexrow_calc", "#p{display:flex}#a{display:flex;flex-direction:column}#b{height:calc(10px + 5px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 400, 15}, {"a", 0, 0, 10, 15}, {"b", 0, 0, 10, 15}}},
    {"C_flexcol_in_inline_block_calc", "#p{display:inline-block}#a{display:flex;flex-direction:column}#b{height:calc(10px + 5px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 10, 15}, {"a", 0, 0, 10, 15}, {"b", 0, 0, 10, 15}}},
    {"C_flexcol_in_abs_calc", "#p{position:absolute}#a{display:flex;flex-direction:column}#b{height:calc(10px + 5px);width:10px}", "<div id=p><div id=a><div id=b></div></div></div>", {{"p", 0, 0, 10, 15}, {"a", 0, 0, 10, 15}, {"b", 0, 0, 10, 15}}},
};

void chrome_table() {
    for (const auto& c : cases) {
        active = c.name;
        Page page(std::string("<body>") + c.html + "</body>", c.css);
        check(page.layout_status == AETHER_OK, "layout status OK (was -2 before GRID-FLEX-01)");
        for (const auto& b : c.boxes) expect(page, b.id, b.x, b.y, b.w, b.h);
    }
}

// derived: synthetic text (10 px per character, 20 px lines), same structure as the Chrome rows
void derived_text() {
    active = "derived text child of a flex item in an auto row";
    Page row("<body><div id='p'><div id='a'>hello</div></div></body>", "#p{display:grid}#a{display:flex}");
    check(row.layout_status == AETHER_OK, "layout status OK");
    expect(row, "p", 0, 0, 400, 20); expect(row, "a", 0, 0, 400, 20);
    active = "derived text child of a column flex item in an auto row";
    Page col("<body><div id='p'><div id='a'>hello</div></div></body>", "#p{display:grid}#a{display:flex;flex-direction:column}");
    check(col.layout_status == AETHER_OK, "layout status OK");
    expect(col, "p", 0, 0, 400, 20); expect(col, "a", 0, 0, 400, 20);
}
} // namespace

int main() {
    chrome_table();
    derived_text();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
