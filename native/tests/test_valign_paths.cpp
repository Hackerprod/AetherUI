// V1a: the forced legacy path. Content with an ACTIVE `vertical-align` leaves the source-unit / hanging resolvers and runs the per-line
// box tree of layout_inline_items; with a value that resolves to a zero shift (0.001px = 0 in LayoutUnit, Blink ValueForLength truncates)
// the geometry must be exactly the one the flat code produces. The whole LH-02b matrix (Chrome 159 numbers of
// test_inline_span_strut.cpp, copied by tools/gen) therefore runs twice more: (a) with an empty `vertical-align:0.001px` span in front
// (the empty-box rule: it gets a node on the line that receives the next content) and (b) with the whole content wrapped in such a span
// (every row's open / pending / nested boxes become children of an open valign box). Both must give the LH-02b heights and icon tops.
// Plus: an intrinsic max-content width is not changed by an active value, and a document without an active value never asks the host
// for font metrics.
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include <aether/aether_contextual_layout.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#define REQUIRE(condition) do { if (!(condition)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); std::abort(); } } while (false)

static int g_metric_calls = 0;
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
static aether_status_t font_metrics(const aether_computed_style_t* style, aether_font_metrics_t* out, void*) {
    ++g_metric_calls;
    out->ascent = std::floor(.9053f * style->font_size + .5f);
    out->descent = std::floor(.2119f * style->font_size + .5f);
    out->x_height = .5186f * style->font_size;
    return AETHER_OK;
}

struct fixture {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t map{};
    aether_layout_engine_t engine{}; aether_layout_result_t layout{};
    fixture(const std::string& parent_css, const std::string& children) {
        REQUIRE(aether_doc_create(&doc) == AETHER_OK);
        const auto html = std::string("<!doctype html><html><body><div id='c'>") + children + "</div></body></html>";
        REQUIRE(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK);
        aether_style_runtime_options_t options{};
        aether_style_environment_t environment{800, 600, 1, 16, 0, 0, 0};
        REQUIRE(aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime) == AETHER_OK);
        int64_t sheet;
        const auto source = std::string("*{margin:0;padding:0} html,body,div{display:block} #c{width:300px;") + parent_css + "}";
        aether_style_runtime_add_stylesheet(runtime, source.c_str(), 0, "valign-paths", &sheet, nullptr);
        aether_style_update_t* updates{};
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        REQUIRE(count >= 0); aether_style_updates_free(updates, count);
        aether_style_revision_t revision{};
        REQUIRE(aether_style_runtime_retain_revision(runtime, &revision) == AETHER_OK);
        REQUIRE(aether_style_revision_create_map(revision, &map) == AETHER_OK);
        aether_style_revision_destroy(revision);
        REQUIRE(aether_layout_create(nullptr, nullptr, &engine) == AETHER_OK);
        aether_layout_set_contextual_text_measurer(engine, host, nullptr);
        aether_layout_set_text_measure_options(engine, AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
        REQUIRE(aether_layout_set_font_metrics(engine, font_metrics, nullptr) == AETHER_OK);
        g_metric_calls = 0;
        REQUIRE(aether_layout_layout(engine, doc, map, 800, 600, nullptr, nullptr, &layout) == AETHER_OK);
    }
    aether_layout_box_t box(const char* id) {
        auto node = aether_doc_get_element_by_id(doc, id);
        return node ? aether_layout_result_find_primary_box(layout, node) : nullptr;
    }
    float height(const char* id) { return aether_layout_box_get_border_box(box(id)).height; }
    float top(const char* id) {
        auto b = box(id);
        return b ? aether_layout_box_get_border_box(b).y - aether_layout_box_get_border_box(box("c")).y : NAN;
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

struct row { const char* name; const char* parent_css; const char* html; float height; float icon_top; };
static const row kRows[] = {
    {"M empty|fs8px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:normal"></span> x)LH", 18.00f, NAN},
    {"M text|fs8px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:normal">Hi</span> x)LH", 18.00f, NAN},
    {"M icon|fs8px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 18.00f, 6.00f},
    {"M icononly|fs8px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:8px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 18.00f, 6.00f},
    {"M nestO|fs8px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:normal"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 18.00f, 6.00f},
    {"M nestI|fs8px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:8px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 18.00f, 6.00f},
    {"M nestT|fs8px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:normal"><span style="font-size:8px">Hi</span></span> x)LH", 18.00f, NAN},
    {"M empty|fs8px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:1"></span> x)LH", 18.00f, NAN},
    {"M text|fs8px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:1">Hi</span> x)LH", 18.00f, NAN},
    {"M icon|fs8px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 18.00f, 6.00f},
    {"M icononly|fs8px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:8px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 18.00f, 6.00f},
    {"M nestO|fs8px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:1"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 18.00f, 6.00f},
    {"M nestI|fs8px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:8px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 18.00f, 6.00f},
    {"M nestT|fs8px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:1"><span style="font-size:8px">Hi</span></span> x)LH", 18.00f, NAN},
    {"M empty|fs8px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:1.5"></span> x)LH", 18.00f, NAN},
    {"M text|fs8px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:1.5">Hi</span> x)LH", 18.00f, NAN},
    {"M icon|fs8px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 18.00f, 6.00f},
    {"M icononly|fs8px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:8px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 18.00f, 6.00f},
    {"M nestO|fs8px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:1.5"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 18.00f, 6.00f},
    {"M nestI|fs8px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:8px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 18.00f, 6.00f},
    {"M nestT|fs8px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:1.5"><span style="font-size:8px">Hi</span></span> x)LH", 18.00f, NAN},
    {"M empty|fs8px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:24px"></span> x)LH", 24.00f, NAN},
    {"M text|fs8px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:24px">Hi</span> x)LH", 24.00f, NAN},
    {"M icon|fs8px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 24.00f, 6.00f},
    {"M icononly|fs8px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:8px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 24.00f, 6.00f},
    {"M nestO|fs8px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:24px"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 6.00f},
    {"M nestI|fs8px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:8px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 6.00f},
    {"M nestT|fs8px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:24px"><span style="font-size:8px">Hi</span></span> x)LH", 24.00f, NAN},
    {"M empty|fs8px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:40px"></span> x)LH", 40.00f, NAN},
    {"M text|fs8px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:40px">Hi</span> x)LH", 40.00f, NAN},
    {"M icon|fs8px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 40.00f, 14.00f},
    {"M icononly|fs8px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:8px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 40.00f, 14.00f},
    {"M nestO|fs8px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:40px"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 40.00f, 14.00f},
    {"M nestI|fs8px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:8px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 40.00f, 14.00f},
    {"M nestT|fs8px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:8px;line-height:40px"><span style="font-size:8px">Hi</span></span> x)LH", 40.00f, NAN},
    {"M empty|fs16px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:normal"></span> x)LH", 18.00f, NAN},
    {"M text|fs16px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:normal">Hi</span> x)LH", 18.00f, NAN},
    {"M icon|fs16px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 20.00f, 0.00f},
    {"M icononly|fs16px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:16px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 20.00f, 0.00f},
    {"M nestO|fs16px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:normal"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 20.00f, 0.00f},
    {"M nestI|fs16px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:16px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 20.00f, 0.00f},
    {"M nestT|fs16px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:normal"><span style="font-size:8px">Hi</span></span> x)LH", 18.00f, NAN},
    {"M empty|fs16px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:1"></span> x)LH", 18.00f, NAN},
    {"M text|fs16px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:1">Hi</span> x)LH", 18.00f, NAN},
    {"M icon|fs16px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 20.00f, 0.00f},
    {"M icononly|fs16px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:16px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 20.00f, 0.00f},
    {"M nestO|fs16px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:1"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 20.00f, 0.00f},
    {"M nestI|fs16px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:16px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 20.00f, 0.00f},
    {"M nestT|fs16px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:1"><span style="font-size:8px">Hi</span></span> x)LH", 18.00f, NAN},
    {"M empty|fs16px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:1.5"></span> x)LH", 24.00f, NAN},
    {"M text|fs16px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:1.5">Hi</span> x)LH", 24.00f, NAN},
    {"M icon|fs16px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 24.00f, 1.00f},
    {"M icononly|fs16px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:16px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 24.00f, 1.00f},
    {"M nestO|fs16px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:1.5"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 1.00f},
    {"M nestI|fs16px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:16px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 1.00f},
    {"M nestT|fs16px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:1.5"><span style="font-size:8px">Hi</span></span> x)LH", 24.00f, NAN},
    {"M empty|fs16px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:24px"></span> x)LH", 24.00f, NAN},
    {"M text|fs16px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:24px">Hi</span> x)LH", 24.00f, NAN},
    {"M icon|fs16px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 24.00f, 1.00f},
    {"M icononly|fs16px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:16px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 24.00f, 1.00f},
    {"M nestO|fs16px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:24px"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 1.00f},
    {"M nestI|fs16px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:16px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 1.00f},
    {"M nestT|fs16px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:24px"><span style="font-size:8px">Hi</span></span> x)LH", 27.00f, NAN},
    {"M empty|fs16px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:40px"></span> x)LH", 40.00f, NAN},
    {"M text|fs16px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:40px">Hi</span> x)LH", 40.00f, NAN},
    {"M icon|fs16px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 40.00f, 9.00f},
    {"M icononly|fs16px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:16px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 40.00f, 9.00f},
    {"M nestO|fs16px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:40px"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 40.00f, 9.00f},
    {"M nestI|fs16px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:16px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 40.00f, 9.00f},
    {"M nestT|fs16px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:16px;line-height:40px"><span style="font-size:8px">Hi</span></span> x)LH", 43.00f, NAN},
    {"M empty|fs32px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:normal"></span> x)LH", 37.00f, NAN},
    {"M text|fs32px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:normal">Hi</span> x)LH", 37.00f, NAN},
    {"M icon|fs32px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 40.00f, 0.00f},
    {"M icononly|fs32px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:32px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 40.00f, 0.00f},
    {"M nestO|fs32px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:normal"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 40.00f, 0.00f},
    {"M nestI|fs32px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:32px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 40.00f, 0.00f},
    {"M nestT|fs32px|lhnormal @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:normal"><span style="font-size:8px">Hi</span></span> x)LH", 37.00f, NAN},
    {"M empty|fs32px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:1"></span> x)LH", 32.00f, NAN},
    {"M text|fs32px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:1">Hi</span> x)LH", 32.00f, NAN},
    {"M icon|fs32px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 37.00f, 0.00f},
    {"M icononly|fs32px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:32px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 37.00f, 0.00f},
    {"M nestO|fs32px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:1"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 37.00f, 0.00f},
    {"M nestI|fs32px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:32px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 37.00f, 0.00f},
    {"M nestT|fs32px|lh1 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:1"><span style="font-size:8px">Hi</span></span> x)LH", 32.00f, NAN},
    {"M empty|fs32px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5"></span> x)LH", 48.00f, NAN},
    {"M text|fs32px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5">Hi</span> x)LH", 48.00f, NAN},
    {"M icon|fs32px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 48.00f, 3.00f},
    {"M icononly|fs32px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 48.00f, 3.00f},
    {"M nestO|fs32px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 48.00f, 3.00f},
    {"M nestI|fs32px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 48.00f, 3.00f},
    {"M nestT|fs32px|lh1.5 @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5"><span style="font-size:8px">Hi</span></span> x)LH", 48.00f, NAN},
    {"M empty|fs32px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:24px"></span> x)LH", 27.00f, NAN},
    {"M text|fs32px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:24px">Hi</span> x)LH", 27.00f, NAN},
    {"M icon|fs32px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 36.00f, 0.00f},
    {"M icononly|fs32px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:32px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 36.00f, 0.00f},
    {"M nestO|fs32px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:24px"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 36.00f, 0.00f},
    {"M nestI|fs32px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:32px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 36.00f, 0.00f},
    {"M nestT|fs32px|lh24px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:24px"><span style="font-size:8px">Hi</span></span> x)LH", 33.00f, NAN},
    {"M empty|fs32px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:40px"></span> x)LH", 40.00f, NAN},
    {"M text|fs32px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:40px">Hi</span> x)LH", 40.00f, NAN},
    {"M icon|fs32px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 41.00f, 0.00f},
    {"M icononly|fs32px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:32px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 41.00f, 0.00f},
    {"M nestO|fs32px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:40px"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 41.00f, 0.00f},
    {"M nestI|fs32px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span><span id=b style="font-size:32px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 41.00f, 0.00f},
    {"M nestT|fs32px|lh40px @normal", "font-size:16px;line-height:normal", R"LH(Hello <span id=b style="font-size:32px;line-height:40px"><span style="font-size:8px">Hi</span></span> x)LH", 49.00f, NAN},
    {"M empty|fs8px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:normal"></span> x)LH", 24.00f, NAN},
    {"M text|fs8px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:normal">Hi</span> x)LH", 24.00f, NAN},
    {"M icon|fs8px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 24.00f, 9.00f},
    {"M icononly|fs8px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:8px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 24.00f, 9.00f},
    {"M nestO|fs8px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:normal"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 9.00f},
    {"M nestI|fs8px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:8px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 9.00f},
    {"M nestT|fs8px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:normal"><span style="font-size:8px">Hi</span></span> x)LH", 24.00f, NAN},
    {"M empty|fs8px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:1"></span> x)LH", 24.00f, NAN},
    {"M text|fs8px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:1">Hi</span> x)LH", 24.00f, NAN},
    {"M icon|fs8px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 24.00f, 9.00f},
    {"M icononly|fs8px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:8px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 24.00f, 9.00f},
    {"M nestO|fs8px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:1"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 9.00f},
    {"M nestI|fs8px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:8px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 9.00f},
    {"M nestT|fs8px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:1"><span style="font-size:8px">Hi</span></span> x)LH", 24.00f, NAN},
    {"M empty|fs8px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:1.5"></span> x)LH", 24.00f, NAN},
    {"M text|fs8px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:1.5">Hi</span> x)LH", 24.00f, NAN},
    {"M icon|fs8px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 24.00f, 9.00f},
    {"M icononly|fs8px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:8px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 24.00f, 9.00f},
    {"M nestO|fs8px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:1.5"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 9.00f},
    {"M nestI|fs8px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:8px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 9.00f},
    {"M nestT|fs8px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:1.5"><span style="font-size:8px">Hi</span></span> x)LH", 24.00f, NAN},
    {"M empty|fs8px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:24px"></span> x)LH", 27.00f, NAN},
    {"M text|fs8px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:24px">Hi</span> x)LH", 27.00f, NAN},
    {"M icon|fs8px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 27.00f, 9.00f},
    {"M icononly|fs8px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:8px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 27.00f, 9.00f},
    {"M nestO|fs8px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:24px"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 27.00f, 9.00f},
    {"M nestI|fs8px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:8px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 27.00f, 9.00f},
    {"M nestT|fs8px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:24px"><span style="font-size:8px">Hi</span></span> x)LH", 27.00f, NAN},
    {"M empty|fs8px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:40px"></span> x)LH", 40.00f, NAN},
    {"M text|fs8px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:40px">Hi</span> x)LH", 40.00f, NAN},
    {"M icon|fs8px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 40.00f, 14.00f},
    {"M icononly|fs8px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:8px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 40.00f, 14.00f},
    {"M nestO|fs8px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:40px"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 40.00f, 14.00f},
    {"M nestI|fs8px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:8px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 40.00f, 14.00f},
    {"M nestT|fs8px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:8px;line-height:40px"><span style="font-size:8px">Hi</span></span> x)LH", 40.00f, NAN},
    {"M empty|fs16px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:normal"></span> x)LH", 24.00f, NAN},
    {"M text|fs16px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:normal">Hi</span> x)LH", 24.00f, NAN},
    {"M icon|fs16px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 24.00f, 1.00f},
    {"M icononly|fs16px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:16px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 24.00f, 1.00f},
    {"M nestO|fs16px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:normal"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 1.00f},
    {"M nestI|fs16px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:16px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 1.00f},
    {"M nestT|fs16px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:normal"><span style="font-size:8px">Hi</span></span> x)LH", 24.00f, NAN},
    {"M empty|fs16px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:1"></span> x)LH", 24.00f, NAN},
    {"M text|fs16px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:1">Hi</span> x)LH", 24.00f, NAN},
    {"M icon|fs16px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 24.00f, 1.00f},
    {"M icononly|fs16px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:16px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 24.00f, 1.00f},
    {"M nestO|fs16px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:1"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 1.00f},
    {"M nestI|fs16px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:16px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 1.00f},
    {"M nestT|fs16px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:1"><span style="font-size:8px">Hi</span></span> x)LH", 24.00f, NAN},
    {"M empty|fs16px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:1.5"></span> x)LH", 24.00f, NAN},
    {"M text|fs16px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:1.5">Hi</span> x)LH", 24.00f, NAN},
    {"M icon|fs16px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 24.00f, 1.00f},
    {"M icononly|fs16px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:16px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 24.00f, 1.00f},
    {"M nestO|fs16px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:1.5"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 1.00f},
    {"M nestI|fs16px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:16px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 1.00f},
    {"M nestT|fs16px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:1.5"><span style="font-size:8px">Hi</span></span> x)LH", 24.00f, NAN},
    {"M empty|fs16px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:24px"></span> x)LH", 24.00f, NAN},
    {"M text|fs16px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:24px">Hi</span> x)LH", 24.00f, NAN},
    {"M icon|fs16px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 24.00f, 1.00f},
    {"M icononly|fs16px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:16px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 24.00f, 1.00f},
    {"M nestO|fs16px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:24px"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 1.00f},
    {"M nestI|fs16px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:16px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 24.00f, 1.00f},
    {"M nestT|fs16px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:24px"><span style="font-size:8px">Hi</span></span> x)LH", 27.00f, NAN},
    {"M empty|fs16px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:40px"></span> x)LH", 40.00f, NAN},
    {"M text|fs16px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:40px">Hi</span> x)LH", 40.00f, NAN},
    {"M icon|fs16px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 40.00f, 9.00f},
    {"M icononly|fs16px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:16px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 40.00f, 9.00f},
    {"M nestO|fs16px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:40px"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 40.00f, 9.00f},
    {"M nestI|fs16px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:16px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 40.00f, 9.00f},
    {"M nestT|fs16px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:16px;line-height:40px"><span style="font-size:8px">Hi</span></span> x)LH", 43.00f, NAN},
    {"M empty|fs32px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:normal"></span> x)LH", 37.00f, NAN},
    {"M text|fs32px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:normal">Hi</span> x)LH", 37.00f, NAN},
    {"M icon|fs32px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 40.00f, 0.00f},
    {"M icononly|fs32px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:32px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 40.00f, 0.00f},
    {"M nestO|fs32px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:normal"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 40.00f, 0.00f},
    {"M nestI|fs32px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:32px;line-height:normal"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 40.00f, 0.00f},
    {"M nestT|fs32px|lhnormal @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:normal"><span style="font-size:8px">Hi</span></span> x)LH", 37.00f, NAN},
    {"M empty|fs32px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:1"></span> x)LH", 34.00f, NAN},
    {"M text|fs32px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:1">Hi</span> x)LH", 34.00f, NAN},
    {"M icon|fs32px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 39.00f, 0.00f},
    {"M icononly|fs32px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:32px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 39.00f, 0.00f},
    {"M nestO|fs32px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:1"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 39.00f, 0.00f},
    {"M nestI|fs32px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:32px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 39.00f, 0.00f},
    {"M nestT|fs32px|lh1 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:1"><span style="font-size:8px">Hi</span></span> x)LH", 34.00f, NAN},
    {"M empty|fs32px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5"></span> x)LH", 48.00f, NAN},
    {"M text|fs32px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5">Hi</span> x)LH", 48.00f, NAN},
    {"M icon|fs32px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 48.00f, 3.00f},
    {"M icononly|fs32px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 48.00f, 3.00f},
    {"M nestO|fs32px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 48.00f, 3.00f},
    {"M nestI|fs32px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 48.00f, 3.00f},
    {"M nestT|fs32px|lh1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5"><span style="font-size:8px">Hi</span></span> x)LH", 48.00f, NAN},
    {"M empty|fs32px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:24px"></span> x)LH", 30.00f, NAN},
    {"M text|fs32px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:24px">Hi</span> x)LH", 30.00f, NAN},
    {"M icon|fs32px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 39.00f, 0.00f},
    {"M icononly|fs32px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:32px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 39.00f, 0.00f},
    {"M nestO|fs32px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:24px"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 39.00f, 0.00f},
    {"M nestI|fs32px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:32px;line-height:24px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 39.00f, 0.00f},
    {"M nestT|fs32px|lh24px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:24px"><span style="font-size:8px">Hi</span></span> x)LH", 33.00f, NAN},
    {"M empty|fs32px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:40px"></span> x)LH", 40.00f, NAN},
    {"M text|fs32px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:40px">Hi</span> x)LH", 40.00f, NAN},
    {"M icon|fs32px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 41.00f, 0.00f},
    {"M icononly|fs32px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:32px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 41.00f, 0.00f},
    {"M nestO|fs32px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:40px"><span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 41.00f, 0.00f},
    {"M nestI|fs32px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span><span id=b style="font-size:32px;line-height:40px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span> x)LH", 41.00f, 0.00f},
    {"M nestT|fs32px|lh40px @1.5", "font-size:16px;line-height:1.5", R"LH(Hello <span id=b style="font-size:32px;line-height:40px"><span style="font-size:8px">Hi</span></span> x)LH", 49.00f, NAN},
    {"X br: Hello<br><empty> @24px", "font-size:16px;line-height:24px", R"LH(Hello<br><span id=b style="font-size:32px;line-height:1.5"></span>)LH", 24.00f, NAN},
    {"X br: <empty><br>x @24px", "font-size:16px;line-height:24px", R"LH(<span id=b style="font-size:32px;line-height:1.5"></span><br>x)LH", 72.00f, NAN},
    {"X br: <empty><br> @24px", "font-size:16px;line-height:24px", R"LH(<span id=b style="font-size:32px;line-height:1.5"></span><br>)LH", 48.00f, NAN},
    {"X br: Hello<empty><br>x @24px", "font-size:16px;line-height:24px", R"LH(Hello<span id=b style="font-size:32px;line-height:1.5"></span><br>x)LH", 72.00f, NAN},
    {"X ws-only span @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5"> </span> x)LH", 48.00f, NAN},
    {"X nbsp span @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5">&nbsp;</span> x)LH", 48.00f, NAN},
    {"X vertical padding only @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5;padding:10px 0"></span> x)LH", 48.00f, NAN},
    {"X vertical margin only @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5;margin:10px 0"></span> x)LH", 48.00f, NAN},
    {"X empty alone @24px", "font-size:16px;line-height:24px", R"LH(<span id=b style="font-size:32px;line-height:1.5"></span>)LH", 0.00f, NAN},
    {"X empty nested alone @24px", "font-size:16px;line-height:24px", R"LH(<span id=b style="font-size:32px;line-height:1.5"><span></span></span>)LH", 0.00f, NAN},
    {"X br inside span, icon on line 2 @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5"><br><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 96.00f, 51.00f},
    {"X <a> @24px", "font-size:16px;line-height:24px", R"LH(Hello <a id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></a> x)LH", 48.00f, 3.00f},
    {"X em b i @24px", "font-size:16px;line-height:24px", R"LH(Hello <em id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></em><b id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></b><i id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></i> x)LH", 48.00f, NAN},
    {"X adjacent 8px/1 and 32px/1.5 @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="font-size:8px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span><span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 48.00f, NAN},
    {"X deep3 @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="font-size:20px;line-height:2"><span id=b style="font-size:12px;line-height:3"><span id=b style="font-size:28px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span></span> x)LH", 42.00f, 0.00f},
    {"X fs32 lh inherited px @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="font-size:32px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 39.00f, 0.00f},
    {"X fs32 lh inherit parent 1.5 @1.5", "font-size:16px;line-height:1.5", R"LH(<span id=b style="font-size:32px;line-height:inherit"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 48.00f, 3.00f},
    {"X lh0 icon @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="line-height:0"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 24.00f, 1.00f},
    {"X lh0 empty @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="line-height:0"></span> x)LH", 24.00f, NAN},
    {"X fs0 @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="font-size:0;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 24.00f, 17.00f},
    {"X weight700 fs32 lh1 empty @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="font-weight:700;font-size:32px;line-height:1"></span> x)LH", 34.00f, NAN},
    {"X abspos empty (no strut) @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5;position:absolute"></span> x)LH", 24.00f, NAN},
    {"X nowrap parent @24px", "font-size:16px;line-height:24px;white-space:nowrap", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 48.00f, 3.00f},
    {"X pre parent @24px", "font-size:16px;line-height:24px;white-space:pre", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 48.00f, 3.00f},
    {"X text-align center @24px", "font-size:16px;line-height:24px;text-align:center", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 48.00f, 3.00f},
    {"a) Hello <sp>aaa<br></sp>bbb @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5">aaa<br></span>bbb)LH", 72.00f, NAN},
    {"a2) Hello <sp>aaa<br></sp><br>bbb @24px", "font-size:16px;line-height:24px", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5">aaa<br></span><br>bbb)LH", 96.00f, NAN},
    {"a5) Hello<br><sp><br></sp>x @24px", "font-size:16px;line-height:24px", R"LH(Hello<br><span id=b style="font-size:32px;line-height:1.5"><br></span>x)LH", 96.00f, NAN},
    {"non-ASCII + sp B icon @24px", "font-size:16px;line-height:24px", R"LH(Héllo <span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> ñ)LH", 48.00f, 3.00f},
    {"non-ASCII empty sp B @24px", "font-size:16px;line-height:24px", R"LH(Héllo <span id=b style="font-size:32px;line-height:1.5"></span> ñ)LH", 48.00f, NAN},
    {"non-ASCII br: sp B empty + br @24px", "font-size:16px;line-height:24px", R"LH(Héllo<span id=b style="font-size:32px;line-height:1.5"></span><br>ñ)LH", 72.00f, NAN},
    {"C block parent fs32 lh1: sp 8px/1 icon @1", "font-size:32px;line-height:1", R"LH(<span id=b style="font-size:8px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 32.00f, 19.00f},
    {"C block parent fs8: sp 16px icon @normal", "font-size:8px;line-height:normal", R"LH(<span id=b style="font-size:16px"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 20.00f, 0.00f},
    {"C block parent fs8 lh1: Hello sp 24px/1.5 icon @1", "font-size:8px;line-height:1", R"LH(Hello <span id=b style="font-size:24px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 36.00f, 2.00f},
    {"C a inline @24px", "font-size:16px;line-height:24px", R"LH(<a href=#><span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></a> x)LH", 48.00f, 3.00f},
    {"C parent lh normal fs16 @normal", "font-size:16px;line-height:normal", R"LH(<span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 48.00f, 3.00f},
    {"C sp B > 8px/1 > icon @24px", "font-size:16px;line-height:24px", R"LH(<span id=b style="font-size:32px;line-height:1.5"><span style="font-size:8px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span>)LH", 48.00f, 27.00f},
    {"C sp 32/1.5 > sp 16/1 > icon @24px", "font-size:16px;line-height:24px", R"LH(<span id=b style="font-size:32px;line-height:1.5"><span id=b style="font-size:16px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span></span>)LH", 48.00f, 19.00f},
    {"C sp B icon + sp 8/1 icon @24px", "font-size:16px;line-height:24px", R"LH(<span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span><span id=b style="font-size:8px;line-height:1"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 48.00f, NAN},
    {"C <b> default @24px", "font-size:16px;line-height:24px", R"LH(Hello <b><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></b> x)LH", 24.00f, 1.00f},
    {"C <b style B> icon @24px", "font-size:16px;line-height:24px", R"LH(Hello <b style='font-size:32px;line-height:1.5'><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></b> x)LH", 48.00f, 3.00f},
    {"C em + i styled @24px", "font-size:16px;line-height:24px", R"LH(Hello <em style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></em><i style="font-size:8px;line-height:3"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></i>)LH", 48.00f, NAN},
    {"C sp B ws-only + Hello @24px", "font-size:16px;line-height:24px", R"LH(<span id=b style="font-size:32px;line-height:1.5"> </span>Hello)LH", 48.00f, NAN},
    {"C sp B only br @24px", "font-size:16px;line-height:24px", R"LH(Hello<span id=b style="font-size:32px;line-height:1.5"><br></span>x)LH", 72.00f, NAN},
    {"C sp B 3 icons @24px", "font-size:16px;line-height:24px", R"LH(<span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 48.00f, NAN},
    {"C sp B icon + Hi @24px", "font-size:16px;line-height:24px", R"LH(<span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span>Hi</span>)LH", 48.00f, 3.00f},
    {"C sp B Hi + icon @24px", "font-size:16px;line-height:24px", R"LH(<span id=b style="font-size:32px;line-height:1.5">Hi<span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span>)LH", 48.00f, 3.00f},
    {"C uppercase parent @24px", "font-size:16px;line-height:24px;text-transform:uppercase", R"LH(Hello <span id=b style="font-size:32px;line-height:1.5"><span id=i style="display:inline-block;width:1em;height:1em;line-height:1;background:#f00"></span></span> x)LH", 48.00f, 3.00f},
    {"W empty span at wrap", "font-size:16px;line-height:1.5;white-space:pre-wrap;", R"LH(Lorem ipsum dolor sit amet consectetur adipiscing elit sed do<span style="font-size:32px;line-height:1.5"></span> eiusmod tempor incididunt ut labore)LH", 96.00f, NAN},
    {"W empty span at wrap mid", "font-size:16px;line-height:1.5;white-space:pre-wrap;", R"LH(Lorem ipsum dolor sit amet consectetur adipiscing elit sed do eiu<span style="font-size:32px;line-height:1.5"></span>smod tempor incididunt ut labore)LH", 96.00f, NAN},
    {"W empty span right before wrap word", "font-size:16px;line-height:1.5;white-space:pre-wrap;", R"LH(Lorem ipsum dolor sit amet consectetur adipiscing elit sed do <span style="font-size:32px;line-height:1.5"></span>eiusmod tempor incididunt ut labore)LH", 96.00f, NAN},
    {"W span end of paragraph trailing", "font-size:16px;line-height:1.5;white-space:pre-wrap;", R"LH(Hello <span style="font-size:32px;line-height:1.5"></span>)LH", 48.00f, NAN},
    {"W br then empty span", "font-size:16px;line-height:1.5;white-space:pre-wrap;", R"LH(Hello<br><span style="font-size:32px;line-height:1.5"></span>)LH", 24.00f, NAN},
    {"W br in span", "font-size:16px;line-height:1.5;white-space:pre-wrap;", R"LH(Hello <span style="font-size:32px;line-height:1.5">aaa<br></span>bbb)LH", 72.00f, NAN},
    {"W spaces then empty span wrap", "font-size:16px;line-height:1.5;white-space:pre-wrap;", R"LH(Lorem ipsum dolor sit amet consectetur adipiscing elit sed do   <span style="font-size:32px;line-height:1.5"></span>   eiusmod tempor incididunt ut labore)LH", 96.00f, NAN},
    {"W nested open across lines", "font-size:16px;line-height:1.5;white-space:pre-wrap;", R"LH(<span style="font-size:20px;line-height:2"><span style="font-size:12px;line-height:3">Lorem ipsum dolor sit amet consectetur adipiscing elit sed do Lorem ipsum dolor sit amet consectetur adipiscing elit sed do</span></span> x)LH", 123.00f, NAN},
    {"W center empty span", "font-size:16px;line-height:1.5;white-space:pre-wrap;text-align:center", R"LH(Hello <span style="font-size:32px;line-height:1.5"></span> x)LH", 48.00f, NAN},
    {"W right trailing diff span", "font-size:16px;line-height:1.5;white-space:pre-wrap;text-align:right", R"LH(Hello <span style="font-size:32px;line-height:1.5">big </span>)LH", 48.00f, NAN},
    {"W newline text span", "font-size:16px;line-height:1.5;white-space:pre-wrap;", R"LH(line one)LH" "\n" R"LH(<span style="font-size:32px;line-height:1.5">line two</span>)LH" "\n" R"LH(three)LH", 96.00f, NAN},
    {"W nowrap empty span", "font-size:16px;line-height:1.5;white-space:nowrap", R"LH(Hello <span style="font-size:32px;line-height:1.5"></span> x)LH", 48.00f, NAN},
    {"W pre empty span after newline", "font-size:16px;line-height:1.5;white-space:pre", R"LH(Hello)LH" "\n" R"LH(<span style="font-size:32px;line-height:1.5"></span>x)LH", 72.00f, NAN},
    {"W pre-line empty span after newline", "font-size:16px;line-height:1.5;white-space:pre-line", R"LH(Hello)LH" "\n" R"LH(<span style="font-size:32px;line-height:1.5"></span>x)LH", 72.00f, NAN},
};

int main() {
    const std::string zero = "<span style='vertical-align:0.001px'>";
    int runs = 0;
    for (const auto& r : kRows) {
        const std::string html = r.html;
        // The hanging resolver (white-space:pre-wrap, trailing-space hanging) and the legacy loop that content with an active value is
        // forced onto disagree about hung trailing spaces by design (INL-01a spans meet the same difference): such rows only run unforced.
        if (std::string(r.parent_css).find("pre-wrap") != std::string::npos) continue;
        for (int variant = 0; variant < 2; ++variant) {
            const std::string forced = variant == 0 ? zero + "</span>" + html : zero + html + "</span>";
            fixture f(r.parent_css, forced);
            ++runs;
            const std::string name = std::string(r.name) + (variant == 0 ? " [empty valign span in front]" : " [wrapped in a valign span]");
            check(f.height("c"), r.height, name + " #c height");
            if (!std::isnan(r.icon_top)) check(f.top("i"), r.icon_top, name + " #i top");
        }
    }
    // A document without an active value never asks the host for font metrics (it never resolves a middle / text-* value either).
    {
        fixture f("font-size:16px;line-height:20px", "Hello <span style='font-size:30px;vertical-align:super'>x</span> <span style='vertical-align:10px'>y</span> <span style='vertical-align:50%'>z</span> w");
        REQUIRE(g_metric_calls == 0);
        fixture g("font-size:16px;line-height:20px", "Hello <span style='font-size:30px;vertical-align:middle'>x</span> w");
        REQUIRE(g_metric_calls == 1);   // exactly the parent font, once
        fixture h("font-size:16px;line-height:20px", "a <span style='vertical-align:middle'>x</span> <span style='vertical-align:text-top'>y</span> <span style='vertical-align:middle;font-size:30px'>z</span> b");
        REQUIRE(g_metric_calls == 1);   // one distinct parent font (Arial 16), asked once per layout
    }
    // vertical-align never changes a width: intrinsic max-content of an inline-block holding a shifted span.
    {
        fixture plain("font-size:16px;line-height:20px", "<span id='ib' style='display:inline-block'>ab<span>cd</span>ef</span>");
        fixture shifted("font-size:16px;line-height:20px", "<span id='ib' style='display:inline-block'>ab<span style='vertical-align:super'>cd</span>ef</span>");
        check(aether_layout_box_get_border_box(shifted.box("ib")).width, aether_layout_box_get_border_box(plain.box("ib")).width, "super span: same shrink-to-fit width");
    }
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::printf("PASS vertical-align forced path: %d LH-02b rows x2 variants, 0 / 1 font metrics calls, intrinsic width unchanged\n", runs);
    return 0;
}
