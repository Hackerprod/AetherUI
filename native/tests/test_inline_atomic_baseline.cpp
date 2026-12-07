// LH-02: atomic inline boxes are aligned on the line baseline and the strut is an ascent/descent pair
// (engine only, gated on the LH-01 text measure opt-in). Expected numbers were measured in Chrome 159
// (headless, DPR 1, Arial 16px unless stated) from the same HTML; see work/LH-02/impl/gen_cases.py.
// The host double mirrors the Chrome model for Arial (A = round(.9053 s), D = round(.2119 s),
// baseline = A + floor((L - (A + D)) / 2)). Rows marked "legacy" are repeated with a non-ASCII prefix
// so that the legacy (non-hanging) inline path is exercised as well.
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include <aether/aether_contextual_layout.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#define REQUIRE(condition) do { if (!(condition)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); std::abort(); } } while (false)

struct host_log { int empty_calls = 0; };
static aether_text_metrics_t host(const char* text, const aether_computed_style_t* style, float used, float max_width, void* data) {
    auto& log = *static_cast<host_log*>(data);
    (void)max_width;
    const float size = style->font_size;
    const float a = std::floor(.9053f * size + .5f), d = std::floor(.2119f * size + .5f), g = std::floor(.0327f * size + .5f);
    const float height = used < 0.f ? a + d + g : used;
    const float baseline = a + std::floor((height - (a + d)) / 2.f);
    const std::string s = text ? text : "";
    if (s.empty()) { ++log.empty_calls; return {0.f, height, baseline}; }
    return {static_cast<float>(s.size()) * size * .5f, height, baseline};
}

struct fixture {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t map{};
    aether_layout_engine_t engine{}; aether_layout_result_t layout{};
    host_log log;
    fixture(const std::string& css, const std::string& children, bool opt_in) {
        REQUIRE(aether_doc_create(&doc) == AETHER_OK);
        const auto html = std::string("<!doctype html><html><body><div id='p'>") + children + "</div></body></html>";
        REQUIRE(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK);
        aether_style_runtime_options_t options{};
        aether_style_environment_t environment{800, 600, 1, 16, 0, 0, 0};
        REQUIRE(aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime) == AETHER_OK);
        int64_t sheet;
        const auto source = std::string("*{display:block;margin:0;padding:0}") + css;
        aether_style_runtime_add_stylesheet(runtime, source.c_str(), 0, "lh02", &sheet, nullptr);
        aether_style_update_t* updates{};
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        REQUIRE(count >= 0); aether_style_updates_free(updates, count);
        aether_style_revision_t revision{};
        REQUIRE(aether_style_runtime_retain_revision(runtime, &revision) == AETHER_OK);
        REQUIRE(aether_style_revision_create_map(revision, &map) == AETHER_OK);
        aether_style_revision_destroy(revision);
        REQUIRE(aether_layout_create(nullptr, nullptr, &engine) == AETHER_OK);
        aether_layout_set_contextual_text_measurer(engine, host, &log);
        if (opt_in) aether_layout_set_text_measure_options(engine, AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
        REQUIRE(aether_layout_layout(engine, doc, map, 800, 600, nullptr, nullptr, &layout) == AETHER_OK);
    }
    aether_layout_box_t box(const char* id) {
        auto node = aether_doc_get_element_by_id(doc, id);
        return node ? aether_layout_result_find_primary_box(layout, node) : nullptr;
    }
    float height(const char* id) { return aether_layout_box_get_border_box(box(id)).height; }
    // Border-box top of element id relative to the border-box top of #c.
    float top(const char* id) { return aether_layout_box_get_border_box(box(id)).y - aether_layout_box_get_border_box(box("c")).y; }
    // Top of the first text fragment that is a direct child of #c (relative to #c), NAN if none.
    float first_text_top() {
        auto c = box("c");
        for (int i = 0; i < aether_layout_box_get_child_count(c); ++i) {
            auto child = aether_layout_box_get_child(c, i);
            if (aether_layout_box_get_kind(child) == 2) return aether_layout_box_get_y(child) - aether_layout_box_get_border_box(c).y;
        }
        return NAN;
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

struct row {
    const char* name; const char* line_height; const char* extra; int font_size; int width; const char* html;
    float height; float text_top; bool legacy;
    std::vector<std::pair<const char*, float>> tops;
};
static const row kRows[] = {
    {"e16@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:16px;background:#f00"></span> x)LH",
     24.0f, 0.0f, true, {{"b", 1.0f}}},
    {"e16@24", "24px", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:16px;background:#f00"></span> x)LH",
     24.0f, 0.0f, true, {{"b", 1.0f}}},
    {"e16@n", "normal", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:16px;background:#f00"></span> x)LH",
     20.0f, 2.0f, true, {{"b", 0.0f}}},
    {"e16@1", "1", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:16px;background:#f00"></span> x)LH",
     19.0f, 3.0f, true, {{"b", 0.0f}}},
    {"e8@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:8px;background:#f00"></span> x)LH",
     24.0f, 0.0f, true, {{"b", 9.0f}}},
    {"e8@24", "24px", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:8px;background:#f00"></span> x)LH",
     24.0f, 0.0f, true, {{"b", 9.0f}}},
    {"e8@n", "normal", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:8px;background:#f00"></span> x)LH",
     18.0f, 0.0f, true, {{"b", 6.0f}}},
    {"e8@1", "1", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:8px;background:#f00"></span> x)LH",
     16.0f, 0.0f, true, {{"b", 5.0f}}},
    {"e32@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:32px;background:#f00"></span> x)LH",
     39.0f, 15.0f, true, {{"b", 0.0f}}},
    {"e32@24", "24px", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:32px;background:#f00"></span> x)LH",
     39.0f, 15.0f, true, {{"b", 0.0f}}},
    {"e32@n", "normal", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:32px;background:#f00"></span> x)LH",
     36.0f, 18.0f, true, {{"b", 0.0f}}},
    {"e32@1", "1", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:32px;background:#f00"></span> x)LH",
     35.0f, 19.0f, true, {{"b", 0.0f}}},
    {"e60@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:60px;background:#f00"></span> x)LH",
     67.0f, 43.0f, true, {{"b", 0.0f}}},
    {"e60@n", "normal", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:60px;background:#f00"></span> x)LH",
     64.0f, 46.0f, true, {{"b", 0.0f}}},
    {"e16_neg@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:16px;margin-top:-4px;margin-bottom:-2px;background:#f00"></span> x)LH",
     24.0f, 0.0f, true, {{"b", 3.0f}}},
    {"e16_pbm@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:16px;padding:4px;border:2px solid #00f;margin:3px;background:#f00"></span> x)LH",
     41.0f, 17.0f, true, {{"b", 3.0f}}},
    {"zero@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:0;height:0"></span> x)LH",
     24.0f, 0.0f, true, {{"b", 17.0f}}},
    {"zero@n", "normal", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:0;height:0"></span> x)LH",
     18.0f, 0.0f, true, {{"b", 14.0f}}},
    {"zero@1", "1", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:0;height:0"></span> x)LH",
     16.0f, 0.0f, true, {{"b", 13.0f}}},
    {"icon16@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;line-height:1;font-size:16px;width:1em;">A</span> x)LH",
     24.0f, 0.0f, true, {{"b", 4.0f}}},
    {"icon16@24", "24px", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;line-height:1;font-size:16px;width:1em;">A</span> x)LH",
     24.0f, 0.0f, true, {{"b", 4.0f}}},
    {"icon16@n", "normal", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;line-height:1;font-size:16px;width:1em;">A</span> x)LH",
     18.0f, 0.0f, true, {{"b", 1.0f}}},
    {"icon32@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;line-height:1;font-size:32px;width:1em;">A</span> x)LH",
     34.0f, 10.0f, true, {{"b", 0.0f}}},
    {"icon32@24", "24px", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;line-height:1;font-size:32px;width:1em;">A</span> x)LH",
     34.0f, 10.0f, true, {{"b", 0.0f}}},
    {"icon32@n", "normal", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;line-height:1;font-size:32px;width:1em;">A</span> x)LH",
     32.0f, 13.0f, true, {{"b", 0.0f}}},
    {"icon14@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;line-height:1;font-size:14px;width:1em;">A</span> x)LH",
     24.0f, 0.0f, true, {{"b", 5.0f}}},
    {"icon20@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;line-height:1;font-size:20px;width:1em;">A</span> x)LH",
     24.0f, 0.0f, true, {{"b", 0.0f}}},
    {"t_lh1_h60@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;line-height:1;height:60px;">Hi</span> x)LH",
     64.0f, 0.0f, true, {{"b", 4.0f}}},
    {"ov_hidden_h32@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;overflow:hidden;height:32px;">Hi</span> x)LH",
     39.0f, 15.0f, true, {{"b", 0.0f}}},
    {"ov_clip_h32@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;overflow:clip;height:32px;">Hi</span> x)LH",
     32.0f, 0.0f, true, {{"b", 0.0f}}},
    {"blk_child@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:60px;"><div id=n style="height:20px;line-height:20px">Hi</div></span> x)LH",
     24.0f, 0.0f, true, {{"b", 2.0f}, {"n", 2.0f}}},
    {"blk_empty_last@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:60px;"><div style="line-height:normal">Hi</div><div style="height:30px"></div></span> x)LH",
     51.0f, 0.0f, true, {{"b", 3.0f}}},
    {"nest_ib@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;line-height:1;">A<span id=n style="display:inline-block;width:10px;height:24px;background:#f00"></span>B</span> x)LH",
     31.0f, 7.0f, true, {{"b", 0.0f}, {"n", 0.0f}}},
    {"two_atoms@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:20px;height:8px;background:#f00"></span> <span id=n style="display:inline-block;width:20px;height:60px;background:#f00"></span> x)LH",
     67.0f, 43.0f, true, {{"b", 52.0f}, {"n", 0.0f}}},
    {"strut100_scroll_child@lh100", "100px", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;width:60px;height:80px;"><div id=n style="overflow:hidden;height:20px;line-height:20px;margin-bottom:5px">Yo</div></span> x)LH",
     110.0f, 0.0f, true, {{"b", 30.0f}, {"n", 30.0f}}},
    {"wrap_e16@15", "1.5", "", 16, 100, R"LH(Hello world foo <span id=b style="display:inline-block;width:20px;height:16px;background:#f00"></span> bar baz qux)LH",
     72.0f, 0.0f, true, {{"b", 25.0f}}},
    {"wrap_e32@15", "1.5", "", 16, 100, R"LH(Hello world foo <span id=b style="display:inline-block;width:20px;height:32px;background:#f00"></span> bar baz qux)LH",
     87.0f, 0.0f, true, {{"b", 24.0f}}},
    {"span32@24", "24px", "", 16, 300, R"LH(<span style="display:inline;font-size:32px">Hi</span>)LH",
     30.0f, NAN, false, {}},
    {"span8@24", "24px", "", 16, 300, R"LH(<span style="display:inline;font-size:8px">Hi</span>)LH",
     27.0f, NAN, false, {}},
    {"btn_icon@15", "1.5", "", 16, 300, R"LH(<button id=b style="display:inline-block;box-sizing:border-box;border:1px solid #000;padding:0 12px;background:none;font-family:Arial;font-size:16px;line-height:inherit;color:#000;margin:0;"><span id=k style="display:inline-block;line-height:1;font-size:16px;width:1em;">A</span> Hi</button>)LH",
     26.0f, NAN, false, {{"b", 0.0f}, {"k", 5.0f}}},
    {"btn_icon@24", "24px", "", 16, 300, R"LH(<button id=b style="display:inline-block;box-sizing:border-box;border:1px solid #000;padding:0 12px;background:none;font-family:Arial;font-size:16px;line-height:inherit;color:#000;margin:0;"><span id=k style="display:inline-block;line-height:1;font-size:16px;width:1em;">A</span> Hi</button>)LH",
     26.0f, NAN, false, {{"b", 0.0f}, {"k", 5.0f}}},
    {"btn_icon@n", "normal", "", 16, 300, R"LH(<button id=b style="display:inline-block;box-sizing:border-box;border:1px solid #000;padding:0 12px;background:none;font-family:Arial;font-size:16px;line-height:inherit;color:#000;margin:0;"><span id=k style="display:inline-block;line-height:1;font-size:16px;width:1em;">A</span> Hi</button>)LH",
     20.0f, NAN, false, {{"b", 0.0f}, {"k", 2.0f}}},
    {"btn_icon28@15", "1.5", "", 16, 300, R"LH(<button id=b style="display:inline-block;box-sizing:border-box;border:1px solid #000;padding:0 12px;background:none;font-family:Arial;font-size:16px;line-height:inherit;color:#000;margin:0;"><span id=k style="display:inline-block;line-height:1;font-size:28px;width:1em;">A</span> Hi</button>)LH",
     32.0f, NAN, false, {{"b", 0.0f}, {"k", 1.0f}}},
    {"btn_icon28@n", "normal", "", 16, 300, R"LH(<button id=b style="display:inline-block;box-sizing:border-box;border:1px solid #000;padding:0 12px;background:none;font-family:Arial;font-size:16px;line-height:inherit;color:#000;margin:0;"><span id=k style="display:inline-block;line-height:1;font-size:28px;width:1em;">A</span> Hi</button>)LH",
     30.0f, NAN, false, {{"b", 0.0f}, {"k", 1.0f}}},
    {"btn_icon_only@15", "1.5", "", 16, 300, R"LH(<button id=b style="display:inline-block;box-sizing:border-box;border:1px solid #000;padding:0 12px;background:none;font-family:Arial;font-size:16px;line-height:inherit;color:#000;margin:0;"><span id=k style="display:inline-block;line-height:1;font-size:16px;width:1em;">A</span></button>)LH",
     26.0f, NAN, false, {{"b", 0.0f}, {"k", 5.0f}}},
    {"btn_h40@15", "1.5", "", 16, 300, R"LH(<button id=b style="display:inline-block;box-sizing:border-box;border:1px solid #000;padding:0 12px;background:none;font-family:Arial;font-size:16px;line-height:inherit;color:#000;margin:0;height:40px;"><span id=k style="display:inline-block;line-height:1;font-size:16px;width:1em;">A</span> Hi</button>)LH",
     40.0f, NAN, false, {{"b", 0.0f}, {"k", 12.0f}}},
    {"a_icon@15", "1.5", "", 16, 300, R"LH(Hello <a id=b style="display:inline-block;padding:8px 16px;"><span id=k style="display:inline-block;line-height:1;font-size:16px;width:1em;">A</span> Hi</a> x)LH",
     40.0f, 8.0f, true, {{"b", 0.0f}, {"k", 12.0f}}},
    {"a_icon@24", "24px", "", 16, 300, R"LH(Hello <a id=b style="display:inline-block;padding:8px 16px;"><span id=k style="display:inline-block;line-height:1;font-size:16px;width:1em;">A</span> Hi</a> x)LH",
     40.0f, 8.0f, true, {{"b", 0.0f}, {"k", 12.0f}}},
    {"a_icon@n", "normal", "", 16, 300, R"LH(Hello <a id=b style="display:inline-block;padding:8px 16px;"><span id=k style="display:inline-block;line-height:1;font-size:16px;width:1em;">A</span> Hi</a> x)LH",
     34.0f, 8.0f, true, {{"b", 0.0f}, {"k", 9.0f}}},
    {"btn_flex@15", "1.5", "", 16, 300, R"LH(<button id=b style="display:inline-block;box-sizing:border-box;border:1px solid #000;padding:0 12px;background:none;font-family:Arial;font-size:16px;line-height:inherit;color:#000;margin:0;"><span id=f style="display:flex;align-items:center"><span id=k style="display:inline-block;line-height:1;font-size:16px;width:1em;">A</span><span style="display:block">Hi</span></span></button>)LH",
     26.0f, NAN, false, {{"b", 0.0f}, {"f", 1.0f}, {"k", 5.0f}}},
    {"btn_flex@24", "24px", "", 16, 300, R"LH(<button id=b style="display:inline-block;box-sizing:border-box;border:1px solid #000;padding:0 12px;background:none;font-family:Arial;font-size:16px;line-height:inherit;color:#000;margin:0;"><span id=f style="display:flex;align-items:center"><span id=k style="display:inline-block;line-height:1;font-size:16px;width:1em;">A</span><span style="display:block">Hi</span></span></button>)LH",
     26.0f, NAN, false, {{"b", 0.0f}, {"f", 1.0f}, {"k", 5.0f}}},
    {"btn_flex@n", "normal", "", 16, 300, R"LH(<button id=b style="display:inline-block;box-sizing:border-box;border:1px solid #000;padding:0 12px;background:none;font-family:Arial;font-size:16px;line-height:inherit;color:#000;margin:0;"><span id=f style="display:flex;align-items:center"><span id=k style="display:inline-block;line-height:1;font-size:16px;width:1em;">A</span><span style="display:block">Hi</span></span></button>)LH",
     20.0f, NAN, false, {{"b", 0.0f}, {"f", 1.0f}, {"k", 2.0f}}},
    {"btn_flex28@15", "1.5", "", 16, 300, R"LH(<button id=b style="display:inline-block;box-sizing:border-box;border:1px solid #000;padding:0 12px;background:none;font-family:Arial;font-size:16px;line-height:inherit;color:#000;margin:0;"><span id=f style="display:flex;align-items:center"><span id=k style="display:inline-block;line-height:1;font-size:28px;width:1em;">A</span><span style="display:block">Hi</span></span></button>)LH",
     31.0f, NAN, false, {{"b", 0.0f}, {"f", 1.0f}, {"k", 1.0f}}},
    {"btn_flex28@n", "normal", "", 16, 300, R"LH(<button id=b style="display:inline-block;box-sizing:border-box;border:1px solid #000;padding:0 12px;background:none;font-family:Arial;font-size:16px;line-height:inherit;color:#000;margin:0;"><span id=f style="display:flex;align-items:center"><span id=k style="display:inline-block;line-height:1;font-size:28px;width:1em;">A</span><span style="display:block">Hi</span></span></button>)LH",
     30.0f, NAN, false, {{"b", 0.0f}, {"f", 1.0f}, {"k", 1.0f}}},
    {"ib_flex_center_h40@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;"><div id=f style="display:flex;align-items:center;height:40px"><span style="display:block">Hi</span></div></span> x)LH",
     40.0f, 8.0f, true, {{"b", 0.0f}, {"f", 0.0f}}},
    {"ib_flex_center_h40@n", "normal", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;"><div id=f style="display:flex;align-items:center;height:40px"><span style="display:block">Hi</span></div></span> x)LH",
     40.0f, 11.0f, true, {{"b", 0.0f}, {"f", 0.0f}}},
    {"ib_flex_start_span50@15", "1.5", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;"><div id=f style="display:flex;align-items:flex-start"><span style="display:block;height:50px">x</span><span style="display:block">Hi</span></div></span> x)LH",
     50.0f, 0.0f, true, {{"b", 0.0f}, {"f", 0.0f}}},
    {"ib_flex_start_span50@n", "normal", "", 16, 300, R"LH(Hello <span id=b style="display:inline-block;"><div id=f style="display:flex;align-items:flex-start"><span style="display:block;height:50px">x</span><span style="display:block">Hi</span></div></span> x)LH",
     50.0f, 0.0f, true, {{"b", 0.0f}, {"f", 0.0f}}},
    {"abs_span_after_ib@15", "1.5", "position:relative;", 16, 300, R"LH(x <span id=b style="display:inline-block;width:20px;height:40px;background:#f00"></span> y <span id=a style="display:inline;position:absolute;width:10px;height:10px"></span>)LH",
     47.0f, NAN, false, {{"b", 0.0f}, {"a", 0.0f}}},
    {"abs_span_after_ib@n", "normal", "position:relative;", 16, 300, R"LH(x <span id=b style="display:inline-block;width:20px;height:40px;background:#f00"></span> y <span id=a style="display:inline;position:absolute;width:10px;height:10px"></span>)LH",
     44.0f, NAN, false, {{"b", 0.0f}, {"a", 0.0f}}},
    {"abs_span_before_ib@15", "1.5", "position:relative;", 16, 300, R"LH(x <span id=a style="display:inline;position:absolute;width:10px;height:10px"></span><span id=b style="display:inline-block;width:20px;height:40px;background:#f00"></span> y)LH",
     47.0f, NAN, false, {{"b", 0.0f}, {"a", 0.0f}}},
    {"abs_block_after_ib@15", "1.5", "position:relative;", 16, 300, R"LH(x <span id=b style="display:inline-block;width:20px;height:40px;background:#f00"></span> y<div id=a style="position:absolute;width:10px;height:10px"></div>)LH",
     47.0f, NAN, false, {{"b", 0.0f}, {"a", 47.0f}}},
    {"abs_block_after_ib@n", "normal", "position:relative;", 16, 300, R"LH(x <span id=b style="display:inline-block;width:20px;height:40px;background:#f00"></span> y<div id=a style="position:absolute;width:10px;height:10px"></div>)LH",
     44.0f, NAN, false, {{"b", 0.0f}, {"a", 44.0f}}},
};

static std::string parent_css(const row& r) {
    return std::string("#c{font-size:") + std::to_string(r.font_size) + "px;width:" + std::to_string(r.width) +
        "px;line-height:" + r.line_height + ";" + r.extra + "}";
}
static std::string wrap(const std::string& html) { return "<div id='c'>" + html + "</div>"; }

int main() {
    // Chrome numbers for every row, hanging path (ASCII text) and, where marked, the legacy path (non-ASCII prefix).
    for (const auto& r : kRows) {
        { fixture f(parent_css(r), wrap(r.html), true);
          const std::string tag = std::string(r.name) + " (hanging)";
          check(f.height("c"), r.height, tag + " #c height");
          for (const auto& [id, top] : r.tops) check(f.top(id), top, tag + " #" + id + " top");
          if (!std::isnan(r.text_top)) check(f.first_text_top(), r.text_top, tag + " first text top"); }
        if (r.legacy) {
          const std::string html = "\xC3\xA9 " + std::string(r.html);   // non-ASCII text selects the legacy path
          fixture f(parent_css(r), wrap(html), true);
          const std::string tag = std::string(r.name) + " (legacy)";
          check(f.height("c"), r.height, tag + " #c height");
          for (const auto& [id, top] : r.tops) check(f.top(id), top, tag + " #" + id + " top");
        }
    }

    // 100px text in 24px lines + zero-size atom: Chrome 95 / 26 (strut ascent 47 > L), both paths.
    for (const char* last : {"Hello", "Hellé"}) {   // the non-ASCII word selects the legacy path
        const std::string body = std::string("<div id='c'>Hello Hello ") + last + "<span style='display:inline-block;width:0;height:0'></span></div>";
        { fixture f("#c{font-size:100px;width:300px;line-height:24px}", body, true);
          check(f.height("c"), 95.f, std::string("100px/24px zero atom (last word '") + last + "')"); }
    }
    { fixture f("#c{font-size:40px;width:300px;line-height:24px}",
          "<div id='c'>Hello<span style='display:inline-block;width:0;height:0'></span></div>", true);
      check(f.height("c"), 26.f, "40px/24px zero atom"); }

    // Gate off (no opt-in): the previous top-aligned geometry is untouched and no strut call is made for 1.5.
    {
        const std::string css = "#c{font-size:16px;width:300px;line-height:1.5}";
        { fixture f(css, wrap("Hello <span id=b style='display:inline-block;width:20px;height:16px'></span> x"), false);
          check(f.height("c"), 24.f, "gate off e16 height"); check(f.top("b"), 0.f, "gate off e16 top");
          REQUIRE(f.log.empty_calls == 0); }
        { fixture f(css, wrap("Hello <span id=b style='display:inline-block;width:20px;height:32px'></span> x"), false);
          check(f.height("c"), 32.f, "gate off e32 height"); check(f.top("b"), 0.f, "gate off e32 top"); }
        { fixture f(css, wrap("Hello <span id=b style='display:inline-block;width:0;height:0'></span> x"), false);
          check(f.height("c"), 24.f, "gate off zero height"); check(f.top("b"), 0.f, "gate off zero top"); }
        { fixture f("#c{font-size:16px;line-height:24px;width:300px}", wrap("<span style='display:inline;font-size:32px'>Hi</span>"), false);
          check(f.height("c"), 24.f, "gate off span32 height (strut is a height only)"); }
    }

    // <input> is still top aligned with the gate on (opaque control, P1-02); <canvas>/<img>-like boxes use the bottom edge.
    {
        fixture f("#c{font-size:16px;width:300px;line-height:1.5}",
            wrap("Hello <input id=b style='display:inline-block;width:80px;height:20px'> x"), true);
        check(f.top("b"), 0.f, "input stays top aligned");
    }

    // Flex-child rows are in the table; also pin that a flex container as the last child of an atom
    // and a table child fall back safely (table: top alignment, no wrong baseline).
    {
        fixture f("#c{font-size:16px;width:300px;line-height:1.5}",
            wrap("Hello <span id=b style='display:inline-block'><div id=t style='display:table;height:30px'></div></span> x"), true);
        check(f.top("b"), 0.f, "atom with a table child is top aligned");
    }

    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("inline atomic baseline PASS");
    return 0;
}
