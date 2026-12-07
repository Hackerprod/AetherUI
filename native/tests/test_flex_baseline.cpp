// P0-05b: flex align-items/align-self:baseline (horizontal-tb rows), justify-content space-around/space-evenly and
// align-content for flex-wrap containers (ABI 0.45). Every expected number was measured in headless Chrome 159 (DPR 1,
// Arial) from the same HTML (generator: work/P0-05b/tools/gen_test.py, raw data chrome*.json). The host double mirrors
// the Chrome line model for Arial (A = round(.9053 s), D = round(.2119 s), baseline = A + floor((L - (A + D)) / 2),
// width = chars * size / 2): rows assert y and height of every item, and x and width only where the item has an
// explicit width (text advance is host dependent). Chrome positions are 1/64 px LayoutUnits: x/y tolerance 0.05.
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include <aether/aether_contextual_layout.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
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

struct fixture {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t map{};
    aether_layout_engine_t engine{}; aether_layout_result_t layout{};
    fixture(const std::string& css, const std::string& children, bool opt_in) {
        REQUIRE(aether_doc_create(&doc) == AETHER_OK);
        const auto html = std::string("<!doctype html><html><body><div id='p'>") + children + "</div></body></html>";
        REQUIRE(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK);
        aether_style_runtime_options_t options{};
        aether_style_environment_t environment{800, 600, 1, 16, 0, 0, 0};
        REQUIRE(aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime) == AETHER_OK);
        int64_t sheet;
        const auto source = std::string("*{display:block;margin:0;padding:0}html{font-size:16px}body{line-height:1.25}span{display:inline}") + css;
        REQUIRE(aether_style_runtime_add_stylesheet(runtime, source.c_str(), 0, "p005b", &sheet, nullptr) == AETHER_OK);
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
    aether_rectf r(const char* id) {
        auto node = aether_doc_get_element_by_id(doc, id);
        auto b = node ? aether_layout_result_find_primary_box(layout, node) : nullptr;
        if (!b) { std::fprintf(stderr, "missing box #%s\n", id); std::abort(); }
        return aether_layout_box_get_border_box(b);
    }
    float left(const char* id) { return r(id).x - r("p").x; }
    float top(const char* id) { return r(id).y - r("p").y; }
    ~fixture() { aether_layout_result_destroy(layout); aether_layout_destroy(engine); aether_style_map_destroy(map); aether_style_runtime_destroy(runtime); aether_doc_destroy(doc); }
};

static int failures = 0;
static void check(float actual, float expected, const std::string& what, float tolerance = .05f) {
    if (std::isnan(actual) || std::fabs(actual - expected) > tolerance) {
        std::fprintf(stderr, "FAIL %s: expected %.3f, got %.3f\n", what.c_str(), expected, actual);
        ++failures;
    }
}
static void require_true(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }

enum : int { kY = 1, kH = 2, kX = 4, kW = 8 };
struct chk { const char* id; int mask; float x, y, w, h; };
struct row { const char* name; const char* css; const char* html; float pw, ph; bool check_pw; std::vector<chk> checks; };

static const row kRows[] = {
    {"bl_sizes", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><span id=b style="font-size:32px">B</span><span id=c style="font-size:12px">C</span>)H", 300.00f, 32.00f, true, {{"a", 3, 0.00f, 14.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 32.00f}, {"c", 3, 32.02f, 17.00f, 8.67f, 12.00f}}},
    {"bl_sizes_lhn", R"CSS(display:flex;width:300px;align-items:baseline;line-height:normal;)CSS", R"H(<span id=a style="font-size:16px">A</span><span id=b style="font-size:32px">B</span><span id=c style="font-size:12px">C</span>)H", 300.00f, 37.00f, true, {{"a", 3, 0.00f, 15.00f, 10.67f, 18.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 37.00f}, {"c", 3, 32.02f, 18.00f, 8.67f, 14.00f}}},
    {"bl_pad", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><span id=b style="font-size:16px;padding-top:10px">B</span><span id=c style="font-size:24px;border-bottom:4px solid">C</span>)H", 300.00f, 31.00f, true, {{"a", 3, 0.00f, 10.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 10.67f, 26.00f}, {"c", 3, 21.34f, 3.00f, 17.34f, 28.00f}}},
    {"bl_margin", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px;margin-top:5px">A</span><span id=b style="font-size:32px">B</span>)H", 300.00f, 32.00f, true, {{"a", 3, 0.00f, 14.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 32.00f}}},
    {"bl_self", R"CSS(display:flex;width:300px;align-items:flex-start;line-height:1;)CSS", R"H(<span id=a style="font-size:16px;align-self:baseline">A</span><span id=b style="font-size:32px;align-self:baseline">B</span><span id=c style="font-size:20px">C</span>)H", 300.00f, 32.00f, true, {{"a", 3, 0.00f, 14.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 32.00f}, {"c", 3, 32.02f, 0.00f, 14.45f, 20.00f}}},
    {"bl_self_single", R"CSS(display:flex;width:300px;align-items:flex-start;line-height:1;)CSS", R"H(<span id=a style="font-size:16px;align-self:baseline">A</span><span id=b style="font-size:32px">B</span>)H", 300.00f, 32.00f, true, {{"a", 3, 0.00f, 0.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 32.00f}}},
    {"bl_defh", R"CSS(display:flex;width:300px;align-items:baseline;height:100px;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><span id=b style="font-size:32px">B</span>)H", 300.00f, 100.00f, true, {{"a", 3, 0.00f, 14.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 32.00f}}},
    {"bl_stretch_mix", R"CSS(display:flex;width:300px;align-items:baseline;height:100px;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><span id=b style="font-size:32px;align-self:stretch">B</span><span id=c style="font-size:20px;align-self:center">C</span>)H", 300.00f, 100.00f, true, {{"a", 3, 0.00f, 0.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 100.00f}, {"c", 3, 32.02f, 40.00f, 14.45f, 20.00f}}},
    {"bl_automargin", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><span id=b style="font-size:32px;margin-top:auto">B</span><span id=c style="font-size:24px">C</span>)H", 300.00f, 32.00f, true, {{"a", 3, 0.00f, 7.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 32.00f}, {"c", 3, 32.02f, 0.00f, 17.34f, 24.00f}}},
    {"bl_wrap", R"CSS(display:flex;width:150px;align-items:baseline;flex-wrap:wrap;line-height:1;)CSS", R"H(<span id=a style="font-size:16px;width:70px">A</span><span id=b style="font-size:32px;width:70px">B</span><span id=c style="font-size:24px;width:70px">C</span><span id=d style="font-size:12px;width:70px">D</span>)H", 150.00f, 56.00f, true, {{"a", 11, 0.00f, 14.00f, 70.00f, 16.00f}, {"b", 11, 70.00f, 0.00f, 70.00f, 32.00f}, {"c", 11, 0.00f, 32.00f, 70.00f, 24.00f}, {"d", 11, 70.00f, 42.00f, 70.00f, 12.00f}}},
    {"bl_column", R"CSS(display:flex;width:200px;align-items:baseline;flex-direction:column;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><span id=b style="font-size:32px">B</span>)H", 200.00f, 48.00f, true, {{"a", 3, 0.00f, 0.00f, 10.67f, 16.00f}, {"b", 3, 0.00f, 16.00f, 21.34f, 32.00f}}},
    {"bl_rowrev", R"CSS(display:flex;width:300px;align-items:baseline;flex-direction:row-reverse;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><span id=b style="font-size:32px">B</span>)H", 300.00f, 32.00f, true, {{"a", 3, 289.33f, 14.00f, 10.67f, 16.00f}, {"b", 3, 267.98f, 0.00f, 21.34f, 32.00f}}},
    {"bl_empty", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><div id=b style="width:20px;height:20px;"></div>)H", 300.00f, 23.00f, true, {{"a", 3, 0.00f, 7.00f, 10.67f, 16.00f}, {"b", 11, 10.67f, 0.00f, 20.00f, 20.00f}}},
    {"bl_empty_margin", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><div id=b style="width:20px;height:20px;margin:5px 0 7px"></div>)H", 300.00f, 32.00f, true, {{"a", 3, 0.00f, 12.00f, 10.67f, 16.00f}, {"b", 11, 10.67f, 5.00f, 20.00f, 20.00f}}},
    {"bl_nested", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<div id=a style="font-size:16px">A</div><div id=b style="font-size:16px;padding:10px 0 0"><div id=bb style='font-size:32px;padding-top:5px'>B</div></div>)H", 300.00f, 47.00f, true, {{"a", 3, 0.00f, 29.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 47.00f}, {"bb", 3, 10.67f, 10.00f, 21.34f, 37.00f}}},
    {"bl_overflow", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><div id=b style="font-size:32px;overflow:hidden;height:20px">B</div>)H", 300.00f, 23.00f, true, {{"a", 3, 0.00f, 7.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 20.00f}}},
    {"bl_flexitem", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<div id=a style="font-size:16px">A</div><div id=b style="display:flex;align-items:flex-end;height:50px;font-size:32px"><span id=bb>B</span></div>)H", 300.00f, 50.00f, true, {{"a", 3, 0.00f, 32.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 50.00f}, {"bb", 3, 10.67f, 18.00f, 21.34f, 32.00f}}},
    {"bl_lh", R"CSS(display:flex;width:300px;align-items:baseline;)CSS", R"H(<span id=a style="font-size:16px;line-height:30px">A</span><span id=b style="font-size:32px;line-height:1">B</span>)H", 300.00f, 37.00f, true, {{"a", 3, 0.00f, 7.00f, 10.67f, 30.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 32.00f}}},
    {"bl_gap", R"CSS(display:flex;width:300px;align-items:baseline;gap:10px;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><span id=b style="font-size:32px">B</span>)H", 300.00f, 32.00f, true, {{"a", 3, 0.00f, 14.00f, 10.67f, 16.00f}, {"b", 3, 20.67f, 0.00f, 21.34f, 32.00f}}},
    {"bl_firstbaseline", R"CSS(display:flex;width:300px;align-items:first baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><span id=b style="font-size:32px">B</span>)H", 300.00f, 32.00f, true, {{"a", 3, 0.00f, 14.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 32.00f}}},
    {"bl_inlineflex", R"CSS(line-height:1;)CSS", R"H(<span id=c style="display:inline-flex;align-items:baseline"><span id=a style="font-size:16px">A</span><span id=b style="font-size:32px">B</span></span>)H", 300.00f, 32.00f, false, {{"c", 3, 0.00f, 0.00f, 32.02f, 32.00f}, {"a", 3, 0.00f, 14.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 32.00f}}},
    {"bl_pcontainer", R"CSS(line-height:1;font-size:16px;)CSS", R"H(<span id=c style="display:inline-flex;align-items:baseline;padding:4px"><span id=a style="font-size:12px">A</span><span id=b style="font-size:28px">B</span></span> text)H", 300.00f, 36.00f, false, {{"c", 3, 0.00f, 0.00f, 34.70f, 36.00f}, {"a", 3, 4.00f, 17.00f, 8.02f, 12.00f}, {"b", 3, 12.02f, 4.00f, 18.69f, 28.00f}}},
    {"jc_around", R"CSS(display:flex;width:300px;)CSS", R"H(<div id=a style="width:50px;height:10px;"></div><div id=b style="width:50px;height:10px;"></div><div id=c style="width:50px;height:10px;"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 0.00f, 0.00f, 50.00f, 10.00f}, {"b", 15, 50.00f, 0.00f, 50.00f, 10.00f}, {"c", 15, 100.00f, 0.00f, 50.00f, 10.00f}}},
    {"jc_around_style", R"CSS(display:flex;width:300px;justify-content:space-around;)CSS", R"H(<div id=a style="width:50px;height:10px;"></div><div id=b style="width:50px;height:10px;"></div><div id=c style="width:50px;height:10px;"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 25.00f, 0.00f, 50.00f, 10.00f}, {"b", 15, 125.00f, 0.00f, 50.00f, 10.00f}, {"c", 15, 225.00f, 0.00f, 50.00f, 10.00f}}},
    {"jc_evenly", R"CSS(display:flex;width:300px;justify-content:space-evenly;)CSS", R"H(<div id=a style="width:50px;height:10px;"></div><div id=b style="width:50px;height:10px;"></div><div id=c style="width:50px;height:10px;"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 37.50f, 0.00f, 50.00f, 10.00f}, {"b", 15, 125.00f, 0.00f, 50.00f, 10.00f}, {"c", 15, 212.50f, 0.00f, 50.00f, 10.00f}}},
    {"jc_around_gap", R"CSS(display:flex;width:300px;justify-content:space-around;gap:10px;)CSS", R"H(<div id=a style="width:50px;height:10px;"></div><div id=b style="width:50px;height:10px;"></div><div id=c style="width:50px;height:10px;"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 21.66f, 0.00f, 50.00f, 10.00f}, {"b", 15, 124.98f, 0.00f, 50.00f, 10.00f}, {"c", 15, 228.33f, 0.00f, 50.00f, 10.00f}}},
    {"jc_evenly_gap", R"CSS(display:flex;width:300px;justify-content:space-evenly;gap:10px;)CSS", R"H(<div id=a style="width:50px;height:10px;"></div><div id=b style="width:50px;height:10px;"></div><div id=c style="width:50px;height:10px;"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 32.50f, 0.00f, 50.00f, 10.00f}, {"b", 15, 125.00f, 0.00f, 50.00f, 10.00f}, {"c", 15, 217.50f, 0.00f, 50.00f, 10.00f}}},
    {"jc_around_single", R"CSS(display:flex;width:300px;justify-content:space-around;)CSS", R"H(<div id=a style="width:50px;height:10px;"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 125.00f, 0.00f, 50.00f, 10.00f}}},
    {"jc_evenly_single", R"CSS(display:flex;width:300px;justify-content:space-evenly;)CSS", R"H(<div id=a style="width:50px;height:10px;"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 125.00f, 0.00f, 50.00f, 10.00f}}},
    {"jc_around_over", R"CSS(display:flex;width:300px;justify-content:space-around;)CSS", R"H(<div id=a style="width:150px;height:10px;flex-shrink:0"></div><div id=b style="width:150px;height:10px;flex-shrink:0"></div><div id=c style="width:150px;height:10px;flex-shrink:0"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 0.00f, 0.00f, 150.00f, 10.00f}, {"b", 15, 150.00f, 0.00f, 150.00f, 10.00f}, {"c", 15, 300.00f, 0.00f, 150.00f, 10.00f}}},
    {"jc_evenly_over", R"CSS(display:flex;width:300px;justify-content:space-evenly;)CSS", R"H(<div id=a style="width:150px;height:10px;flex-shrink:0"></div><div id=b style="width:150px;height:10px;flex-shrink:0"></div><div id=c style="width:150px;height:10px;flex-shrink:0"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 0.00f, 0.00f, 150.00f, 10.00f}, {"b", 15, 150.00f, 0.00f, 150.00f, 10.00f}, {"c", 15, 300.00f, 0.00f, 150.00f, 10.00f}}},
    {"jc_around_grow", R"CSS(display:flex;width:300px;justify-content:space-around;)CSS", R"H(<div id=a style="width:50px;height:10px;flex-grow:1"></div><div id=b style="width:50px;height:10px;"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 0.00f, 0.00f, 250.00f, 10.00f}, {"b", 15, 250.00f, 0.00f, 50.00f, 10.00f}}},
    {"jc_around_rev", R"CSS(display:flex;width:300px;justify-content:space-around;flex-direction:row-reverse;)CSS", R"H(<div id=a style="width:50px;height:10px;"></div><div id=b style="width:50px;height:10px;"></div><div id=c style="width:50px;height:10px;"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 225.00f, 0.00f, 50.00f, 10.00f}, {"b", 15, 125.00f, 0.00f, 50.00f, 10.00f}, {"c", 15, 25.00f, 0.00f, 50.00f, 10.00f}}},
    {"jc_evenly_rev", R"CSS(display:flex;width:300px;justify-content:space-evenly;flex-direction:row-reverse;)CSS", R"H(<div id=a style="width:50px;height:10px;"></div><div id=b style="width:50px;height:10px;"></div><div id=c style="width:50px;height:10px;"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 212.50f, 0.00f, 50.00f, 10.00f}, {"b", 15, 125.00f, 0.00f, 50.00f, 10.00f}, {"c", 15, 37.50f, 0.00f, 50.00f, 10.00f}}},
    {"jc_around_col", R"CSS(display:flex;flex-direction:column;height:200px;justify-content:space-around;)CSS", R"H(<div id=a style="width:50px;height:20px;"></div><div id=b style="width:50px;height:20px;"></div><div id=c style="width:50px;height:20px;"></div>)H", 300.00f, 200.00f, false, {{"a", 15, 0.00f, 23.33f, 50.00f, 20.00f}, {"b", 15, 0.00f, 90.00f, 50.00f, 20.00f}, {"c", 15, 0.00f, 156.66f, 50.00f, 20.00f}}},
    {"jc_evenly_col", R"CSS(display:flex;flex-direction:column;height:200px;justify-content:space-evenly;)CSS", R"H(<div id=a style="width:50px;height:20px;"></div><div id=b style="width:50px;height:20px;"></div><div id=c style="width:50px;height:20px;"></div>)H", 300.00f, 200.00f, false, {{"a", 15, 0.00f, 35.00f, 50.00f, 20.00f}, {"b", 15, 0.00f, 90.00f, 50.00f, 20.00f}, {"c", 15, 0.00f, 145.00f, 50.00f, 20.00f}}},
    {"jc_around_wrap", R"CSS(display:flex;width:200px;justify-content:space-around;flex-wrap:wrap;)CSS", R"H(<div id=a style="width:60px;height:10px;"></div><div id=b style="width:60px;height:10px;"></div><div id=c style="width:60px;height:10px;"></div><div id=d style="width:60px;height:10px;"></div>)H", 200.00f, 20.00f, true, {{"a", 15, 3.33f, 0.00f, 60.00f, 10.00f}, {"b", 15, 70.00f, 0.00f, 60.00f, 10.00f}, {"c", 15, 136.66f, 0.00f, 60.00f, 10.00f}, {"d", 15, 70.00f, 10.00f, 60.00f, 10.00f}}},
    {"jc_evenly_wrap", R"CSS(display:flex;width:200px;justify-content:space-evenly;flex-wrap:wrap;)CSS", R"H(<div id=a style="width:60px;height:10px;"></div><div id=b style="width:60px;height:10px;"></div><div id=c style="width:60px;height:10px;"></div><div id=d style="width:60px;height:10px;"></div>)H", 200.00f, 20.00f, true, {{"a", 15, 5.00f, 0.00f, 60.00f, 10.00f}, {"b", 15, 70.00f, 0.00f, 60.00f, 10.00f}, {"c", 15, 135.00f, 0.00f, 60.00f, 10.00f}, {"d", 15, 70.00f, 10.00f, 60.00f, 10.00f}}},
    {"jc_around_automargin", R"CSS(display:flex;width:300px;justify-content:space-around;)CSS", R"H(<div id=a style="width:50px;height:10px;margin-left:auto"></div><div id=b style="width:50px;height:10px;"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 200.00f, 0.00f, 50.00f, 10.00f}, {"b", 15, 250.00f, 0.00f, 50.00f, 10.00f}}},
    {"jc_around_abspos", R"CSS(display:flex;width:300px;justify-content:space-around;position:relative;height:30px;)CSS", R"H(<div id=a style="width:50px;height:10px;"></div><div id=b style="width:50px;height:10px;"></div><div id=z style="width:40px;height:10px;position:absolute"></div>)H", 300.00f, 30.00f, true, {{"a", 15, 50.00f, 0.00f, 50.00f, 10.00f}, {"b", 15, 200.00f, 0.00f, 50.00f, 10.00f}, {"z", 15, 130.00f, 0.00f, 40.00f, 10.00f}}},
    {"jc_evenly_abspos", R"CSS(display:flex;width:300px;justify-content:space-evenly;position:relative;height:30px;)CSS", R"H(<div id=a style="width:50px;height:10px;"></div><div id=b style="width:50px;height:10px;"></div><div id=z style="width:40px;height:10px;position:absolute"></div>)H", 300.00f, 30.00f, true, {{"a", 15, 66.66f, 0.00f, 50.00f, 10.00f}, {"b", 15, 183.33f, 0.00f, 50.00f, 10.00f}, {"z", 15, 130.00f, 0.00f, 40.00f, 10.00f}}},
    {"jc_inherit", R"CSS(display:flex;width:300px;justify-content:space-around;)CSS", R"H(<div id=a style="width:50px;height:10px;"></div><div id=b style="width:50px;height:10px;"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 50.00f, 0.00f, 50.00f, 10.00f}, {"b", 15, 200.00f, 0.00f, 50.00f, 10.00f}}},
    {"ac_normal", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:normal;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 200.00f, true, {{"a", 15, 0.00f, 0.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 66.67f, 100.00f, 40.00f}, {"c", 15, 0.00f, 133.33f, 100.00f, 40.00f}}},
    {"ac_stretch", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:stretch;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 200.00f, true, {{"a", 15, 0.00f, 0.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 66.67f, 100.00f, 40.00f}, {"c", 15, 0.00f, 133.33f, 100.00f, 40.00f}}},
    {"ac_flex-start", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:flex-start;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 200.00f, true, {{"a", 15, 0.00f, 0.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 40.00f, 100.00f, 40.00f}, {"c", 15, 0.00f, 80.00f, 100.00f, 40.00f}}},
    {"ac_flex-end", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:flex-end;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 200.00f, true, {{"a", 15, 0.00f, 80.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 120.00f, 100.00f, 40.00f}, {"c", 15, 0.00f, 160.00f, 100.00f, 40.00f}}},
    {"ac_center", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:center;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 200.00f, true, {{"a", 15, 0.00f, 40.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 80.00f, 100.00f, 40.00f}, {"c", 15, 0.00f, 120.00f, 100.00f, 40.00f}}},
    {"ac_space-between", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:space-between;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 200.00f, true, {{"a", 15, 0.00f, 0.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 80.00f, 100.00f, 40.00f}, {"c", 15, 0.00f, 160.00f, 100.00f, 40.00f}}},
    {"ac_space-around", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:space-around;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 200.00f, true, {{"a", 15, 0.00f, 13.33f, 100.00f, 40.00f}, {"b", 15, 0.00f, 80.00f, 100.00f, 40.00f}, {"c", 15, 0.00f, 146.66f, 100.00f, 40.00f}}},
    {"ac_space-evenly", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:space-evenly;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 200.00f, true, {{"a", 15, 0.00f, 20.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 80.00f, 100.00f, 40.00f}, {"c", 15, 0.00f, 140.00f, 100.00f, 40.00f}}},
    {"ac_start", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:start;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 200.00f, true, {{"a", 15, 0.00f, 0.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 40.00f, 100.00f, 40.00f}, {"c", 15, 0.00f, 80.00f, 100.00f, 40.00f}}},
    {"ac_end", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:end;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 200.00f, true, {{"a", 15, 0.00f, 80.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 120.00f, 100.00f, 40.00f}, {"c", 15, 0.00f, 160.00f, 100.00f, 40.00f}}},
    {"ac_center_gap", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:center;gap:10px;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 200.00f, true, {{"a", 15, 0.00f, 30.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 80.00f, 100.00f, 40.00f}, {"c", 15, 0.00f, 130.00f, 100.00f, 40.00f}}},
    {"ac_around_over", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:100px;align-content:space-around;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 100.00f, true, {{"a", 15, 0.00f, 0.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 40.00f, 100.00f, 40.00f}, {"c", 15, 0.00f, 80.00f, 100.00f, 40.00f}}},
    {"ac_between_over", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:100px;align-content:space-between;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 100.00f, true, {{"a", 15, 0.00f, 0.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 40.00f, 100.00f, 40.00f}, {"c", 15, 0.00f, 80.00f, 100.00f, 40.00f}}},
    {"ac_center_over", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:100px;align-content:center;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 100.00f, true, {{"a", 15, 0.00f, -10.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 30.00f, 100.00f, 40.00f}, {"c", 15, 0.00f, 70.00f, 100.00f, 40.00f}}},
    {"ac_end_over", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:100px;align-content:flex-end;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div><div id=c style="width:100px;height:40px;"></div>)H", 150.00f, 100.00f, true, {{"a", 15, 0.00f, -20.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 20.00f, 100.00f, 40.00f}, {"c", 15, 0.00f, 60.00f, 100.00f, 40.00f}}},
    {"ac_nowrap_center", R"CSS(display:flex;width:150px;height:200px;align-content:center;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div>)H", 150.00f, 200.00f, true, {{"a", 15, 0.00f, 0.00f, 100.00f, 40.00f}}},
    {"ac_wrap_single_center", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:center;)CSS", R"H(<div id=a style="width:50px;height:40px;"></div>)H", 150.00f, 200.00f, true, {{"a", 15, 0.00f, 80.00f, 50.00f, 40.00f}}},
    {"ac_wrap_single_stretchchild", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:center;align-items:stretch;)CSS", R"H(<div id=a style="width:50px"></div>)H", 150.00f, 200.00f, true, {{"a", 15, 0.00f, 100.00f, 50.00f, 0.00f}}},
    {"ac_autoh", R"CSS(display:flex;flex-wrap:wrap;width:150px;align-content:center;)CSS", R"H(<div id=a style="width:100px;height:40px;"></div><div id=b style="width:100px;height:40px;"></div>)H", 150.00f, 80.00f, true, {{"a", 15, 0.00f, 0.00f, 100.00f, 40.00f}, {"b", 15, 0.00f, 40.00f, 100.00f, 40.00f}}},
    {"ac_col", R"CSS(display:flex;flex-direction:column;flex-wrap:wrap;height:100px;width:200px;align-content:center;)CSS", R"H(<div id=a style="width:40px;height:60px;"></div><div id=b style="width:40px;height:60px;"></div><div id=c style="width:40px;height:60px;"></div>)H", 200.00f, 100.00f, true, {{"a", 15, 40.00f, 0.00f, 40.00f, 60.00f}, {"b", 15, 80.00f, 0.00f, 40.00f, 60.00f}, {"c", 15, 120.00f, 0.00f, 40.00f, 60.00f}}},
    {"ac_stretchitems_center", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:center;)CSS", R"H(<div id=a style="width:100px">x</div><div id=b style="width:100px;height:40px"></div>)H", 150.00f, 200.00f, true, {{"a", 11, 0.00f, 70.00f, 100.00f, 20.00f}, {"b", 11, 0.00f, 90.00f, 100.00f, 40.00f}}},
    {"ac_baseline_center", R"CSS(display:flex;flex-wrap:wrap;width:150px;height:200px;align-content:center;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px;width:70px">A</span><span id=b style="font-size:32px;width:70px">B</span><span id=c style="font-size:12px;width:70px">C</span>)H", 150.00f, 200.00f, true, {{"a", 11, 0.00f, 92.00f, 70.00f, 16.00f}, {"b", 11, 70.00f, 78.00f, 70.00f, 32.00f}, {"c", 11, 0.00f, 110.00f, 70.00f, 12.00f}}},
    {"ov_h40", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><div id=b style="font-size:32px;overflow:hidden;height:40px">B</div>)H", 300.00f, 40.00f, true, {{"a", 3, 0.00f, 14.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 40.00f}}},
    {"ov_vis_h20", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><div id=b style="font-size:32px;height:20px">B</div>)H", 300.00f, 30.00f, true, {{"a", 3, 0.00f, 14.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 20.00f}}},
    {"ov_h30", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><div id=b style="font-size:32px;overflow:hidden;height:30px">B</div>)H", 300.00f, 30.00f, true, {{"a", 3, 0.00f, 14.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 30.00f}}},
    {"ov_x_only", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><div id=b style="font-size:32px;overflow-x:auto;height:20px">B</div>)H", 300.00f, 23.00f, true, {{"a", 3, 0.00f, 7.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 20.00f}}},
    {"cont_pick", R"CSS(line-height:1;)CSS", R"H(<span id=c style="display:inline-flex;align-items:flex-start"><span id=a style="font-size:32px">A</span><span id=b style="font-size:16px;align-self:baseline">B</span></span>)H", 300.00f, 32.00f, false, {{"c", 3, 0.00f, 0.00f, 32.02f, 32.00f}, {"a", 3, 0.00f, 0.00f, 21.34f, 32.00f}, {"b", 3, 21.34f, 0.00f, 10.67f, 16.00f}}},
    {"cont_pick2", R"CSS(line-height:1;)CSS", R"H(<span id=c style="display:inline-flex;align-items:flex-start"><span id=a style="font-size:32px">A</span><span id=b style="font-size:16px;align-self:baseline">B</span><span id=d style="font-size:24px;align-self:baseline">D</span></span>)H", 300.00f, 32.00f, false, {{"c", 3, 0.00f, 0.00f, 49.36f, 32.00f}, {"a", 3, 0.00f, 0.00f, 21.34f, 32.00f}, {"b", 3, 21.34f, 7.00f, 10.67f, 16.00f}, {"d", 3, 32.02f, 0.00f, 17.34f, 24.00f}}},
    {"cont_nopick", R"CSS(line-height:1;)CSS", R"H(<span id=c style="display:inline-flex;align-items:flex-start"><span id=a style="font-size:32px">A</span><span id=b style="font-size:16px">B</span></span>)H", 300.00f, 32.00f, false, {{"c", 3, 0.00f, 0.00f, 32.02f, 32.00f}, {"a", 3, 0.00f, 0.00f, 21.34f, 32.00f}, {"b", 3, 21.34f, 0.00f, 10.67f, 16.00f}}},
    {"blk_cont_pick", R"CSS(line-height:1;)CSS", R"H(<span id=c style="display:inline-flex;align-items:baseline"><span id=a style="font-size:32px;align-self:flex-end">A</span><span id=b style="font-size:16px;">B</span></span> x)H", 300.00f, 32.00f, false, {{"c", 3, 0.00f, 0.00f, 32.02f, 32.00f}, {"a", 3, 0.00f, 0.00f, 21.34f, 32.00f}, {"b", 3, 21.34f, 0.00f, 10.67f, 16.00f}}},
    {"order_bl", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px;order:2">A</span><span id=b style="font-size:32px">B</span>)H", 300.00f, 32.00f, true, {{"a", 3, 21.34f, 14.00f, 10.67f, 16.00f}, {"b", 3, 0.00f, 0.00f, 21.34f, 32.00f}}},
    {"rel_bl", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px;position:relative;top:5px">A</span><span id=b style="font-size:32px">B</span>)H", 300.00f, 32.00f, true, {{"a", 3, 0.00f, 19.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 32.00f}}},
    {"minh_bl", R"CSS(display:flex;width:300px;align-items:baseline;min-height:60px;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><span id=b style="font-size:32px">B</span>)H", 300.00f, 60.00f, true, {{"a", 3, 0.00f, 14.00f, 10.67f, 16.00f}, {"b", 3, 10.67f, 0.00f, 21.34f, 32.00f}}},
    {"pad_cont", R"CSS(display:flex;width:300px;align-items:baseline;padding:10px;border:2px solid;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><span id=b style="font-size:32px">B</span>)H", 324.00f, 56.00f, true, {{"a", 3, 12.00f, 26.00f, 10.67f, 16.00f}, {"b", 3, 22.67f, 12.00f, 21.34f, 32.00f}}},
    {"bl_img_like", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><div id=b style="display:inline-block;width:20px;height:20px"></div>)H", 300.00f, 23.00f, true, {{"a", 3, 0.00f, 7.00f, 10.67f, 16.00f}, {"b", 11, 10.67f, 0.00f, 20.00f, 20.00f}}},
    {"jc_around_pct", R"CSS(display:flex;width:300px;justify-content:space-around;width:300px;)CSS", R"H(<div id=a style="width:20%;height:10px"></div><div id=b style="width:20%;height:10px"></div>)H", 300.00f, 10.00f, true, {{"a", 15, 45.00f, 0.00f, 60.00f, 10.00f}, {"b", 15, 195.00f, 0.00f, 60.00f, 10.00f}}},
    {"jc_around_text", R"CSS(display:flex;width:300px;justify-content:space-around;line-height:1;)CSS", R"H(<span id=a style="font-size:16px">A</span><span id=b style="font-size:16px">B</span>)H", 300.00f, 16.00f, true, {{"a", 3, 69.66f, 0.00f, 10.67f, 16.00f}, {"b", 3, 219.66f, 0.00f, 10.67f, 16.00f}}},
    {"cont_pick_t", R"CSS(line-height:1;font-size:16px;)CSS", R"H(<span id=t>t</span><span id=c style="display:inline-flex;align-items:flex-start"><span id=a style="font-size:32px">A</span><span id=b style="font-size:16px;align-self:baseline">B</span></span>)H", 300.00f, 32.00f, false, {{"c", 3, 4.45f, 0.00f, 32.02f, 32.00f}, {"a", 3, 4.45f, 0.00f, 21.34f, 32.00f}, {"b", 3, 25.80f, 0.00f, 10.67f, 16.00f}}},
    {"cont_nopick_t", R"CSS(line-height:1;font-size:16px;)CSS", R"H(<span id=t>t</span><span id=c style="display:inline-flex;align-items:flex-start"><span id=a style="font-size:32px">A</span><span id=b style="font-size:16px">B</span></span>)H", 300.00f, 32.00f, false, {{"c", 3, 4.45f, 0.00f, 32.02f, 32.00f}, {"a", 3, 4.45f, 0.00f, 21.34f, 32.00f}, {"b", 3, 25.80f, 0.00f, 10.67f, 16.00f}}},
    {"cont_pick2_t", R"CSS(line-height:1;font-size:16px;)CSS", R"H(<span id=t>t</span><span id=c style="display:inline-flex;align-items:flex-start"><span id=a style="font-size:32px">A</span><span id=b style="font-size:16px;align-self:baseline">B</span><span id=d style="font-size:24px;align-self:baseline">D</span></span>)H", 300.00f, 32.00f, false, {{"c", 3, 4.45f, 0.00f, 49.36f, 32.00f}, {"a", 3, 4.45f, 0.00f, 21.34f, 32.00f}, {"b", 3, 25.80f, 7.00f, 10.67f, 16.00f}, {"d", 3, 36.47f, 0.00f, 17.34f, 24.00f}}},
    {"cont_allbl_t", R"CSS(line-height:1;font-size:16px;)CSS", R"H(<span id=t>t</span><span id=c style="display:inline-flex;align-items:baseline"><span id=a style="font-size:16px">A</span><span id=b style="font-size:32px">B</span></span>)H", 300.00f, 32.00f, false, {{"c", 3, 4.45f, 0.00f, 32.02f, 32.00f}, {"a", 3, 4.45f, 14.00f, 10.67f, 16.00f}, {"b", 3, 15.12f, 0.00f, 21.34f, 32.00f}}},
    {"txt_item", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;font-size:16px;)CSS", R"H(Hello<span id=b style="font-size:32px">B</span><span id=c style="font-size:12px">C</span>)H", 300.00f, 32.00f, true, {{"b", 3, 36.47f, 0.00f, 21.34f, 32.00f}, {"c", 3, 57.81f, 17.00f, 8.67f, 12.00f}}},
    {"txt_item_inner", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;font-size:16px;)CSS", R"H(<span id=a>Hello</span><span id=b style="font-size:32px">B</span>)H", 300.00f, 32.00f, true, {{"a", 3, 0.00f, 14.00f, 36.47f, 16.00f}, {"b", 3, 36.47f, 0.00f, 21.34f, 32.00f}}},
    {"jc_txt", R"CSS(display:flex;width:300px;justify-content:space-around;font-size:16px;)CSS", R"H(<span id=a>Hello</span><span id=b>World</span>)H", 300.00f, 20.00f, true, {{"a", 3, 55.50f, 0.00f, 36.47f, 20.00f}, {"b", 3, 202.98f, 0.00f, 41.50f, 20.00f}}},
    {"bl_multiline2", R"CSS(display:flex;width:300px;align-items:baseline;line-height:1;)CSS", R"H(<div id=a style="font-size:16px;width:20px">AA BB CC</div><div id=b style="font-size:32px;width:40px">B C</div>)H", 300.00f, 64.00f, true, {{"a", 11, 0.00f, 14.00f, 20.00f, 48.00f}, {"b", 11, 20.00f, 0.00f, 40.00f, 64.00f}}},
    {"cont_wrapl2_t", R"CSS(line-height:1;font-size:16px;)CSS", R"H(<span id=t>t</span><span id=c style="display:inline-flex;flex-wrap:wrap;width:60px;align-items:flex-start"><span id=a style="font-size:32px;width:60px">A</span><span id=b style="font-size:16px;align-self:baseline;width:60px">B</span></span>)H", 300.00f, 48.00f, false, {{"c", 11, 4.45f, 0.00f, 60.00f, 48.00f}, {"a", 11, 4.45f, 0.00f, 60.00f, 32.00f}, {"b", 11, 4.45f, 32.00f, 60.00f, 16.00f}}},
    {"cont_wrapl1_t", R"CSS(line-height:1;font-size:16px;)CSS", R"H(<span id=t>t</span><span id=c style="display:inline-flex;flex-wrap:wrap;width:60px;align-items:flex-start"><span id=a style="font-size:32px;width:60px">A</span><span id=b style="font-size:16px;width:60px">B</span></span>)H", 300.00f, 48.00f, false, {{"c", 11, 4.45f, 0.00f, 60.00f, 48.00f}, {"a", 11, 4.45f, 0.00f, 60.00f, 32.00f}, {"b", 11, 4.45f, 32.00f, 60.00f, 16.00f}}},
    {"cont_col_t", R"CSS(line-height:1;font-size:16px;)CSS", R"H(<span id=t>t</span><span id=c style="display:inline-flex;flex-direction:column;align-items:flex-start"><span id=a style="font-size:32px">A</span><span id=b style="font-size:16px;align-self:baseline">B</span></span>)H", 300.00f, 48.00f, false, {{"c", 3, 4.45f, 0.00f, 21.34f, 48.00f}, {"a", 3, 4.45f, 0.00f, 21.34f, 32.00f}, {"b", 3, 4.45f, 32.00f, 10.67f, 16.00f}}},
    {"ov_atom_t", R"CSS(line-height:1;font-size:16px;)CSS", R"H(<span id=t>t</span><span id=c style="display:inline-flex;overflow:hidden;height:10px;align-items:baseline"><span id=a style="font-size:32px">A</span></span>)H", 300.00f, 16.00f, false, {{"c", 3, 4.45f, 3.00f, 21.34f, 10.00f}, {"a", 3, 4.45f, 3.00f, 21.34f, 32.00f}}},
    {"ov_atom_big_t", R"CSS(line-height:1;font-size:16px;)CSS", R"H(<span id=t>t</span><span id=c style="display:inline-flex;overflow:hidden;height:60px;align-items:baseline"><span id=a style="font-size:32px">A</span></span>)H", 300.00f, 60.00f, false, {{"c", 3, 4.45f, 0.00f, 21.34f, 60.00f}, {"a", 3, 4.45f, 0.00f, 21.34f, 32.00f}}},
};

static void run_row(const row& r) {
    fixture f(std::string("#p{") + r.css + "}", r.html, true);
    const std::string tag = r.name;
    check(f.r("p").height, r.ph, tag + " #p height", .01f);
    if (r.check_pw) check(f.r("p").width, r.pw, tag + " #p width", .01f);
    for (const auto& c : r.checks) {
        const auto b = f.r(c.id);
        if (c.mask & kX) check(b.x - f.r("p").x, c.x, tag + " #" + c.id + " x");
        if (c.mask & kY) check(b.y - f.r("p").y, c.y, tag + " #" + c.id + " y");
        if (c.mask & kW) check(b.width, c.w, tag + " #" + c.id + " width");
        if (c.mask & kH) check(b.height, c.h, tag + " #" + c.id + " height");
    }
}

// ---- computed values ---------------------------------------------------------------------------------------------
struct page {
    aether_doc_t doc{}; aether_style_runtime_t rt{};
    aether_style_environment_t env{800, 600, 1, 16, 0, 0, 0};
    std::map<std::string, aether_computed_style_t> styles;
    explicit page(const std::string& html, const std::string& author) {
        aether_doc_create(&doc); aether_doc_parse_html(doc, html.c_str());
        aether_style_runtime_create(nullptr, &env, nullptr, nullptr, &rt);
        int64_t sh{}; int32_t rules{};
        aether_style_runtime_add_stylesheet(rt, author.c_str(), 2, "author", &sh, &rules);
        aether_style_transaction_t tx{}; aether_style_runtime_prepare_revision(rt, aether_doc_get_document_element(doc), &env, &tx);
        aether_style_revision_t rev{}; aether_style_runtime_commit_revision(rt, tx, &rev); aether_style_transaction_destroy(tx);
        for (int k = 0; k < aether_style_revision_style_count(rev); ++k) {
            aether_node_t n{}; aether_computed_style_handle_t h{}; uint32_t im{};
            aether_style_revision_get_style(rev, k, &n, &h, &im);
            if (aether_node_get_type(n) == AETHER_NODE_ELEMENT) {
                char* id = aether_element_get_attribute(n, "id");
                if (id && *id) { aether_computed_style_t s{}; aether_computed_style_copy(h, &s); styles[id] = s; }
            }
            aether_computed_style_handle_destroy(h);
        }
    }
    ~page() { for (auto& kv : styles) aether_computed_style_free(&kv.second); aether_style_runtime_destroy(rt); aether_doc_destroy(doc); }
    const aether_computed_style_t& s(const char* id) { return styles.at(id); }
};

static void style_checks() {
    require_true(AETHER_JUSTIFY_SPACE_AROUND == 6 && AETHER_JUSTIFY_SPACE_EVENLY == 7, "justify enum values 6/7 (appended in ABI 0.45)");
    require_true(AETHER_ALIGN_BASELINE == 4 && AETHER_ALIGN_SELF_BASELINE == 4, "baseline enum value 4 (appended in ABI 0.45)");
    require_true(AETHER_JUSTIFY_LOGICAL_END == 5 && AETHER_ALIGN_END == 3, "pre-0.45 values unchanged");
    require_true(AETHER_ABI_VERSION_MINOR >= 45, "ABI minor >= 45");
    page p("<div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e></div><div id=f><div id=g></div></div><div id=h></div><div id=i></div><div id=j></div>",
        "#a{justify-content:space-around;align-items:baseline;align-self:baseline}"
        "#b{justify-content:space-evenly;align-items:first baseline;align-self:first baseline}"
        "#c{align-items:last baseline;align-self:last baseline;justify-content:safe center}"
        "#d{place-content:space-around}"
        "#e{align-content:baseline;justify-content:baseline}"
        "#f{justify-content:space-around} #g{justify-content:inherit}"
        "#h{align-items:BASELINE}"
        "#i{place-items:baseline;place-self:baseline}"
        "#j{justify-content:space-evenly;justify-content:bogus}");
    require_true(p.s("a").justify_content == AETHER_JUSTIFY_SPACE_AROUND, "justify-content:space-around flat value");
    require_true(p.s("b").justify_content == AETHER_JUSTIFY_SPACE_EVENLY, "justify-content:space-evenly flat value");
    require_true(p.s("a").align_items == AETHER_ALIGN_BASELINE && p.s("a").align_self == AETHER_ALIGN_SELF_BASELINE, "baseline flat values");
    require_true(p.s("b").align_items == AETHER_ALIGN_BASELINE && p.s("b").align_self == AETHER_ALIGN_SELF_BASELINE, "first baseline flat values");
    require_true(p.s("c").align_items == AETHER_ALIGN_STRETCH && p.s("c").align_self == AETHER_ALIGN_SELF_AUTO, "last baseline dropped (initial values)");
    require_true(p.s("c").justify_content == AETHER_JUSTIFY_FLEX_START, "safe center dropped");
    require_true(p.s("d").justify_content == AETHER_JUSTIFY_SPACE_AROUND, "place-content:space-around sets justify-content");
    require_true(p.s("e").justify_content == AETHER_JUSTIFY_FLEX_START, "baseline is not a content distribution value");
    require_true(p.s("g").justify_content == AETHER_JUSTIFY_SPACE_AROUND, "justify-content:inherit keeps space-around");
    require_true(p.s("h").align_items == AETHER_ALIGN_BASELINE, "keyword is case-insensitive");
    require_true(p.s("i").align_items == AETHER_ALIGN_BASELINE && p.s("i").align_self == AETHER_ALIGN_SELF_BASELINE, "place-items/place-self:baseline");
    require_true(p.s("j").justify_content == AETHER_JUSTIFY_SPACE_EVENLY, "invalid later declaration dropped");
}

int main() {
    for (const auto& r : kRows) run_row(r);

    // Gate: without the host opt-in (Chrome line metrics) baseline alignment stays start, like before ABI 0.45.
    {
        fixture f("#p{display:flex;width:300px;align-items:baseline;line-height:1}",
            "<span id=a style='font-size:16px'>A</span><span id=b style='font-size:32px'>B</span>", false);
        check(f.top("a"), 0.f, "gate off: a at the line start"); check(f.top("b"), 0.f, "gate off: b at the line start");
    }
    // Unsupported spellings never fail layout; `last baseline` is dropped, so the items stretch (initial align-items).
    {
        fixture f("#p{display:flex;width:300px;align-items:last baseline;justify-content:safe center;align-content:baseline;line-height:1}",
            "<span id=a style='font-size:16px'>A</span><span id=b style='font-size:32px'>B</span>", true);
        check(f.top("a"), 0.f, "last baseline dropped: a y"); check(f.r("a").height, 32.f, "last baseline dropped: a stretched");
    }
    // Grid keeps degrading baseline to start (grid baseline alignment is out of scope).
    {
        fixture f("#p{display:grid;grid-template-columns:50px 50px;width:300px;align-items:baseline;line-height:1}",
            "<span id=a style='font-size:16px'>A</span><span id=b style='font-size:32px'>B</span>", true);
        check(f.top("a"), 0.f, "grid baseline degrades to start: a y"); check(f.top("b"), 0.f, "grid baseline degrades to start: b y");
    }
    // Vertical writing mode rows are not baseline aligned (start).
    {
        fixture f("#p{display:flex;writing-mode:vertical-rl;height:300px;align-items:baseline;line-height:1}",
            "<span id=a style='font-size:16px'>A</span><span id=b style='font-size:32px'>B</span>", true);
        check(f.left("a") + f.r("a").width, f.left("b") + f.r("b").width, "vertical-rl: items share the cross start edge");
    }
    // The grid shadow of justify-content/align-content is untouched (grid rows pin it in test_grid_layout).
    {
        fixture f("#p{display:grid;width:300px;grid-template-columns:repeat(3,50px);justify-content:space-around}",
            "<div id=a style='height:10px'></div><div id=b style='height:10px'></div><div id=c style='height:10px'></div>", true);
        check(f.left("a"), 25.f, "grid space-around a"); check(f.left("b"), 125.f, "grid space-around b"); check(f.left("c"), 225.f, "grid space-around c");
    }

    style_checks();
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("flex-baseline PASS");
    return 0;
}
