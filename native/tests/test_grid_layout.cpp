// P0-04: CSS grid layout. Every expected number was measured in Chrome 159 (headless, DPR 1) from the same HTML unless the
// row says "derived" (text at 10 px per character, 20 px lines: the deterministic double of the Page host, derived by
// hand from CSS Grid 12.5-12.8). Drives the public C ABI like a host: style runtime -> style map -> per-node computed
// style copy -> layout. Boxes are border boxes; the grid container sits at 0,0 of the page unless a case says otherwise.
// Every case also asserts layout_status == AETHER_OK and copy_failures == 0 (a style value never fails the pipeline).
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
long text_measures = 0;
std::string active = "setup";
void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s: %s\n", active.c_str(), what.c_str()); }
}
void require(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL infrastructure %s: %s\n", active.c_str(), what); std::exit(2); }
}
aether_text_metrics_t measure(const char* text, const aether_computed_style_t*, float, void*) {
    ++text_measures;
    return {10.f * static_cast<float>(std::strlen(text)), 20.f, 15.f};
}
const char* reset = "*{margin:0;padding:0;border:0;box-sizing:border-box;}html,body,div,span{display:block;}body{width:400px;}";

struct Page {
    aether_doc_t doc = nullptr; aether_style_runtime_t runtime = nullptr; aether_style_map_t map = nullptr;
    aether_layout_engine_t engine = nullptr; aether_layout_result_t layout = nullptr;
    int copy_failures = 0, layout_status = 0;
    Page(const std::string& html, const std::string& css, float viewport_width = 640, float viewport_height = 480) {
        require(aether_doc_create(&doc) == AETHER_OK, "doc");
        require(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK, "parse");
        aether_style_runtime_options_t options{};
        aether_style_environment_t env{viewport_width, viewport_height, 1, 16, 0, 0, 0};
        require(aether_style_runtime_create(&options, &env, nullptr, nullptr, &runtime) == AETHER_OK, "runtime");
        const std::string sheet = std::string(reset) + css;
        int64_t id = 0;
        require(aether_style_runtime_add_stylesheet(runtime, sheet.c_str(), 0, "grid.css", &id, nullptr) == AETHER_OK, "sheet");
        aether_style_update_t* updates = nullptr;
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        require(count >= 0, "resolve subtree");
        aether_style_updates_free(updates, count);
        require(aether_style_runtime_create_resolved_style_map(runtime, doc, &map) == AETHER_OK, "style map");
        require(aether_layout_create(measure, nullptr, &engine) == AETHER_OK, "engine");
        layout_status = aether_layout_layout(engine, doc, map, viewport_width, viewport_height, nullptr, nullptr, &layout);
        for (const char* id_name : {"p", "q", "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "s"}) {
            auto* node = aether_doc_get_element_by_id(doc, id_name);
            if (!node) continue;
            auto* handle = aether_style_map_get(map, node);
            if (!handle) { ++copy_failures; continue; }
            aether_computed_style_t flat{};
            if (aether_computed_style_copy(handle, &flat) != AETHER_OK) ++copy_failures; else aether_computed_style_free(&flat);
            aether_computed_style_handle_destroy(handle);
        }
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
void ok_page(const Page& page) {
    check(page.layout_status == AETHER_OK, "layout status OK");
    check(page.copy_failures == 0, "computed style copy OK for every element");
}

struct Item { const char* id; std::string style; std::string text; };
// <body><div id='p'><div id='a' style='...'>text</div>...</div></body>
std::string html(const std::vector<Item>& items, const std::string& before = "") {
    std::string out = "<body>" + before + "<div id='p'>";
    for (const auto& item : items)
        out += std::string("<div id='") + item.id + "'" + (item.style.empty() ? "" : " style='" + item.style + "'") + ">" + item.text + "</div>";
    return out + "</div></body>";
}
std::vector<Item> boxes(const char* ids, const std::string& style) {
    std::vector<Item> items;
    static std::vector<std::string> storage;
    storage.clear();
    for (const char* c = ids; *c; ++c) storage.emplace_back(1, *c);
    for (const auto& id : storage) items.push_back({id.c_str(), style, ""});
    return items;
}

// ── explicit tracks ───────────────────────────────────────────────────────────────────────────────────────────────
void explicit_tracks() {
    {   active = "G1 roadmap 4 columns, gap 12px 16px (the roadmap's 62 is 42 in Chrome)";
        Page page(html({{"a", "height:20px", ""}, {"b", "height:30px", ""}, {"c", "height:20px", ""}, {"d", "height:30px", ""},
                        {"e", "height:20px", ""}, {"f", "height:30px", ""}}),
                  "#p{display:grid;width:1000px;grid-template-columns:repeat(4,minmax(0,1fr));gap:12px 16px;}", 1200);
        ok_page(page);
        expect(page, "a", 0, 0, 238, 20); expect(page, "b", 254, 0, 238, 30); expect(page, "c", 508, 0, 238, 20); expect(page, "d", 762, 0, 238, 30);
        expect(page, "e", 0, 42, 238, 20); expect(page, "f", 254, 42, 238, 30); expect(page, "p", 0, 0, 1000, 72); }
    {   active = "G2 1.5fr 1fr gap 24";
        Page page(html({{"a", "height:10px", ""}, {"b", "height:10px", ""}}), "#p{display:grid;width:1000px;grid-template-columns:1.5fr 1fr;gap:24px;}", 1200);
        ok_page(page);
        expect(page, "a", 0, 0, 585.6f, 10); expect(page, "b", 609.6f, 0, 390.4f, 10); }
    {   active = "G5g overflowing minmax(100px,1fr)";
        Page page(html(boxes("abc", "height:10px")), "#p{display:grid;width:300px;grid-template-columns:repeat(3,minmax(100px,1fr));gap:10px;}");
        ok_page(page);
        expect(page, "a", 0, 0, 100, 10); expect(page, "b", 110, 0, 100, 10); expect(page, "c", 220, 0, 100, 10); }
    {   active = "G5h percent tracks";
        Page page(html(boxes("abc", "height:10px")), "#p{display:grid;width:300px;grid-template-columns:50% 25% 1fr;column-gap:10px;}");
        ok_page(page);
        expect(page, "a", 0, 0, 150, 10); expect(page, "b", 160, 0, 75, 10); expect(page, "c", 245, 0, 55, 10); }
    {   active = "G5i fr below 1 do not fill";
        Page page(html(boxes("ab", "height:10px")), "#p{display:grid;width:400px;grid-template-columns:0.25fr 0.25fr;}");
        ok_page(page);
        expect(page, "a", 0, 0, 100, 10); expect(page, "b", 100, 0, 100, 10); }
    {   active = "G5j rows 1fr 2fr with an indefinite height";
        Page page(html({{"a", "height:30px", ""}, {"b", "height:30px", ""}}), "#p{display:grid;width:400px;grid-template-columns:200px;grid-template-rows:1fr 2fr;}");
        ok_page(page);
        // rows 30 / 60; b has its own height:30px
        expect(page, "a", 0, 0, 200, 30); expect(page, "b", 0, 30, 200, 30); expect(page, "p", 0, 0, 400, 90); }
    {   active = "G5k minmax(60px,auto) rows";
        Page page(html({{"a", "height:20px", ""}, {"b", "height:100px", ""}}), "#p{display:grid;width:300px;grid-template-rows:repeat(2,minmax(60px,auto));}");
        ok_page(page);
        expect(page, "a", 0, 0, 300, 20); expect(page, "b", 0, 60, 300, 100); expect(page, "p", 0, 0, 300, 160); }
    {   active = "G5l auto + 1fr rows in a definite height";
        Page page(html({{"a", "height:30px", ""}, {"b", "", ""}, {"c", "", ""}, {"d", "height:100%", ""}}),
                  "#p{display:grid;width:300px;height:200px;grid-template-columns:100px 1fr;grid-template-rows:auto 1fr;gap:10px;}");
        ok_page(page);
        expect(page, "a", 0, 0, 100, 30); expect(page, "b", 110, 0, 190, 30); expect(page, "c", 0, 40, 100, 160); expect(page, "d", 110, 40, 190, 160); }
    {   active = "G5m three 1fr rows in a definite height";
        Page page(html(boxes("abc", "")), "#p{display:grid;width:300px;height:100px;grid-template-rows:repeat(3,1fr);row-gap:5px;}");
        ok_page(page);
        expect(page, "a", 0, 0, 300, 30); expect(page, "b", 0, 35, 300, 30); expect(page, "c", 0, 70, 300, 30); }
    {   active = "G5n percent row tracks behave as auto while the height is indefinite";
        Page page(html({{"a", "height:10px", ""}, {"b", "height:10px", ""}}), "#p{display:grid;width:300px;grid-template-rows:50% auto;}");
        ok_page(page);
        expect(page, "a", 0, 0, 300, 10); expect(page, "b", 0, 10, 300, 10);
        Page definite(html({{"a", "height:10px", ""}, {"b", "height:10px", ""}}), "#p{display:grid;width:300px;height:100px;grid-template-rows:50% auto;}");
        ok_page(definite);
        expect(definite, "a", 0, 0, 300, 10); expect(definite, "b", 0, 50, 300, 10); }
    {   active = "G5o auto rows share the free space";
        Page page(html({{"a", "height:20px", ""}, {"b", "", ""}}), "#p{display:grid;width:300px;height:300px;grid-template-columns:1fr;}");
        ok_page(page);
        expect(page, "a", 0, 0, 300, 20); expect(page, "b", 0, 160, 300, 140);
        Page start(html({{"a", "height:20px", ""}, {"b", "", ""}}), "#p{display:grid;width:300px;height:300px;grid-template-columns:1fr;align-content:start;}");
        ok_page(start);
        expect(start, "a", 0, 0, 300, 20); expect(start, "b", 0, 20, 300, 0); }
}

// ── auto-fill ─────────────────────────────────────────────────────────────────────────────────────────────────────
void auto_repeat() {
    {   active = "G3b auto-fill minmax(120px,1fr) in 500";
        Page page(html(boxes("abc", "height:10px")), "#p{display:grid;width:500px;grid-template-columns:repeat(auto-fill,minmax(120px,1fr));}", 800);
        ok_page(page);
        expect(page, "a", 0, 0, 125, 10); expect(page, "b", 125, 0, 125, 10); expect(page, "c", 250, 0, 125, 10); }
    {   active = "G3d auto-fill with gap 16px 10px";
        Page page(html(boxes("abcde", "height:10px")), "#p{display:grid;width:500px;grid-template-columns:repeat(auto-fill,minmax(120px,1fr));gap:16px 10px;}", 800);
        ok_page(page);
        expect(page, "a", 0, 0, 160, 10); expect(page, "b", 170, 0, 160, 10); expect(page, "c", 340, 0, 160, 10);
        expect(page, "d", 0, 26, 160, 10); expect(page, "e", 170, 26, 160, 10); expect(page, "p", 0, 0, 500, 36); }
    {   active = "G3g auto-fill minmax(100px,1fr) gap 10";
        Page page(html(boxes("abc", "height:10px")), "#p{display:grid;width:500px;grid-template-columns:repeat(auto-fill,minmax(100px,1fr));gap:10px;}", 800);
        ok_page(page);
        expect(page, "a", 0, 0, 117.5f, 10); expect(page, "b", 127.5f, 0, 117.5f, 10); expect(page, "c", 255, 0, 117.5f, 10); }
    {   active = "G3h auto-fill with rem tracks (html 16px)";
        Page page(html(boxes("abcde", "height:10px")), "#p{display:grid;width:600px;grid-template-columns:repeat(auto-fill,minmax(7.5rem,1fr));gap:8px;}", 800);
        ok_page(page);
        expect(page, "a", 0, 0, 144, 10); expect(page, "d", 456, 0, 144, 10); expect(page, "e", 0, 18, 144, 10); expect(page, "p", 0, 0, 600, 28); }
}

// ── placement ─────────────────────────────────────────────────────────────────────────────────────────────────────
void placement() {
    {   active = "G4 spans, negative lines, implicit rows";
        Page page(html({{"a", "grid-column:1 / -1;height:10px", ""}, {"b", "grid-column:span 2;height:10px", ""}, {"c", "height:10px", ""},
                        {"d", "grid-column:2 / 4;height:10px", ""}, {"e", "grid-row:span 2;grid-column:1;height:30px", ""}, {"f", "height:10px", ""},
                        {"g", "height:10px", ""}}),
                  "#p{display:grid;width:600px;grid-template-columns:repeat(3,1fr);gap:10px;}", 800);
        ok_page(page);
        expect(page, "a", 0, 0, 600, 10); expect(page, "b", 0, 20, 396.67f, 10); expect(page, "c", 406.67f, 20, 193.33f, 10);
        expect(page, "d", 203.33f, 40, 396.67f, 10); expect(page, "e", 0, 60, 193.33f, 30); expect(page, "f", 203.33f, 60, 193.33f, 10);
        expect(page, "g", 406.67f, 60, 193.33f, 10); expect(page, "p", 0, 0, 600, 90, 0.02f); }
    {   active = "G4b item spanning two rows";
        Page page(html({{"a", "grid-column:1 / 3;grid-row:1 / 3;height:50px", ""}, {"b", "height:10px", ""}, {"c", "height:10px", ""},
                        {"d", "grid-column:1 / -1;height:10px", ""}}),
                  "#p{display:grid;width:400px;grid-template-columns:repeat(3,1fr);}");
        ok_page(page);
        expect(page, "a", 0, 0, 266.67f, 50); expect(page, "b", 266.67f, 0, 133.33f, 10); expect(page, "c", 266.67f, 25, 133.33f, 10);
        expect(page, "d", 0, 50, 400, 10); expect(page, "p", 0, 0, 400, 60); }
    {   active = "G4c sparse cursor";
        Page page(html({{"a", "grid-column:2;height:10px", ""}, {"b", "height:10px", ""}, {"c", "height:10px", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:100px 100px;}");
        ok_page(page);
        expect(page, "a", 100, 0, 100, 10); expect(page, "b", 0, 10, 100, 10); expect(page, "c", 100, 10, 100, 10); expect(page, "p", 0, 0, 300, 20); }
    {   active = "G4d mixed definite and auto items (empty implicit row collapses)";
        Page page(html({{"a", "grid-column:2 / span 2;height:10px", ""}, {"b", "grid-column-start:3;grid-column-end:-1;height:10px", ""},
                        {"c", "grid-column:-3 / -1;height:10px", ""}, {"d", "grid-column:1 / span 2;grid-row:3;height:10px", ""},
                        {"e", "grid-row:1 / 3;grid-column:4;height:10px", ""}}),
                  "#p{display:grid;width:400px;grid-template-columns:repeat(4,1fr);}");
        ok_page(page);
        expect(page, "a", 100, 0, 200, 10); expect(page, "b", 200, 10, 200, 10); expect(page, "c", 200, 20, 200, 10);
        expect(page, "d", 0, 10, 200, 10); expect(page, "e", 300, 0, 100, 10); expect(page, "p", 0, 0, 400, 30); }
    {   active = "G4e locked row then auto";
        Page page(html({{"a", "grid-row:2;height:10px", ""}, {"b", "height:10px", ""}, {"c", "grid-column:1;height:10px", ""}, {"d", "height:10px", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:repeat(3,1fr);}");
        ok_page(page);
        expect(page, "a", 0, 10, 100, 10); expect(page, "b", 0, 0, 100, 10); expect(page, "c", 0, 20, 100, 10); expect(page, "d", 100, 20, 100, 10); }
    {   active = "G4f implicit third column";
        Page page(html({{"a", "grid-column:3;width:40px;height:10px", ""}, {"b", "height:10px", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:100px 100px;}");
        ok_page(page);
        expect(page, "a", 200, 0, 40, 10); expect(page, "b", 0, 10, 100, 10); expect(page, "p", 0, 0, 300, 20); }
    {   active = "G4g spans wider than the explicit grid";
        Page page(html({{"a", "grid-column:span 2;height:10px", ""}, {"b", "grid-column:span 2;height:10px", ""}, {"c", "grid-column:span 4;height:10px", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:repeat(3,1fr);}");
        ok_page(page);
        expect(page, "a", 0, 0, 200, 10); expect(page, "b", 200, 0, 100, 10); expect(page, "c", 0, 10, 300, 10); }
    {   active = "G4h grid-auto-columns";
        Page page(html({{"a", "grid-column:4;height:10px", ""}, {"b", "height:10px", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:50px;grid-auto-columns:40px;}");
        ok_page(page);
        expect(page, "a", 130, 0, 40, 10); expect(page, "b", 0, 10, 50, 10); }
    {   active = "G4i negative lines";
        Page page(html({{"a", "grid-column:-2;height:10px", ""}, {"b", "grid-column:-4 / span 1;height:10px", ""}, {"c", "grid-column-end:2;height:10px", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:repeat(3,1fr);}");
        ok_page(page);
        expect(page, "a", 200, 0, 100, 10); expect(page, "b", 0, 10, 100, 10); expect(page, "c", 0, 20, 100, 10); }
    {   active = "G4j order";
        Page page(html({{"a", "order:3;height:10px", ""}, {"b", "order:1;height:10px", ""}, {"c", "height:10px", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:repeat(3,1fr);}");
        ok_page(page);
        expect(page, "c", 0, 0, 100, 10); expect(page, "b", 100, 0, 100, 10); expect(page, "a", 200, 0, 100, 10); }
    {   active = "G4k column flow";
        Page page(html({{"a", "grid-row:2 / span 2;grid-column:1", ""}, {"b", "", ""}, {"c", "", ""}}),
                  "#p{display:grid;width:300px;grid-auto-flow:column;grid-template-rows:repeat(2,20px);grid-auto-columns:60px;}");
        ok_page(page);
        expect(page, "a", 0, 20, 60, 20); expect(page, "b", 0, 0, 60, 20); expect(page, "c", 60, 0, 60, 20); expect(page, "p", 0, 0, 300, 40); }
    {   active = "G4l grid-auto-rows with a spanning item";
        Page page(html({{"a", "", ""}, {"b", "", ""}, {"c", "grid-row:span 2", ""}, {"d", "", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:repeat(2,1fr);grid-auto-rows:40px;gap:5px;}");
        ok_page(page);
        expect(page, "a", 0, 0, 147.5f, 40); expect(page, "b", 152.5f, 0, 147.5f, 40); expect(page, "c", 0, 45, 147.5f, 85);
        expect(page, "d", 152.5f, 45, 147.5f, 40); expect(page, "p", 0, 0, 300, 130); }
    {   active = "G4m column flow with gaps";
        Page page(html(boxes("abcde", "")),
                  "#p{display:grid;width:300px;grid-auto-flow:column;grid-template-rows:repeat(2,30px);grid-auto-columns:50px;gap:4px;}");
        ok_page(page);
        expect(page, "a", 0, 0, 50, 30); expect(page, "b", 0, 34, 50, 30); expect(page, "c", 54, 0, 50, 30); expect(page, "d", 54, 34, 50, 30);
        expect(page, "e", 108, 0, 50, 30); expect(page, "p", 0, 0, 300, 64); }
    {   active = "G4n sparse packing";
        Page page(html({{"a", "grid-column:span 2;height:10px", ""}, {"b", "grid-column:span 2;height:10px", ""}, {"c", "height:10px", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:repeat(3,1fr);}");
        ok_page(page);
        expect(page, "a", 0, 0, 200, 10); expect(page, "b", 0, 10, 200, 10); expect(page, "c", 200, 10, 100, 10);
        Page dense(html({{"a", "grid-column:span 2;height:10px", ""}, {"b", "grid-column:span 2;height:10px", ""}, {"c", "height:10px", ""}}),
                   "#p{display:grid;width:300px;grid-template-columns:repeat(3,1fr);grid-auto-flow:row dense;}");
        ok_page(dense);
        expect(dense, "a", 0, 0, 200, 10); expect(dense, "b", 0, 10, 200, 10); expect(dense, "c", 200, 0, 100, 10); }
    {   active = "G12 display:none is skipped, visibility:hidden still occupies its cell";
        Page page(html({{"a", "display:none;height:10px", ""}, {"b", "height:10px", ""}, {"c", "visibility:hidden;height:10px", ""}, {"d", "height:10px", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:1fr 1fr;}");
        ok_page(page);
        expect(page, "b", 0, 0, 150, 10); expect(page, "c", 150, 0, 150, 10); expect(page, "d", 0, 10, 150, 10); }
    {   active = "negative line before the explicit grid creates implicit tracks in front";
        Page page(html({{"a", "grid-column:-5;height:10px", ""}, {"b", "grid-column:1;height:10px", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:100px 100px;grid-auto-columns:30px;}");
        ok_page(page);
        // [derived] line -5 of a 2-column grid is two tracks before the first line: columns -2 and -1 are 30px implicit tracks.
        expect(page, "a", 0, 0, 30, 10); expect(page, "b", 60, 0, 100, 10); }
}

// ── intrinsic tracks and the min-content floor of fr ──────────────────────────────────────────────────────────────
void intrinsic_tracks() {
    const std::string long_text(52, 'x');
    {   active = "G5 minmax(0,1fr) with overflow:hidden text vs 1fr (min-content floor) [derived]";
        Page page(html({{"a", "overflow:hidden;white-space:nowrap;min-width:0", long_text}, {"b", "", "yy"}}),
                  "#p{display:grid;width:300px;grid-template-columns:minmax(0,1fr) 100px;}");
        ok_page(page);
        expect(page, "a", 0, 0, 200, 20); expect(page, "b", 200, 0, 100, 20);
        Page floor(html({{"a", "white-space:nowrap", long_text}, {"b", "", "yy"}}), "#p{display:grid;width:300px;grid-template-columns:1fr 100px;}");
        ok_page(floor);
        expect(floor, "a", 0, 0, 520, 20); expect(floor, "b", 520, 0, 100, 20);
        Page scroller(html({{"a", "overflow:hidden;white-space:nowrap", long_text}, {"b", "", "yy"}}), "#p{display:grid;width:300px;grid-template-columns:1fr 100px;}");
        ok_page(scroller);
        expect(scroller, "a", 0, 0, 200, 20); expect(scroller, "b", 200, 0, 100, 20); }
    {   active = "G5b auto 1fr auto [derived]";
        Page page(html({{"a", "white-space:nowrap", "AAA"}, {"b", "white-space:nowrap", "mid"}, {"c", "white-space:nowrap", "CCCCCC"}}),
                  "#p{display:grid;width:500px;grid-template-columns:auto 1fr auto;gap:10px;}", 800);
        ok_page(page);
        expect(page, "a", 0, 0, 30, 20); expect(page, "b", 40, 0, 390, 20); expect(page, "c", 440, 0, 60, 20); }
    {   active = "G5c auto auto share free space up to the growth limits [derived]";
        Page page(html({{"a", "", "aa bb"}, {"b", "", "abcdef ghijkl mnopqr stuvwx"}}), "#p{display:grid;width:300px;grid-template-columns:auto auto;}");
        ok_page(page);
        // b wraps to two lines at 250 px (words are 60 px, 20 chars = 200 px fit), so the row is 40 px tall.
        expect(page, "a", 0, 0, 50, 40); expect(page, "b", 50, 0, 250, 40); }
    {   active = "G5d max-content min-content 1fr [derived]";
        Page page(html({{"a", "white-space:nowrap", "AAA BBB"}, {"b", "", "xx yyyy zz"}, {"c", "", "rest"}}),
                  "#p{display:grid;width:400px;grid-template-columns:max-content min-content 1fr;gap:10px;}");
        ok_page(page);
        expect(page, "a", 0, 0, 70, 60); expect(page, "b", 80, 0, 40, 60); expect(page, "c", 130, 0, 270, 60); }
    {   active = "G5e 1fr 1fr with a wide item vs minmax(0,1fr)";
        Page page(html({{"a", "width:200px;height:10px", ""}, {"b", "height:10px", ""}}), "#p{display:grid;width:300px;grid-template-columns:1fr 1fr;}");
        ok_page(page);
        expect(page, "a", 0, 0, 200, 10); expect(page, "b", 200, 0, 100, 10);
        Page zero(html({{"a", "width:200px;height:10px", ""}, {"b", "height:10px", ""}}), "#p{display:grid;width:300px;grid-template-columns:minmax(0,1fr) minmax(0,1fr);}");
        ok_page(zero);
        expect(zero, "a", 0, 0, 200, 10); expect(zero, "b", 150, 0, 150, 10); }
    {   active = "G5f item spanning two flexible tracks (spec 12.5 step 4)";
        Page page(html({{"a", "grid-column:1 / 3;width:400px;height:10px", ""}, {"b", "height:10px", ""}}), "#p{display:grid;width:300px;grid-template-columns:1fr 1fr;}");
        ok_page(page);
        expect(page, "a", 0, 0, 400, 10); expect(page, "b", 0, 10, 200, 10); }
    {   active = "wrapped text grows the row";
        Page page(html({{"a", "", "aaa bbb ccc ddd"}, {"b", "height:5px", ""}}), "#p{display:grid;width:100px;grid-template-columns:1fr 1fr;}");
        ok_page(page);
        // each 30 px word is on its own line at 50 px: four lines of 20 px; b has its own height and does not stretch. [derived]
        expect(page, "a", 0, 0, 50, 80); expect(page, "b", 50, 0, 50, 5); expect(page, "p", 0, 0, 100, 80); }
}

// ── alignment ─────────────────────────────────────────────────────────────────────────────────────────────────────
void alignment() {
    {   active = "G6 centred items and content";
        Page page(html({{"a", "width:40px;height:20px", ""}, {"b", "width:40px;height:20px", ""}, {"c", "width:40px;height:20px", ""}}),
                  "#p{display:grid;width:500px;height:200px;grid-template-columns:100px 100px;grid-template-rows:60px 60px;justify-content:center;align-items:center;justify-items:center;}", 800);
        ok_page(page);
        expect(page, "a", 180, 20, 40, 20); expect(page, "b", 280, 20, 40, 20); expect(page, "c", 180, 80, 40, 20); }
    {   active = "G6b end alignment";
        Page page(html({{"a", "height:20px", ""}, {"b", "width:40px", ""}}),
                  "#p{display:grid;width:500px;height:200px;grid-template-columns:100px 100px;grid-template-rows:60px 60px;justify-content:end;align-content:end;}", 800);
        ok_page(page);
        expect(page, "a", 300, 80, 100, 20); expect(page, "b", 400, 80, 40, 60); }
    {   active = "G6c space-between / space-around";
        Page page(html(boxes("abcd", "")),
                  "#p{display:grid;width:500px;height:200px;grid-template-columns:100px 100px;grid-template-rows:40px 40px;justify-content:space-between;align-content:space-around;}", 800);
        ok_page(page);
        expect(page, "a", 0, 30, 100, 40); expect(page, "b", 400, 30, 100, 40); expect(page, "c", 0, 130, 100, 40); expect(page, "d", 400, 130, 100, 40); }
    {   active = "G6g justify-content:space-around (grid honours it; flex distributes it too since P0-05b)";
        Page page(html(boxes("ab", "height:10px")), "#p{display:grid;width:300px;grid-template-columns:repeat(2,100px);justify-content:space-around;}");
        ok_page(page);
        expect(page, "a", 25, 0, 100, 10); expect(page, "b", 175, 0, 100, 10); }
    {   active = "space-evenly and center";
        Page evenly(html(boxes("ab", "height:10px")), "#p{display:grid;width:300px;grid-template-columns:repeat(2,50px);justify-content:space-evenly;}");
        ok_page(evenly);
        expect(evenly, "a", 66.67f, 0, 50, 10); expect(evenly, "b", 183.33f, 0, 50, 10);
        Page center(html(boxes("ab", "height:10px")), "#p{display:grid;width:300px;grid-template-columns:repeat(2,50px);justify-content:center;}");
        ok_page(center);
        expect(center, "a", 100, 0, 50, 10); expect(center, "b", 150, 0, 50, 10); }
    {   active = "G6d align-self / justify-self";
        Page page(html({{"a", "width:30px;height:20px;align-self:end;justify-self:end", ""}, {"b", "width:30px;height:20px;align-self:center;justify-self:center", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:150px 150px;grid-template-rows:60px;}");
        ok_page(page);
        expect(page, "a", 120, 40, 30, 20); expect(page, "b", 210, 20, 30, 20); }
    {   active = "G6e auto margins";
        Page page(html({{"a", "width:30px;height:20px;margin:auto", ""}, {"b", "width:30px;height:20px;margin-left:auto", ""}, {"c", "width:40px;height:20px;margin:5px auto", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:150px 150px;grid-template-rows:60px 60px;}");
        ok_page(page);
        expect(page, "a", 60, 20, 30, 20); expect(page, "b", 270, 0, 30, 20); expect(page, "c", 55, 65, 40, 20); }
    {   active = "G6f place-items";
        Page page(html(boxes("ab", "width:10px;height:10px")),
                  "#p{display:grid;width:300px;grid-template-columns:20% 1fr;grid-template-rows:40px;place-items:center end;}");
        ok_page(page);
        expect(page, "a", 50, 15, 10, 10); expect(page, "b", 290, 15, 10, 10); }
    {   active = "G7 padding, border and margins of the container and its items";
        Page page(html({{"a", "margin:5px;height:10px", ""}, {"b", "margin:3px 4px 7px 2px;height:10px", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:repeat(2,100px);padding:10px;border:2px solid #000;}");
        ok_page(page);
        expect(page, "p", 0, 0, 300, 44); expect(page, "a", 17, 17, 90, 10); expect(page, "b", 114, 15, 94, 10); }
    {   active = "G7b percentage width resolves against the grid area, max-width clamps";
        Page page(html({{"a", "width:100%;padding:10px;height:10px", ""}, {"b", "max-width:50px;height:10px", ""}}),
                  "#p{display:grid;width:300px;grid-template-columns:100px 1fr;}");
        ok_page(page);
        check(near(page.rect("a").width, 100, 0.02f), "a width 100"); expect(page, "b", 100, 0, 50, 10); }
    {   active = "G7c margin top counts in the row height";
        Page page(html({{"a", "margin-top:10px;height:10px", ""}, {"b", "height:30px", ""}}), "#p{display:grid;width:300px;grid-template-columns:100px 100px;}");
        ok_page(page);
        expect(page, "a", 0, 10, 100, 10); expect(page, "b", 100, 0, 100, 30); expect(page, "p", 0, 0, 300, 30); }
    {   active = "G7d margins do not collapse through the grid container; its own margins collapse with siblings";
        Page page(html({{"a", "margin-top:30px;height:10px", ""}}, "<div id='s' style='height:5px;margin-bottom:20px'></div>"),
                  "#p{display:grid;width:300px;grid-template-columns:100px;margin-top:10px;}");
        ok_page(page);
        expect(page, "p", 0, 25, 300, 40); expect(page, "a", 0, 55, 100, 10); }
    {   active = "G8 scroll panes: minmax(0,fr) columns, min-height:0 + overflow:auto, percent height of a child";
        Page page(html({{"a", "min-height:0;overflow:auto", "<div id='c' style='height:500px'></div>"}, {"b", "min-height:0;overflow:auto", "<div id='d' style='height:50%'></div>"}}),
                  "#p{display:grid;width:400px;height:300px;grid-template-columns:minmax(0,1.5fr) minmax(0,1fr);gap:8px;}");
        ok_page(page);
        expect(page, "a", 0, 0, 235.2f, 300); expect(page, "b", 243.2f, 0, 156.8f, 300); expect(page, "c", 0, 0, 235.2f, 500);
        expect(page, "d", 243.2f, 0, 156.8f, 150); }
}

// ── robustness: never throws, never fails the layout ──────────────────────────────────────────────────────────────
void robustness() {
    const char* values[] = {
        "grid-template-columns:1e30px 1e30px", "grid-template-columns:repeat(1000,1e30px)", "grid-template-columns:1e38fr 1e38fr",
        "grid-template-rows:1e30px 1fr;height:100px", "grid-template-columns:repeat(auto-fill,1px)", "grid-template-columns:repeat(auto-fill,minmax(0,1px))",
        "grid-template-columns:repeat(auto-fit,0px);gap:0", "grid-template-columns:repeat(1000,1px);gap:1e30px", "gap:1e30px;grid-template-columns:1fr 1fr",
        "grid-auto-rows:1e30px", "grid-auto-columns:1e30px;grid-auto-flow:column", "grid-template-columns:none;grid-template-rows:none",
        "grid-template-columns:repeat(500,1px 1px);grid-template-rows:repeat(500,1px 1px)", "grid-template-columns:calc(1px+2px)",
    };
    for (const char* value : values) {
        active = std::string("robust ") + value;
        Page page(html({{"a", "grid-column:1000000;grid-row:1000000;height:10px", "t"}, {"b", "grid-column:span 100000;height:10px", "t"}, {"c", "grid-row:-1000000", "t"}}),
                  std::string("#p{display:grid;width:300px;") + value + ";}");
        ok_page(page);
        check(std::isfinite(page.rect("a").x) && std::isfinite(page.rect("p").height), "finite geometry");
    }
    {   active = "2000 auto-placed items";
        std::string body = "<body><div id='p'>";
        for (int i = 0; i < 2000; ++i) body += "<div style='height:1px'></div>";
        body += "</div></body>";
        Page page(body, "#p{display:grid;width:300px;grid-template-columns:repeat(7,1fr);gap:1px;}");
        ok_page(page);
        check(std::isfinite(page.rect("p").height) && page.rect("p").height > 0, "container has a finite height"); }
    {   active = "depth-6 nested auto-row grids stay cheap (memoised row measurement)";
        std::string inner = "<div id='a' style='white-space:nowrap'>x</div>";
        std::string body = inner;
        for (int level = 0; level < 6; ++level) body = "<div class='g'>" + body + "</div><div class='g'>" + body + "</div>";
        body = "<body><div id='p' class='g'>" + body + "</div></body>";
        text_measures = 0;
        Page page(body, ".g{display:grid;grid-template-columns:1fr;}");
        ok_page(page);
        check(page.rect("a").width > 0, "innermost item laid out");
        // 2^6 = 64 leaves per branch; a naive measure+final pass per level is 2^(2*6) times the work per leaf.
        std::fprintf(stderr, "  nested stress: %ld text measurements\n", text_measures);
        check(text_measures < 8000, "bounded number of text measurements"); }
}


// ── 04c: auto-fit collapse, intrinsic sizing of a grid container, min/max-height rows, abspos static position ───────
void auto_fit_and_intrinsic() {
    {   active = "G3 auto-fit collapses the empty fourth track";
        Page page(html(boxes("abc", "height:10px")), "#p{display:grid;width:500px;grid-template-columns:repeat(auto-fit,minmax(120px,1fr));}", 800);
        ok_page(page);
        expect(page, "a", 0, 0, 166.67f, 10); expect(page, "b", 166.67f, 0, 166.67f, 10); expect(page, "c", 333.33f, 0, 166.67f, 10); }
    {   active = "G3c auto-fit with gap 16 (the roadmap's 156)";
        Page page(html(boxes("abc", "height:10px")), "#p{display:grid;width:500px;grid-template-columns:repeat(auto-fit,minmax(120px,1fr));gap:16px;}", 800);
        ok_page(page);
        expect(page, "a", 0, 0, 156, 10); expect(page, "b", 172, 0, 156, 10); expect(page, "c", 344, 0, 156, 10); }
    {   active = "G3e auto-fit minmax(100px,1fr) gap 10, 3 items";
        Page page(html(boxes("abc", "height:10px")), "#p{display:grid;width:500px;grid-template-columns:repeat(auto-fit,minmax(100px,1fr));gap:10px;}", 800);
        ok_page(page);
        expect(page, "a", 0, 0, 160, 10); expect(page, "b", 170, 0, 160, 10); expect(page, "c", 340, 0, 160, 10); }
    {   active = "G3f auto-fit: empty tracks in the middle collapse with one gutter";
        Page page(html({{"a", "grid-column:1;height:10px", ""}, {"b", "grid-column:3;height:10px", ""}}),
                  "#p{display:grid;width:500px;grid-template-columns:repeat(auto-fit,minmax(100px,1fr));gap:10px;}", 800);
        ok_page(page);
        expect(page, "a", 0, 0, 245, 10); expect(page, "b", 255, 0, 245, 10); }
    {   active = "auto-fit with five items keeps four tracks";
        Page page(html(boxes("abcde", "height:10px")), "#p{display:grid;width:600px;grid-template-columns:repeat(auto-fit,minmax(7.5rem,1fr));gap:8px;}", 800);
        ok_page(page);
        expect(page, "a", 0, 0, 144, 10); expect(page, "d", 456, 0, 144, 10); expect(page, "e", 0, 18, 144, 10); expect(page, "p", 0, 0, 600, 28); }
    {   active = "G9 grid as a flex item (intrinsic width 50px + max-content of 1fr)";
        Page page("<body><div id='p' style='display:flex'><div id='q' style='display:grid;grid-template-columns:50px 1fr'>"
                  "<div id='a' style='width:10px;height:10px'></div><div id='b' style='width:70px;height:10px'></div></div></div></body>", "");
        ok_page(page);
        expect(page, "q", 0, 0, 120, 10); expect(page, "a", 0, 0, 10, 10); expect(page, "b", 50, 0, 70, 10); }
    {   active = "G9b grid inside an inline-block";
        Page page("<body><div id='p' style='display:inline-block'><div id='q' style='display:grid;grid-template-columns:50px 1fr 30px'>"
                  "<div id='a' style='width:20px;height:10px'></div><div id='b' style='width:40px;height:10px'></div><div id='c' style='height:10px'></div></div></div></body>", "");
        ok_page(page);
        expect(page, "p", 0, 0, 120, 10); expect(page, "a", 0, 0, 20, 10); expect(page, "b", 50, 0, 40, 10); expect(page, "c", 90, 0, 30, 10); }
    {   active = "G9c absolutely positioned grid shrinks to its tracks";
        Page page("<body><div id='p' style='position:relative;height:50px'><div id='q' style='display:grid;position:absolute;left:10px;top:5px;grid-template-columns:repeat(2,30px);gap:6px'>"
                  "<div id='a' style='height:10px'></div><div id='b' style='height:10px'></div></div></div></body>", "");
        ok_page(page);
        expect(page, "q", 10, 5, 66, 10); expect(page, "b", 46, 5, 30, 10); }
    {   active = "G9d nested grids";
        Page page("<body><div id='p' style='display:grid;width:410px;grid-template-columns:1fr 1fr;gap:10px'><div id='q' style='display:grid;grid-template-columns:repeat(2,1fr);gap:4px'>"
                  "<div id='a' style='height:10px'></div><div id='b' style='height:20px'></div></div><div id='c' style='height:5px'></div></div></body>", "");
        ok_page(page);
        expect(page, "q", 0, 0, 200, 20); expect(page, "a", 0, 0, 98, 10); expect(page, "b", 102, 0, 98, 20); expect(page, "c", 210, 0, 200, 5); }
    {   active = "G9e grid with 1fr row in a column flex container";
        Page page("<body><div id='p' style='display:flex;flex-direction:column;height:200px'><div id='q' style='display:grid;flex:1;min-height:0;grid-template-rows:auto 1fr'>"
                  "<div id='a' style='height:30px'></div><div id='b'></div></div></div></body>", "");
        ok_page(page);
        expect(page, "q", 0, 0, 400, 200); expect(page, "a", 0, 0, 400, 30); expect(page, "b", 0, 30, 400, 170); }
    {   active = "min-height makes the free space of 1fr rows definite";
        Page page(html({{"a", "height:30px", ""}, {"b", "", ""}}), "#p{display:grid;width:300px;min-height:200px;grid-template-rows:auto 1fr;}");
        ok_page(page);
        expect(page, "p", 0, 0, 300, 200); expect(page, "b", 0, 30, 300, 170);
        Page max(html({{"a", "height:30px", ""}, {"b", "height:300px", ""}}), "#p{display:grid;width:300px;max-height:100px;grid-template-rows:auto 1fr;}");
        ok_page(max);
        expect(max, "p", 0, 0, 300, 100); }
    {   active = "abspos child of a grid: static position";
        Page positioned(html({{"a", "position:absolute;width:20px;height:20px", ""}}),
                        "#p{display:grid;position:relative;width:300px;height:100px;padding:10px 20px;}");
        ok_page(positioned);
        expect(positioned, "a", 0, 0, 20, 20);
        Page centered(html({{"a", "position:absolute;width:20px;height:20px", ""}}),
                      "#p{display:grid;position:relative;width:300px;height:100px;place-items:center;}");
        ok_page(centered);
        expect(centered, "a", 140, 40, 20, 20);
        Page insets(html({{"a", "position:absolute;width:10px;height:10px;right:0;top:0", ""}}),
                    "#p{display:grid;position:relative;width:300px;height:100px;}");
        ok_page(insets);
        expect(insets, "a", 290, 0, 10, 10); }
    {   active = "grid flows into table cells and keeps tables unchanged";
        Page page("<body><div id='p' style='display:table;width:300px'><div id='r' style='display:table-row'><div id='c' style='display:table-cell'>"
                  "<div id='q' style='display:grid;grid-template-columns:1fr 1fr'><div id='a' style='height:10px'></div><div id='b' style='height:10px'></div></div></div></div></div></body>", "");
        ok_page(page);
        expect(page, "a", 0, 0, 150, 10); expect(page, "b", 150, 0, 150, 10); }
}

// ── structure: the grid is a block-level box for everything outside it ────────────────────────────────────────────
void block_context() {
    active = "grid container is block-level with auto width";
    Page page(html({{"a", "height:10px", ""}}), "#p{display:grid;grid-template-columns:1fr 2fr;}");
    ok_page(page);
    expect(page, "p", 0, 0, 400, 10); expect(page, "a", 0, 0, 133.33f, 10);
    active = "grid container with a text child (anonymous item)";
    Page text(html({{"a", "", "hello"}}, ""), "#p{display:grid;grid-template-columns:100px 100px;}");
    ok_page(text);
    expect(text, "a", 0, 0, 100, 20);
    active = "empty grid still has the height of its explicit rows";
    Page empty("<body><div id='p'></div></body>", "#p{display:grid;grid-template-rows:50px 50px;gap:10px;}");
    ok_page(empty);
    expect(empty, "p", 0, 0, 400, 110);
}
} // namespace

int main() {
    explicit_tracks();
    auto_repeat();
    placement();
    intrinsic_tracks();
    alignment();
    auto_fit_and_intrinsic();
    robustness();
    block_context();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
