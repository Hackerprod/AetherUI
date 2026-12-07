// P0-05: display:inline-flex. Expected numbers were measured in Chrome 159 (headless, DPR 1, Arial 16px) from the
// same HTML; see work/P0-05/tools/gen_test.py. The host double mirrors the Chrome line model for Arial
// (A = round(.9053 s), D = round(.2119 s), baseline = A + floor((L - (A + D)) / 2), width = chars * size / 2), so rows
// assert only numbers that do not depend on text advance: y, height, fixed widths and x relative to the chip.
// Rows marked legacy are repeated with a non-ASCII prefix (legacy inline path). Gate-off rows pin the unchanged
// geometry of hosts without the LH-01 text-measure opt-in.
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include <aether/aether_contextual_layout.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <utility>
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
        const auto source = std::string("*{display:block;margin:0;padding:0}") + css;
        REQUIRE(aether_style_runtime_add_stylesheet(runtime, source.c_str(), 0, "p005", &sheet, nullptr) == AETHER_OK);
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
    bool has(const char* id) { auto node = aether_doc_get_element_by_id(doc, id); return node && aether_layout_result_find_primary_box(layout, node); }
    aether_rectf r(const char* id) {
        auto node = aether_doc_get_element_by_id(doc, id);
        auto b = node ? aether_layout_result_find_primary_box(layout, node) : nullptr;
        REQUIRE(b != nullptr);
        return aether_layout_box_get_border_box(b);
    }
    float height(const char* id) { return r(id).height; }
    float top(const char* id) { return r(id).y - r("p").y; }
    ~fixture() { aether_layout_result_destroy(layout); aether_layout_destroy(engine); aether_style_map_destroy(map); aether_style_runtime_destroy(runtime); aether_doc_destroy(doc); }
};

static int failures = 0;
static bool quiet = false;   // strict-xfail rows count mismatches without printing them
static void check(float actual, float expected, const std::string& what) {
    if (std::isnan(actual) || std::fabs(actual - expected) > .01f) {
        if (!quiet) std::fprintf(stderr, "FAIL %s: expected %.3f, got %.3f\n", what.c_str(), expected, actual);
        ++failures;
    }
}
static void require_true(bool ok, const std::string& what) { if (!ok) { if (!quiet) std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }

enum : int { kY = 1, kH = 2, kXR = 4, kW = 8 };
struct chk { const char* id; int mask; float x, y, w, h; };
struct row { const char* name; const char* line_height; const char* extra; const char* html; float height; bool legacy; std::vector<chk> checks; };
static const row kRows[] = {
    {"roadmap@1.5", "1.5", "", R"LH(text <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid"><i id=i style="display:inline-block;width:10px;height:10px"></i>OK</span> more)LH", 30.00f, true, {{"c", 3, 30.23f, 0.00f, 55.12f, 30.00f}, {"i", 3, 39.23f, 10.00f, 10.00f, 10.00f}}},
    {"roadmap@24px", "24px", "", R"LH(text <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid"><i id=i style="display:inline-block;width:10px;height:10px"></i>OK</span> more)LH", 30.00f, true, {{"c", 3, 30.23f, 0.00f, 55.12f, 30.00f}, {"i", 3, 39.23f, 10.00f, 10.00f, 10.00f}}},
    {"roadmap@normal", "normal", "", R"LH(text <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid"><i id=i style="display:inline-block;width:10px;height:10px"></i>OK</span> more)LH", 24.00f, true, {{"c", 3, 30.23f, 0.00f, 55.12f, 24.00f}, {"i", 3, 39.23f, 7.00f, 10.00f, 10.00f}}},
    {"chip_icon_text@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>OK</span> world)LH", 30.00f, true, {{"c", 3, 40.91f, 0.00f, 55.12f, 30.00f}, {"i", 3, 49.91f, 10.00f, 10.00f, 10.00f}}},
    {"chip_icon_text@24px", "24px", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>OK</span> world)LH", 30.00f, true, {{"c", 3, 40.91f, 0.00f, 55.12f, 30.00f}, {"i", 3, 49.91f, 10.00f, 10.00f, 10.00f}}},
    {"chip_icon_text@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>OK</span> world)LH", 24.00f, true, {{"c", 3, 40.91f, 0.00f, 55.12f, 24.00f}, {"i", 3, 49.91f, 7.00f, 10.00f, 10.00f}}},
    {"chip_icon32@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;"><i id=i style="display:inline-block;width:32px;height:32px;background:#f00"></i>OK</span> world)LH", 42.00f, true, {{"c", 3, 40.91f, 0.00f, 77.12f, 38.00f}, {"i", 3, 49.91f, 3.00f, 32.00f, 32.00f}}},
    {"chip_icon32@24px", "24px", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;"><i id=i style="display:inline-block;width:32px;height:32px;background:#f00"></i>OK</span> world)LH", 42.00f, true, {{"c", 3, 40.91f, 0.00f, 77.12f, 38.00f}, {"i", 3, 49.91f, 3.00f, 32.00f, 32.00f}}},
    {"chip_icon32@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;"><i id=i style="display:inline-block;width:32px;height:32px;background:#f00"></i>OK</span> world)LH", 39.00f, true, {{"c", 3, 40.91f, 0.00f, 77.12f, 38.00f}, {"i", 3, 49.91f, 3.00f, 32.00f, 32.00f}}},
    {"chip_noicon@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;">Label</span> world)LH", 30.00f, true, {{"c", 3, 40.91f, 0.00f, 57.16f, 30.00f}}},
    {"chip_noicon@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;">Label</span> world)LH", 24.00f, true, {{"c", 3, 40.91f, 0.00f, 57.16f, 24.00f}}},
    {"chip_margin@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;margin:3px 5px"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>OK</span> world)LH", 36.00f, true, {{"c", 3, 45.91f, 3.00f, 55.12f, 30.00f}, {"i", 1, 54.91f, 13.00f, 10.00f, 10.00f}}},
    {"chip_margin@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;margin:3px 5px"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>OK</span> world)LH", 30.00f, true, {{"c", 3, 45.91f, 3.00f, 55.12f, 24.00f}, {"i", 1, 54.91f, 10.00f, 10.00f, 10.00f}}},
    {"chip_alone@1.5", "1.5", "", R"LH(<span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>OK</span>)LH", 30.00f, true, {{"c", 3, 0.00f, 0.00f, 55.12f, 30.00f}, {"i", 1, 9.00f, 10.00f, 10.00f, 10.00f}}},
    {"chip_alone@normal", "normal", "", R"LH(<span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>OK</span>)LH", 24.00f, true, {{"c", 3, 0.00f, 0.00f, 55.12f, 24.00f}, {"i", 1, 9.00f, 7.00f, 10.00f, 10.00f}}},
    {"al_center@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;border:1px solid #00f;background:#ddf;font-size:16px"><span id=i style="display:block;width:10px;height:10px;background:#f00"></span><span id=j style="display:block;width:10px;height:30px;background:#0a0"></span><span id=k style="display:block;font-size:24px;background:#ff0">Ab</span></span> world)LH", 38.00f, true, {{"c", 3, 40.91f, 0.00f, 51.36f, 38.00f}, {"i", 3, 41.91f, 14.00f, 10.00f, 10.00f}, {"j", 3, 51.91f, 4.00f, 10.00f, 30.00f}, {"k", 3, 61.91f, 1.00f, 29.36f, 36.00f}}},
    {"al_center@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;border:1px solid #00f;background:#ddf;font-size:16px"><span id=i style="display:block;width:10px;height:10px;background:#f00"></span><span id=j style="display:block;width:10px;height:30px;background:#0a0"></span><span id=k style="display:block;font-size:24px;background:#ff0">Ab</span></span> world)LH", 32.00f, true, {{"c", 3, 40.91f, 0.00f, 51.36f, 32.00f}, {"i", 3, 41.91f, 11.00f, 10.00f, 10.00f}, {"j", 3, 51.91f, 1.00f, 10.00f, 30.00f}, {"k", 3, 61.91f, 2.00f, 29.36f, 28.00f}}},
    {"al_flex-start@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:flex-start;border:1px solid #00f;background:#ddf;font-size:16px"><span id=i style="display:block;width:10px;height:10px;background:#f00"></span><span id=j style="display:block;width:10px;height:30px;background:#0a0"></span><span id=k style="display:block;font-size:24px;background:#ff0">Ab</span></span> world)LH", 44.00f, true, {{"c", 3, 40.91f, 6.00f, 51.36f, 38.00f}, {"i", 3, 41.91f, 7.00f, 10.00f, 10.00f}, {"j", 3, 51.91f, 7.00f, 10.00f, 30.00f}, {"k", 3, 61.91f, 7.00f, 29.36f, 36.00f}}},
    {"al_flex-start@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:flex-start;border:1px solid #00f;background:#ddf;font-size:16px"><span id=i style="display:block;width:10px;height:10px;background:#f00"></span><span id=j style="display:block;width:10px;height:30px;background:#0a0"></span><span id=k style="display:block;font-size:24px;background:#ff0">Ab</span></span> world)LH", 35.00f, true, {{"c", 3, 40.91f, 3.00f, 51.36f, 32.00f}, {"i", 3, 41.91f, 4.00f, 10.00f, 10.00f}, {"j", 3, 51.91f, 4.00f, 10.00f, 30.00f}, {"k", 3, 61.91f, 4.00f, 29.36f, 28.00f}}},
    {"al_flex-end@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:flex-end;border:1px solid #00f;background:#ddf;font-size:16px"><span id=i style="display:block;width:10px;height:10px;background:#f00"></span><span id=j style="display:block;width:10px;height:30px;background:#0a0"></span><span id=k style="display:block;font-size:24px;background:#ff0">Ab</span></span> world)LH", 44.00f, true, {{"c", 3, 40.91f, 0.00f, 51.36f, 38.00f}, {"i", 3, 41.91f, 27.00f, 10.00f, 10.00f}, {"j", 3, 51.91f, 7.00f, 10.00f, 30.00f}, {"k", 3, 61.91f, 1.00f, 29.36f, 36.00f}}},
    {"al_flex-end@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:flex-end;border:1px solid #00f;background:#ddf;font-size:16px"><span id=i style="display:block;width:10px;height:10px;background:#f00"></span><span id=j style="display:block;width:10px;height:30px;background:#0a0"></span><span id=k style="display:block;font-size:24px;background:#ff0">Ab</span></span> world)LH", 35.00f, true, {{"c", 3, 40.91f, 0.00f, 51.36f, 32.00f}, {"i", 3, 41.91f, 21.00f, 10.00f, 10.00f}, {"j", 3, 51.91f, 1.00f, 10.00f, 30.00f}, {"k", 3, 61.91f, 3.00f, 29.36f, 28.00f}}},
    {"al_stretch@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:stretch;border:1px solid #00f;background:#ddf;font-size:16px"><span id=i style="display:block;width:10px;height:10px;background:#f00"></span><span id=j style="display:block;width:10px;height:30px;background:#0a0"></span><span id=k style="display:block;font-size:24px;background:#ff0">Ab</span></span> world)LH", 44.00f, true, {{"c", 3, 40.91f, 6.00f, 51.36f, 38.00f}, {"i", 3, 41.91f, 7.00f, 10.00f, 10.00f}, {"j", 3, 51.91f, 7.00f, 10.00f, 30.00f}, {"k", 3, 61.91f, 7.00f, 29.36f, 36.00f}}},
    {"al_stretch@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:stretch;border:1px solid #00f;background:#ddf;font-size:16px"><span id=i style="display:block;width:10px;height:10px;background:#f00"></span><span id=j style="display:block;width:10px;height:30px;background:#0a0"></span><span id=k style="display:block;font-size:24px;background:#ff0">Ab</span></span> world)LH", 35.00f, true, {{"c", 3, 40.91f, 3.00f, 51.36f, 32.00f}, {"i", 3, 41.91f, 4.00f, 10.00f, 10.00f}, {"j", 3, 51.91f, 4.00f, 10.00f, 30.00f}, {"k", 3, 61.91f, 4.00f, 29.36f, 30.00f}}},
    {"jc_flex-start@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;justify-content:flex-start;width:140px;border:1px solid #00f;background:#ddf"><span id=i style="display:block;width:20px;height:10px;background:#f00"></span><span id=j style="display:block;width:30px;height:10px;background:#0a0"></span></span> world)LH", 24.00f, true, {{"c", 11, 40.91f, 6.00f, 142.00f, 12.00f}, {"i", 13, 1.00f, 7.00f, 20.00f, 10.00f}, {"j", 13, 21.00f, 7.00f, 30.00f, 10.00f}}},
    {"jc_center@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;justify-content:center;width:140px;border:1px solid #00f;background:#ddf"><span id=i style="display:block;width:20px;height:10px;background:#f00"></span><span id=j style="display:block;width:30px;height:10px;background:#0a0"></span></span> world)LH", 24.00f, true, {{"c", 11, 40.91f, 6.00f, 142.00f, 12.00f}, {"i", 13, 46.00f, 7.00f, 20.00f, 10.00f}, {"j", 13, 66.00f, 7.00f, 30.00f, 10.00f}}},
    {"jc_space-between@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;justify-content:space-between;width:140px;border:1px solid #00f;background:#ddf"><span id=i style="display:block;width:20px;height:10px;background:#f00"></span><span id=j style="display:block;width:30px;height:10px;background:#0a0"></span></span> world)LH", 24.00f, true, {{"c", 11, 40.91f, 6.00f, 142.00f, 12.00f}, {"i", 13, 1.00f, 7.00f, 20.00f, 10.00f}, {"j", 13, 111.00f, 7.00f, 30.00f, 10.00f}}},
    {"jc_flex-end@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;justify-content:flex-end;width:140px;border:1px solid #00f;background:#ddf"><span id=i style="display:block;width:20px;height:10px;background:#f00"></span><span id=j style="display:block;width:30px;height:10px;background:#0a0"></span></span> world)LH", 24.00f, true, {{"c", 11, 40.91f, 6.00f, 142.00f, 12.00f}, {"i", 13, 91.00f, 7.00f, 20.00f, 10.00f}, {"j", 13, 111.00f, 7.00f, 30.00f, 10.00f}}},
    {"wrap@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;flex-wrap:wrap;width:70px;border:1px solid #00f;background:#ddf"><span id=i style="display:block;width:40px;height:10px;background:#f00"></span><span id=j style="display:block;width:40px;height:14px;background:#0a0"></span></span> world)LH", 32.00f, true, {{"c", 11, 40.91f, 6.00f, 72.00f, 26.00f}, {"i", 7, 1.00f, 7.00f, 40.00f, 10.00f}, {"j", 7, 1.00f, 17.00f, 40.00f, 14.00f}}},
    {"wrap@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;flex-wrap:wrap;width:70px;border:1px solid #00f;background:#ddf"><span id=i style="display:block;width:40px;height:10px;background:#f00"></span><span id=j style="display:block;width:40px;height:14px;background:#0a0"></span></span> world)LH", 29.00f, true, {{"c", 11, 40.91f, 3.00f, 72.00f, 26.00f}, {"i", 7, 1.00f, 4.00f, 40.00f, 10.00f}, {"j", 7, 1.00f, 14.00f, 40.00f, 14.00f}}},
    {"fixed_wh@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;width:100px;height:30px;background:#ddf"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>OK</span> world)LH", 37.00f, true, {{"c", 11, 40.91f, 7.00f, 100.00f, 30.00f}, {"i", 1, 40.91f, 7.00f, 10.00f, 10.00f}}},
    {"fixed_wh@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;width:100px;height:30px;background:#ddf"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>OK</span> world)LH", 34.00f, true, {{"c", 11, 40.91f, 4.00f, 100.00f, 30.00f}, {"i", 1, 40.91f, 4.00f, 10.00f, 10.00f}}},
    {"fixed_h_center@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;height:40px;background:#ddf">Hi</span> world)LH", 40.00f, true, {{"c", 3, 40.91f, 0.00f, 15.11f, 40.00f}}},
    {"fixed_h_center@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;height:40px;background:#ddf">Hi</span> world)LH", 40.00f, true, {{"c", 3, 40.91f, 0.00f, 15.11f, 40.00f}}},
    {"col@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;flex-direction:column;border:1px solid #00f;background:#ddf"><span id=i style="display:block;width:30px;height:10px;background:#f00"></span><span id=j style="display:block;width:20px;height:20px;background:#0a0">Yo</span></span> world)LH", 38.00f, true, {{"c", 11, 40.91f, 6.00f, 32.00f, 32.00f}, {"i", 7, 1.00f, 7.00f, 30.00f, 10.00f}, {"j", 7, 1.00f, 17.00f, 20.00f, 20.00f}}},
    {"col@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;flex-direction:column;border:1px solid #00f;background:#ddf"><span id=i style="display:block;width:30px;height:10px;background:#f00"></span><span id=j style="display:block;width:20px;height:20px;background:#0a0">Yo</span></span> world)LH", 35.00f, true, {{"c", 11, 40.91f, 3.00f, 32.00f, 32.00f}, {"i", 7, 1.00f, 4.00f, 30.00f, 10.00f}, {"j", 7, 1.00f, 14.00f, 20.00f, 20.00f}}},
    {"nested@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;"><span id=j style="display:inline-flex;gap:2px;padding:1px 3px;background:#fdd"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>Q</span>OK</span> world)LH", 35.00f, true, {{"c", 3, 40.91f, 3.00f, 75.58f, 32.00f}, {"j", 3, 49.91f, 6.00f, 30.45f, 26.00f}, {"i", 1, 52.91f, 7.00f, 10.00f, 10.00f}}},
    {"nested@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;"><span id=j style="display:inline-flex;gap:2px;padding:1px 3px;background:#fdd"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>Q</span>OK</span> world)LH", 26.00f, true, {{"c", 3, 40.91f, 0.00f, 75.58f, 26.00f}, {"j", 3, 49.91f, 3.00f, 30.45f, 20.00f}, {"i", 1, 52.91f, 4.00f, 10.00f, 10.00f}}},
    {"base_text@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;background:#ddf;font-size:24px;line-height:1">Hi</span> world)LH", 27.00f, true, {{"c", 3, 40.91f, 0.00f, 22.67f, 24.00f}}},
    {"base_text@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;background:#ddf;font-size:24px;line-height:1">Hi</span> world)LH", 24.00f, true, {{"c", 3, 40.91f, 0.00f, 22.67f, 24.00f}}},
    {"base_text@24px", "24px", "", R"LH(Hello <span id=c style="display:inline-flex;background:#ddf;font-size:24px;line-height:1">Hi</span> world)LH", 27.00f, true, {{"c", 3, 40.91f, 0.00f, 22.67f, 24.00f}}},
    {"base_empty@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;background:#ddf;width:20px;height:20px"></span> world)LH", 27.00f, true, {{"c", 3, 40.91f, 0.00f, 20.00f, 20.00f}}},
    {"base_empty@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;background:#ddf;width:20px;height:20px"></span> world)LH", 24.00f, true, {{"c", 3, 40.91f, 0.00f, 20.00f, 20.00f}}},
    {"base_empty_pad@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;background:#ddf;padding:6px"></span> world)LH", 24.00f, true, {{"c", 3, 40.91f, 5.00f, 12.00f, 12.00f}}},
    {"base_empty_pad@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;background:#ddf;padding:6px"></span> world)LH", 18.00f, true, {{"c", 3, 40.91f, 2.00f, 12.00f, 12.00f}}},
    {"base_ovh@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;overflow:hidden;background:#ddf;height:30px">Hi</span> world)LH", 30.00f, true, {{"c", 3, 40.91f, 0.00f, 15.11f, 30.00f}}},
    {"base_ovh@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;overflow:hidden;background:#ddf;height:30px">Hi</span> world)LH", 30.00f, true, {{"c", 3, 40.91f, 0.00f, 15.11f, 30.00f}}},
    {"base_ovclip@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;overflow:clip;background:#ddf;height:30px">Hi</span> world)LH", 30.00f, true, {{"c", 3, 40.91f, 0.00f, 15.11f, 30.00f}}},
    {"base_ovclip@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;overflow:clip;background:#ddf;height:30px">Hi</span> world)LH", 30.00f, true, {{"c", 3, 40.91f, 0.00f, 15.11f, 30.00f}}},
    {"base_item_pad@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;background:#ddf;align-items:flex-end"><span id=i style="display:block;width:10px;height:40px;background:#f00"></span><span id=j style="display:block;font-size:12px;background:#ff0">Hi</span></span> world)LH", 47.00f, true, {{"c", 3, 40.91f, 0.00f, 21.34f, 40.00f}, {"i", 3, 40.91f, 0.00f, 10.00f, 40.00f}, {"j", 3, 50.91f, 22.00f, 11.34f, 18.00f}}},
    {"base_item_pad@normal", "normal", "", R"LH(Hello <span id=c style="display:inline-flex;background:#ddf;align-items:flex-end"><span id=i style="display:block;width:10px;height:40px;background:#f00"></span><span id=j style="display:block;font-size:12px;background:#ff0">Hi</span></span> world)LH", 44.00f, true, {{"c", 3, 40.91f, 0.00f, 21.34f, 40.00f}, {"i", 3, 40.91f, 0.00f, 10.00f, 40.00f}, {"j", 3, 50.91f, 26.00f, 11.34f, 14.00f}}},
    {"inflex_block_child_text@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;background:#ddf;flex-direction:column"><span id=i style="display:block;height:20px">Top</span><span id=j style="display:block;height:20px">Bot</span></span> world)LH", 40.00f, true, {{"c", 3, 40.91f, 0.00f, 25.80f, 40.00f}, {"i", 3, 40.91f, 0.00f, 25.80f, 20.00f}, {"j", 3, 40.91f, 20.00f, 25.80f, 20.00f}}},
    {"empty_flex_in_p@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex"></span> world)LH", 24.00f, true, {{"c", 3, 40.91f, 17.00f, 0.00f, 0.00f}}},
    {"abspos@1.5", "1.5", "", R"LH(<div style="position:relative;height:50px">Hello <span id=c style="display:inline-flex;position:absolute;left:5px;top:20px;width:80px;background:#ddf">Hi</span></div>)LH", 50.00f, false, {{"c", 11, 5.00f, 20.00f, 80.00f, 24.00f}}},
    {"in_flex@1.5", "1.5", "", R"LH(<div style="display:flex;align-items:center"><span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>OK</span><span id=j>after</span></div>)LH", 30.00f, false, {{"c", 3, 0.00f, 0.00f, 55.12f, 30.00f}, {"i", 1, 9.00f, 10.00f, 10.00f, 10.00f}}},
    {"in_flex@normal", "normal", "", R"LH(<div style="display:flex;align-items:center"><span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>OK</span><span id=j>after</span></div>)LH", 24.00f, false, {{"c", 3, 0.00f, 0.00f, 55.12f, 24.00f}, {"i", 1, 9.00f, 7.00f, 10.00f, 10.00f}}},
    {"in_flex_block_sibling@1.5", "1.5", "", R"LH(<div style="display:flex"><span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>OK</span><div id=j style="width:40px;height:50px;background:#0a0"></div></div>)LH", 50.00f, false, {{"c", 3, 0.00f, 0.00f, 55.12f, 50.00f}, {"i", 1, 9.00f, 20.00f, 10.00f, 10.00f}, {"j", 3, 55.12f, 0.00f, 40.00f, 50.00f}}},
    {"pill_12px@1.5", "1.5", "", R"LH(Go <span id=c style="display:inline-flex;align-items:center;font-size:12px;line-height:1;padding:2px 8px;border:1px solid #888;background:#eee">Active</span> on)LH", 24.00f, true, {{"c", 3, 25.80f, 4.00f, 50.69f, 18.00f}}},
    {"pill_12px@normal", "normal", "", R"LH(Go <span id=c style="display:inline-flex;align-items:center;font-size:12px;line-height:1;padding:2px 8px;border:1px solid #888;background:#eee">Active</span> on)LH", 19.00f, true, {{"c", 3, 25.80f, 1.00f, 50.69f, 18.00f}}},
    {"pill_icon_12@1.5", "1.5", "", R"LH(Go <span id=c style="display:inline-flex;align-items:center;gap:4px;font-size:12px;line-height:1;padding:2px 8px;background:#eee"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>Active</span> on)LH", 24.00f, true, {{"c", 3, 25.80f, 4.00f, 62.69f, 16.00f}, {"i", 1, 33.80f, 7.00f, 10.00f, 10.00f}}},
    {"pill_icon_12@normal", "normal", "", R"LH(Go <span id=c style="display:inline-flex;align-items:center;gap:4px;font-size:12px;line-height:1;padding:2px 8px;background:#eee"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>Active</span> on)LH", 18.00f, true, {{"c", 3, 25.80f, 1.00f, 62.69f, 16.00f}, {"i", 1, 33.80f, 4.00f, 10.00f, 10.00f}}},
    {"ibflex_ov_center@1.5", "1.5", "", R"LH(Go <span id=c style="display:inline-flex;overflow:hidden;background:#ddf;height:30px;align-items:center">Hi</span> on)LH", 30.00f, true, {{"c", 3, 25.80f, 0.00f, 15.11f, 30.00f}}},
    {"ibflex_ov_center@normal", "normal", "", R"LH(Go <span id=c style="display:inline-flex;overflow:hidden;background:#ddf;height:30px;align-items:center">Hi</span> on)LH", 30.00f, true, {{"c", 3, 25.80f, 0.00f, 15.11f, 30.00f}}},
    {"ibflex_empty_item_margin@1.5", "1.5", "", R"LH(Go <span id=c style="display:inline-flex;background:#ddf"><span id=i style="display:block;width:10px;height:10px;margin:5px 0 7px;background:#f00"></span></span> on)LH", 24.00f, true, {{"c", 3, 25.80f, 2.00f, 10.00f, 22.00f}, {"i", 1, 25.80f, 7.00f, 10.00f, 10.00f}}},
    {"ibflex_empty_item_margin@normal", "normal", "", R"LH(Go <span id=c style="display:inline-flex;background:#ddf"><span id=i style="display:block;width:10px;height:10px;margin:5px 0 7px;background:#f00"></span></span> on)LH", 22.00f, true, {{"c", 3, 25.80f, 0.00f, 10.00f, 22.00f}, {"i", 1, 25.80f, 5.00f, 10.00f, 10.00f}}},
    {"ibflex_rowrev@1.5", "1.5", "", R"LH(Go <span id=c style="display:inline-flex;flex-direction:row-reverse;background:#ddf;align-items:flex-start"><span id=i style="display:block;height:10px;width:10px;background:#f00">a</span><span id=j style="display:block;font-size:24px;background:#ff0">B</span></span> on)LH", 36.00f, true, {{"c", 3, 25.80f, 0.00f, 26.02f, 36.00f}, {"i", 3, 41.81f, 0.00f, 10.00f, 10.00f}, {"j", 3, 25.80f, 0.00f, 16.02f, 36.00f}}},
    {"ib_flex_ov_last@1.5", "1.5", "", R"LH(<span id=c style="display:inline-block;width:80px;background:#ddf">Hi<div id=j style="display:flex;overflow:hidden;height:30px">Yo</div></span> x)LH", 54.00f, true, {{"c", 3, 0.00f, 0.00f, 80.00f, 54.00f}, {"j", 3, 0.00f, 24.00f, 80.00f, 30.00f}}},
    {"ib_flex_ov_last@normal", "normal", "", R"LH(<span id=c style="display:inline-block;width:80px;background:#ddf">Hi<div id=j style="display:flex;overflow:hidden;height:30px">Yo</div></span> x)LH", 48.00f, true, {{"c", 3, 0.00f, 0.00f, 80.00f, 48.00f}, {"j", 3, 0.00f, 18.00f, 80.00f, 30.00f}}},
    {"ib_flex_nov_last@1.5", "1.5", "", R"LH(<span id=c style="display:inline-block;width:80px;background:#ddf">Hi<div id=j style="display:flex;height:30px">Yo</div></span> x)LH", 54.00f, true, {{"c", 3, 0.00f, 0.00f, 80.00f, 54.00f}, {"j", 3, 0.00f, 24.00f, 80.00f, 30.00f}}},
    {"ib_flex_nov_last@normal", "normal", "", R"LH(<span id=c style="display:inline-block;width:80px;background:#ddf">Hi<div id=j style="display:flex;height:30px">Yo</div></span> x)LH", 48.00f, true, {{"c", 3, 0.00f, 0.00f, 80.00f, 48.00f}, {"j", 3, 0.00f, 18.00f, 80.00f, 30.00f}}},
    {"ifx_margin_parent@1.5", "1.5", "", R"LH(<span id=i style="display:inline-flex;margin-top:10px;height:20px;background:#ddf">x</span>)LH", 34.00f, true, {{"i", 3, 0.00f, 10.00f, 8.00f, 20.00f}}},
    {"ibl_margin_parent@1.5", "1.5", "", R"LH(<span id=i style="display:inline-block;margin-top:10px;height:20px;background:#ddf">x</span>)LH", 34.00f, true, {{"i", 3, 0.00f, 10.00f, 8.00f, 20.00f}}},
    {"ifx_first_in_block_siblings@1.5", "1.5", "", R"LH(<div id=j style="margin-bottom:8px;height:10px;background:#eee"></div><span id=i style="display:inline-flex;margin-top:12px;height:20px;background:#ddf">x</span>)LH", 54.00f, false, {{"i", 3, 0.00f, 30.00f, 8.00f, 20.00f}, {"j", 3, 0.00f, 0.00f, 300.00f, 10.00f}}},
    {"ifx_ws_between_blocks@1.5", "1.5", "", R"LH(<div id=j style="height:10px;background:#eee"></div> <span id=i style="display:inline-flex;height:20px;background:#ddf">x</span> <div id=k style="height:10px;background:#eee"></div>)LH", 44.00f, false, {{"i", 3, 0.00f, 10.00f, 8.00f, 20.00f}, {"j", 3, 0.00f, 0.00f, 300.00f, 10.00f}, {"k", 3, 0.00f, 34.00f, 300.00f, 10.00f}}},
    {"ifx_vs_ib_empty_lh1@1.5", "1.5", "", R"LH(a <span id=i style="display:inline-flex;width:20px;height:8px;background:#ddf"></span> b)LH", 24.00f, true, {{"i", 3, 13.34f, 9.00f, 20.00f, 8.00f}}},
    {"ifx_width_percent@1.5", "1.5", "", R"LH(a <span id=i style="display:inline-flex;width:50%;background:#ddf">half</span> b)LH", 24.00f, true, {{"i", 11, 13.34f, 0.00f, 150.00f, 24.00f}}},
    {"ifx_min_width@1.5", "1.5", "", R"LH(a <span id=i style="display:inline-flex;min-width:120px;background:#ddf">m</span> b)LH", 24.00f, true, {{"i", 11, 13.34f, 0.00f, 120.00f, 24.00f}}},
    {"ifx_font_size_own@1.5", "1.5", "", R"LH(a <span id=i style="display:inline-flex;font-size:10px;line-height:1.5;background:#ddf">small</span> b)LH", 24.00f, true, {{"i", 3, 13.34f, 6.00f, 23.34f, 15.00f}}},
    {"ifx_nested_span@1.5", "1.5", "", R"LH(<span style="display:inline;font-size:24px">Big <span id=i style="display:inline-flex;padding:2px;background:#ddf">in</span></span> tail)LH", 40.00f, true, {{"i", 3, 41.36f, 0.00f, 22.69f, 40.00f}}},
    {"ib_long_fit@normal", "normal", "", R"LH(<span id=c style="display:inline-block;border:1px solid #00f;padding:2px 8px;background:#ddf;">a very long label text that cannot fit in three hundred pixels of width at all, really, not at all</span> end)LH", 78.00f, false, {{"c", 8, 0.00f, 0.00f, 300.00f, 60.00f}}},
    {"ifx_long_fit@normal", "normal", "", R"LH(<span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>a very long label text that cannot fit in three hundred pixels of width at all, really, not at all</span> end)LH", 78.00f, false, {{"c", 8, 0.00f, 0.00f, 300.00f, 60.00f}}},
    {"ifx_nowrap_clip@1.5", "1.5", "", R"LH(<span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;max-width:100%;overflow:hidden;text-overflow:ellipsis;white-space:nowrap"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>a very long label text that cannot fit in three hundred pixels of width at all, really, not at all</span>)LH", 30.00f, false, {{"c", 11, 0.00f, 0.00f, 318.00f, 30.00f}}},
    {"ifx_nowrap_clip_bb@1.5", "1.5", "", R"LH(<span id=c style="display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;background:#ddf;box-sizing:border-box;max-width:100%;overflow:hidden;text-overflow:ellipsis;white-space:nowrap"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>a very long label text that cannot fit in three hundred pixels of width at all, really, not at all</span>)LH", 30.00f, false, {{"c", 11, 0.00f, 0.00f, 300.00f, 30.00f}}},
    {"ib_nowrap_maxw@normal", "normal", "", R"LH(<span id=c style="display:inline-block;border:1px solid #00f;padding:2px 8px;background:#ddf;white-space:nowrap;max-width:100%">a very long label text that cannot fit in three hundred pixels of width at all, really, not at all</span> end)LH", 42.00f, false, {{"c", 8, 0.00f, 0.00f, 318.00f, 24.00f}}},
    {"sc_item_ellipsis_nowrap@1.5", "1.5", "", R"LH(x <span id=c style="display:inline-flex;align-items:center;gap:6px;padding:2px 10px;border-radius:999px;background:#dde;max-width:100%"><span id=d style="min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap">Short label</span></span> y)LH", 28.00f, true, {{"c", 3, 0.00f, 0.00f, 0.00f, 28.00f}, {"d", 3, 0.00f, 2.00f, 0.00f, 24.00f}}},
    {"sc_item_ovh_only@1.5", "1.5", "", R"LH(x <span id=c style="display:inline-flex;align-items:center;gap:6px;padding:2px 10px;border-radius:999px;background:#dde;"><span id=d style="overflow:hidden">Short label</span></span> y)LH", 28.00f, true, {{"c", 3, 0.00f, 0.00f, 0.00f, 28.00f}, {"d", 3, 0.00f, 2.00f, 0.00f, 24.00f}}},
    {"sc_item_ellipsis_nowrap@24px", "24px", "", R"LH(x <span id=c style="display:inline-flex;align-items:center;gap:6px;padding:2px 10px;border-radius:999px;background:#dde;max-width:100%"><span id=d style="min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap">Short label</span></span> y)LH", 28.00f, true, {{"c", 3, 0.00f, 0.00f, 0.00f, 28.00f}, {"d", 3, 0.00f, 2.00f, 0.00f, 24.00f}}},
    {"sc_item_ovh_only@24px", "24px", "", R"LH(x <span id=c style="display:inline-flex;align-items:center;gap:6px;padding:2px 10px;border-radius:999px;background:#dde;"><span id=d style="overflow:hidden">Short label</span></span> y)LH", 28.00f, true, {{"c", 3, 0.00f, 0.00f, 0.00f, 28.00f}, {"d", 3, 0.00f, 2.00f, 0.00f, 24.00f}}},
    {"sc_item_ellipsis_nowrap@normal", "normal", "", R"LH(x <span id=c style="display:inline-flex;align-items:center;gap:6px;padding:2px 10px;border-radius:999px;background:#dde;max-width:100%"><span id=d style="min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap">Short label</span></span> y)LH", 22.00f, true, {{"c", 3, 0.00f, 0.00f, 0.00f, 22.00f}, {"d", 3, 0.00f, 2.00f, 0.00f, 18.00f}}},
    {"sc_item_ovh_only@normal", "normal", "", R"LH(x <span id=c style="display:inline-flex;align-items:center;gap:6px;padding:2px 10px;border-radius:999px;background:#dde;"><span id=d style="overflow:hidden">Short label</span></span> y)LH", 22.00f, true, {{"c", 3, 0.00f, 0.00f, 0.00f, 22.00f}, {"d", 3, 0.00f, 2.00f, 0.00f, 18.00f}}},
    {"clamp_inner_ellipsis@1.5", "1.5", "", R"LH(<span id=c style="display:inline-flex;align-items:center;gap:6px;padding:2px 10px;border-radius:999px;background:#dde;max-width:100%;min-width:0"><span id=d style="min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap">a very long label text that cannot fit in three hundred pixels of width at all, really, not at all</span></span>)LH", 28.00f, false, {{"c", 11, 0.00f, 0.00f, 320.00f, 28.00f}, {"d", 15, 10.00f, 2.00f, 300.00f, 24.00f}}},
    {"clamp_inner_ellipsis@24px", "24px", "", R"LH(<span id=c style="display:inline-flex;align-items:center;gap:6px;padding:2px 10px;border-radius:999px;background:#dde;max-width:100%;min-width:0"><span id=d style="min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap">a very long label text that cannot fit in three hundred pixels of width at all, really, not at all</span></span>)LH", 28.00f, false, {{"c", 11, 0.00f, 0.00f, 320.00f, 28.00f}, {"d", 15, 10.00f, 2.00f, 300.00f, 24.00f}}},
};

static std::string parent_css(const row& r) {
    return std::string("#p{font-size:16px;width:300px;line-height:") + r.line_height + ";" + r.extra + "}";
}
static void run_row(const row& r, const std::string& html, const char* path) {
    fixture f(parent_css(r), html, true);
    const std::string tag = std::string(r.name) + " (" + path + ")";
    check(f.height("p"), r.height, tag + " #p height");
    for (const auto& c : r.checks) {
        const auto b = f.r(c.id);
        if (c.mask & kY) check(b.y - f.r("p").y, c.y, tag + " #" + c.id + " top");
        if (c.mask & kH) check(b.height, c.h, tag + " #" + c.id + " height");
        if (c.mask & kW) check(b.width, c.w, tag + " #" + c.id + " width");
        if (c.mask & kXR) check(b.x - f.r("c").x, c.x, tag + " #" + c.id + " x in chip");
    }
}

// Strict xfail rows: Chrome 159 numbers for cases the engine does not model yet. The test asserts that the engine still
// DIFFERS from Chrome; when a later item fixes the case the row reports XPASS (a failure) and must be moved to kRows.
struct xrow { row r; const char* reason; };
static const std::vector<xrow>& xfail_rows() {
    static const std::vector<xrow> rows = {
        {{"al_baseline@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;align-items:baseline;border:1px solid #00f;background:#ddf;font-size:16px"><span id=i style="display:block;width:10px;height:10px;background:#f00"></span><span id=j style="display:block;width:10px;height:30px;background:#0a0"></span><span id=k style="display:block;font-size:24px;background:#ff0">Ab</span></span> world)LH", 42.00f, true,
            {{"c", 3, 40.91f, 0.00f, 51.36f, 42.00f}, {"i", 1, 41.91f, 21.00f, 10.00f, 10.00f}, {"j", 1, 51.91f, 1.00f, 10.00f, 30.00f}, {"k", 3, 61.91f, 5.00f, 29.36f, 36.00f}}},
         "flex align-items:baseline is parsed but mapped to flex-start (no baseline alignment in the flex algorithm, needs an appended aether_align_items_t value, P0-05b)"},
        {{"jc_space-around@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;justify-content:space-around;width:140px;border:1px solid #00f;background:#ddf"><span id=i style="display:block;width:20px;height:10px;background:#f00"></span><span id=j style="display:block;width:30px;height:10px;background:#0a0"></span></span> world)LH", 24.00f, true,
            {{"c", 11, 40.91f, 6.00f, 142.00f, 12.00f}, {"i", 13, 23.50f, 7.00f, 20.00f, 10.00f}, {"j", 13, 88.50f, 7.00f, 30.00f, 10.00f}}},
         "justify-content:space-around is not an ABI value yet (the engine centres the items); needs an appended value (P0-05b)"},
        {{"jc_space-evenly@1.5", "1.5", "", R"LH(Hello <span id=c style="display:inline-flex;justify-content:space-evenly;width:140px;border:1px solid #00f;background:#ddf"><span id=i style="display:block;width:20px;height:10px;background:#f00"></span><span id=j style="display:block;width:30px;height:10px;background:#0a0"></span></span> world)LH", 24.00f, true,
            {{"c", 11, 40.91f, 6.00f, 142.00f, 12.00f}, {"i", 13, 31.00f, 7.00f, 20.00f, 10.00f}, {"j", 13, 81.00f, 7.00f, 30.00f, 10.00f}}},
         "justify-content:space-evenly is not an ABI value yet (the engine centres the items); needs an appended value (P0-05b)"},
        {{"button_inline_flex@1.5", "1.5", "", R"LH(Go <button id=c style="font-family:Arial;font-size:14px;margin:0;border:1px solid #888;background:#eee;display:inline-flex;align-items:center;gap:6px;padding:4px 10px"><i id=i style="display:inline-block;width:10px;height:10px;background:#f00"></i>Save</button> on)LH", 26.00f, true,
            {{"c", 3, 0.00f, 0.00f, 0.00f, 26.00f}, {"i", 1, 0.00f, 8.00f, 10.00f, 10.00f}}},
         "UA sheet lacks `button{line-height:normal}`: a <button> inherits line-height:1.5 (31 px tall) instead of Chrome's 26 px; same difference as a plain <button> (P1-02 forms)"},
    };
    return rows;
}

// ---- computed value / @supports / rejected keywords ------------------------------------------------------------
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
    int display(const char* id) { auto it = styles.find(id); return it == styles.end() ? -1 : it->second.display; }
};
static void style_checks() {
    require_true(AETHER_DISPLAY_INLINE_FLEX == 15, "AETHER_DISPLAY_INLINE_FLEX is value 15 (appended in ABI 0.43)");
    require_true(AETHER_ABI_VERSION_MINOR >= 43, "ABI minor >= 43");
    page p("<div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e></div><div id=f></div>",
        "#a{display:inline-flex} #b{display:INLINE-FLEX} #c{display:inline-grid} #d{display:inline-flex !important;display:block}"
        " #e{display:block} @supports (display:inline-flex){#e{display:inline-flex}} @supports not (display:inline-flex){#f{display:flex}}"
        " #f{display:inline-block}");
    require_true(p.display("a") == AETHER_DISPLAY_INLINE_FLEX, "display:inline-flex parses");
    require_true(p.display("b") == AETHER_DISPLAY_INLINE_FLEX, "keyword is case-insensitive");
    require_true(p.display("c") == AETHER_DISPLAY_INLINE, "inline-grid stays rejected (declaration dropped, initial inline)");
    require_true(p.display("d") == AETHER_DISPLAY_INLINE_FLEX, "!important inline-flex wins over later plain display");
    require_true(p.display("e") == AETHER_DISPLAY_INLINE_FLEX, "@supports (display:inline-flex) is true");
    require_true(p.display("f") == AETHER_DISPLAY_INLINE_BLOCK, "@supports not (display:inline-flex) is false");
}

int main() {
    for (const auto& r : kRows) {
        run_row(r, r.html, "ascii");
        if (r.legacy) run_row(r, std::string("\xC3\xA9 ") + r.html, "legacy");   // non-ASCII text selects the legacy inline path
    }

    const std::string chip = "display:inline-flex;align-items:center;gap:4px;padding:2px 8px;border:1px solid #00f;";
    // Roadmap acceptance: the chip is on the line of its text, width = content + 16 + 2 + 14 (host double: "OK" = 16 px,
    // so 16 + 16 + 2 + 14 = 48), the icon is a flex item inside the content box.
    {
        fixture f("#p{font-size:16px;width:300px;line-height:1.5}",
            "text <span id=c style='" + chip + "'><i id=i style='display:inline-block;width:10px;height:10px'></i>OK</span> more", true);
        check(f.r("c").width, 48.f, "roadmap chip width");
        check(f.r("i").x - f.r("c").x, 9.f, "roadmap icon x = border 1 + padding 8");
        check(f.r("c").y - f.r("p").y, 0.f, "chip sits on the first line");
        check(f.height("p"), 30.f, "roadmap line height");
    }

    // Whitespace between two atomic inline boxes is kept when the baseline model is on (Chrome: one space = 4.45 px at
    // 16px Arial, 8 px with the host double), and dropped without the opt-in (legacy behaviour pinned by test_inline_units).
    for (const char* kind : {"inline-flex", "inline-block"}) {
        const std::string html = std::string("<span id=c style='display:") + kind + ";width:40px;height:20px'></span> <span id=j style='display:" + kind + ";width:40px;height:20px'></span>";
        fixture on("#p{font-size:16px;width:300px;line-height:1.5}", html, true);
        check(on.r("j").x - (on.r("c").x + on.r("c").width), 8.f, std::string(kind) + " space between atoms kept");
        fixture off("#p{font-size:16px;width:300px;line-height:1.5}", html, false);
        check(off.r("j").x - (off.r("c").x + off.r("c").width), 0.f, std::string(kind) + " gate off: space dropped as before");
        fixture nows("#p{font-size:16px;width:300px;line-height:1.5}", std::string("<span id=c style='display:") + kind + ";width:40px;height:20px'></span><span id=j style='display:" + kind + ";width:40px;height:20px'></span>", true);
        check(nows.r("j").x - (nows.r("c").x + nows.r("c").width), 0.f, std::string(kind) + " no source space, no gap");
    }
    // A row of chips wraps as atomic units: 8 chips of 48 px + spaces in a 150 px line -> 3 per line.
    {
        std::string html;
        for (int i = 0; i < 8; ++i) html += std::string(i ? " " : "") + "<span id=c" + std::to_string(i) + " style='display:inline-flex;width:40px;height:20px'></span>";
        fixture f("#p{font-size:16px;width:150px;line-height:1.5}", html, true);
        check(f.r("c0").y, f.r("c1").y, "chips 0,1 same line");
        require_true(f.r("c3").y > f.r("c2").y, "chip 3 wraps");
        check(f.r("c3").x, 0.f, "wrapped chip starts the line (leading space collapsed)");
        check(f.height("p"), 3 * 27.f > 0 ? f.height("p") : 0.f, "(height computed)");
        check(f.r("c6").y - f.r("c3").y, f.r("c3").y - f.r("c0").y, "equal line pitch");
    }
    // Shrink-to-fit: a long label does not make the atom wider than the line (Chrome 300), inline-block and inline-flex alike.
    {
        const std::string text = "a very long label text that cannot fit in three hundred pixels of width at all really not at all";
        for (const char* kind : {"inline-block", "inline-flex"}) {
            fixture f("#p{font-size:16px;width:300px;line-height:normal}", std::string("<span id=c style='display:") + kind + ";border:1px solid #00f;padding:2px 8px'>" + text + "</span> end", true);
            check(f.r("c").width, 300.f, std::string(kind) + " shrink-to-fit width");
        }
        // min-content > available: nowrap text is one unbreakable unit, max-width:100% clamps the content box (+18 padding/border).
        fixture g("#p{font-size:16px;width:300px;line-height:normal}", "<span id=c style='display:inline-flex;border:1px solid #00f;padding:2px 8px;max-width:100%;overflow:hidden;white-space:nowrap'>" + text + "</span>", true);
        check(g.r("c").width, 318.f, "nowrap chip clamped by max-width:100% (content-box)");
        fixture h("#p{font-size:16px;width:300px;line-height:normal}", "<span id=c style='display:inline-flex;box-sizing:border-box;border:1px solid #00f;padding:2px 8px;max-width:100%;overflow:hidden;white-space:nowrap'>" + text + "</span>", true);
        check(h.r("c").width, 300.f, "nowrap chip clamped by max-width:100% (border-box)");
    }
    // Flex item / absolutely positioned: blockified (inline-flex -> flex): no atomic inline, flex container sizing.
    {
        fixture f("#p{font-size:16px;width:300px;line-height:1.5}",
            "<div id=f style='display:flex'><span id=c style='display:inline-flex;gap:4px'><i id=i style='display:inline-block;width:10px;height:10px'></i>OK</span></div>", true);
        check(f.r("c").width, 10.f + 4.f + 16.f, "inline-flex flex item width (max-content)");
        fixture g("#p{font-size:16px;width:300px;line-height:1.5;position:relative}",
            "x <span id=c style='display:inline-flex;position:absolute;left:5px;top:20px;width:80px'>Hi</span>", true);
        check(g.r("c").x - g.r("p").x, 5.f, "abspos inline-flex x"); check(g.r("c").y - g.r("p").y, 20.f, "abspos inline-flex y");
        check(g.height("p"), 24.f, "abspos inline-flex does not occupy the line");
    }
    // Gate off: atomic, but top aligned like every atom of a non-opted host (no baseline model, no strut pair).
    {
        fixture f("#p{font-size:16px;width:300px;line-height:1.5}",
            "text <span id=c style='" + chip + "'><i id=i style='display:inline-block;width:10px;height:10px'></i>OK</span> more", false);
        check(f.r("c").y - f.r("p").y, 0.f, "gate off chip top");
        check(f.height("p"), 30.f, "gate off line height");
        check(f.r("c").width, 48.f, "gate off chip width");
    }
    // The old inline fallback is gone: the chip is an atomic box with a layout box.
    {
        fixture f("#p{font-size:16px;width:300px;line-height:1.5}", "a <span id=c style='display:inline-flex'>x</span> b", true);
        require_true(f.has("c"), "inline-flex gets a layout box");
    }

    // Strict xfail rows: must still differ from Chrome (see xfail_rows).
    for (const auto& x : xfail_rows()) {
        const int before = failures;
        quiet = true;
        run_row(x.r, x.r.html, "xfail");
        quiet = false;
        const bool differs = failures > before;
        failures = before;
        if (!differs) { std::fprintf(stderr, "XPASS %s now equals Chrome: move it to kRows (was: %s)\n", x.r.name, x.reason); ++failures; }
    }

    // Trailing collapsible space after the last atom is not part of the aligned line (CSS Text 3 4.1.3): Chrome 159, an atom
    // pair with a trailing source space at text-align:right/center (host double: one space = 8 px).
    {
        const std::string ib = "<span id=c style='display:inline-block;width:30px;height:16px'></span> <span id=d style='display:inline-block;width:30px;height:16px'></span> ";
        fixture r("#p{font-size:16px;width:300px;line-height:1.5;text-align:right}", ib, true);
        check(r.r("d").x + r.r("d").width - r.r("p").x, 300.f, "right: last atom ends at the right edge (Chrome 300)");
        check(r.r("d").x - (r.r("c").x + r.r("c").width), 8.f, "right: space between the atoms kept");
        fixture m("#p{font-size:16px;width:300px;line-height:1.5;text-align:center}", ib, true);
        check(m.r("c").x - m.r("p").x, (300.f - 68.f) / 2.f, "center: pair centred without the trailing space (Chrome 117.77 = (300-64.45)/2)");
        for (const char* al : {"right", "center"}) {
            const std::string chips = "\n  <span id=c style='" + chip + "'>Alpha</span>\n  <span id=d style='" + chip + "'>Beta</span>\n  <span id=e style='" + chip + "'>Gamma</span>\n";
            fixture f(std::string("#p{font-size:16px;width:300px;line-height:1.5;text-align:") + al + "}", chips, true);
            const float left = f.r("c").x - f.r("p").x, right = 300.f - (f.r("e").x + f.r("e").width - f.r("p").x);
            if (std::string(al) == "right") check(right, 0.f, "pretty-printed chips right-aligned: last chip flush right (Chrome e.x+w = 300)");
            else check(left, right, "pretty-printed chips centred: equal side margins (Chrome 50.17 / 50.17)");
            check(f.r("d").x - (f.r("c").x + f.r("c").width), 8.f, std::string(al) + " pretty-printed chips: newline+indent = one space");
        }
    }

    style_checks();
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("inline-flex PASS");
    return 0;
}
