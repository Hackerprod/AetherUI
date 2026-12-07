// LH-01: contextual text measurement and `line-height: normal`.
// Pins the opt-in contract of aether_layout_set_text_measure_options (ABI 0.41) and the engine side of
// "host text measurement honours line-height like Chrome": used values, the `normal` strut, and
// baseline > height fragments (negative descent). The host double mirrors the Chrome model for Arial
// (A = round(.9053 s), D = round(.2119 s), G = round(.0327 s), baseline = A + floor((L - (A + D)) / 2)).
// Expected numbers were measured in Chrome 159 (headless, DPR 1, Arial).
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include <aether/aether_contextual_layout.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define REQUIRE(condition) do { if (!(condition)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); std::abort(); } } while (false)
static void equal(float actual, float expected, const char* what, int line) {
    if (std::fabs(actual - expected) > .01f) {
        std::fprintf(stderr, "FAIL line %d: %s expected %.3f, got %.3f\n", line, what, expected, actual); std::abort();
    }
}
#define EQ(actual, expected) equal((actual), (expected), #actual, __LINE__)

struct host_log {
    std::vector<float> used;        // every non-empty call
    std::vector<float> empty_used;  // every call with text == ""
    int empty_calls = 0;
    bool fixed = false;             // answer a fixed {height, baseline} regardless of line height
    float fixed_height = 0.f, fixed_baseline = 0.f;
    std::vector<std::pair<float, float>> sized;  // (font size, answered height) of the non-empty calls
};
struct arial { float a, d, g; };
static arial arial_metrics(float size) {
    return {std::floor(.9053f * size + .5f), std::floor(.2119f * size + .5f), std::floor(.0327f * size + .5f)};
}
static aether_text_metrics_t host(const char* text, const aether_computed_style_t* style, float used, float max_width, void* data) {
    auto& log = *static_cast<host_log*>(data);
    (void)max_width;
    const float size = style->font_size;
    const auto m = arial_metrics(size);
    const float natural = m.a + m.d + m.g;
    float height = used < 0.f ? natural : used;
    float baseline = m.a + std::floor((height - (m.a + m.d)) / 2.f);
    if (log.fixed) { height = log.fixed_height; baseline = log.fixed_baseline; }
    const std::string s = text ? text : "";
    if (s.empty()) { ++log.empty_calls; log.empty_used.push_back(used); return {0.f, height, baseline}; }
    log.used.push_back(used);
    log.sized.emplace_back(size, height);
    return {static_cast<float>(s.size()) * size * .5f, height, baseline};
}

struct fixture {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t map{};
    aether_layout_engine_t engine{}; aether_layout_result_t layout{};
    host_log log;
    // mode: 0 = legacy-style contextual double without options (today's contract), 1 = opted in.
    fixture(const char* css, const char* children, bool opt_in, bool use_host = true) {
        REQUIRE(aether_doc_create(&doc) == AETHER_OK);
        const auto html = std::string("<!doctype html><html><body><div id='p'>") + children + "</div></body></html>";
        REQUIRE(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK);
        aether_style_runtime_options_t options{};
        aether_style_environment_t environment{800, 600, 1, 16, 0, 0, 0};
        REQUIRE(aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime) == AETHER_OK);
        int64_t sheet;
        const auto source = std::string("*{display:block;margin:0;padding:0}") + css;
        aether_style_runtime_add_stylesheet(runtime, source.c_str(), 0, "lh01", &sheet, nullptr);
        aether_style_update_t* updates{};
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        REQUIRE(count >= 0); aether_style_updates_free(updates, count);
        aether_style_revision_t revision{};
        REQUIRE(aether_style_runtime_retain_revision(runtime, &revision) == AETHER_OK);
        REQUIRE(aether_style_revision_create_map(revision, &map) == AETHER_OK);
        aether_style_revision_destroy(revision);
        REQUIRE(aether_layout_create(nullptr, nullptr, &engine) == AETHER_OK);
        if (use_host) aether_layout_set_contextual_text_measurer(engine, host, &log);
        if (opt_in) aether_layout_set_text_measure_options(engine, AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
    }
    void run() {
        REQUIRE(aether_layout_layout(engine, doc, map, 800, 600, nullptr, nullptr, &layout) == AETHER_OK);
    }
    aether_layout_box_t box(const char* id) {
        return aether_layout_result_find_primary_box(layout, aether_doc_get_element_by_id(doc, id));
    }
    float height(const char* id) { return aether_layout_box_get_border_box(box(id)).height; }
    // Height of the first text fragment inside element id.
    float text_height(const char* id) {
        auto b = box(id);
        for (int i = 0; i < aether_layout_box_get_child_count(b); ++i) {
            auto c = aether_layout_box_get_child(b, i);
            if (aether_layout_box_get_kind(c) == 2) return aether_layout_box_get_height(c);
        }
        return -1.f;
    }
    ~fixture() { aether_layout_result_destroy(layout); aether_layout_destroy(engine); aether_style_map_destroy(map); aether_style_runtime_destroy(runtime); aether_doc_destroy(doc); }
};
static const char* kText = "<div id='c'>Hello</div>";
static const char* kWrap = "<div id='c'>Hello Hello Hello</div>";
static float last_used(const fixture& f) { return f.log.used.empty() ? 12345.f : f.log.used.back(); }

int main() {
    REQUIRE(AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE == 1u);
    REQUIRE((aether_abi_capabilities() & AETHER_CAPABILITY_TEXT_MEASURE_OPTIONS) == AETHER_CAPABILITY_TEXT_MEASURE_OPTIONS);
    REQUIRE(AETHER_CAPABILITY_TEXT_MEASURE_OPTIONS == (UINT64_C(1) << 9));
    REQUIRE(AETHER_ABI_VERSION_MINOR >= 41u); /* introduced in 0.41; 0.42 (P0-09 phase 2) appends the font-face API */

    // normal: the host is told (-1) and answers the natural 18px line (Chrome: 18, not 19.2/20).
    { fixture f("#c{font-size:16px;width:200px}", kText, true); f.run();
      EQ(last_used(f), -1.f); EQ(f.height("c"), 18.f); EQ(f.text_height("c"), 18.f); }
    // normal at 100px: Chrome 115, not 120/125.
    { fixture f("#c{font-size:100px;width:600px}", kText, true); f.run(); EQ(last_used(f), -1.f); EQ(f.height("c"), 115.f); }
    // unopted host: today's contract, normal arrives as 1.2 x font-size and nothing else changes.
    { fixture f("#c{font-size:16px;width:200px}", kText, false); f.run();
      EQ(last_used(f), 19.2f); EQ(f.height("c"), 19.2f); REQUIRE(f.log.empty_calls == 0); }
    // numbers and lengths arrive as used px values.
    { fixture f("#c{font-size:16px;line-height:1.2;width:200px}", kText, true); f.run(); EQ(last_used(f), 19.2f); EQ(f.height("c"), 19.2f); }
    for (const char* value : {"24px", "1.5rem", "150%", "1.5"}) {
        const auto css = std::string("#c{font-size:16px;width:60px;line-height:") + value + "}";
        { fixture f(css.c_str(), kText, true); f.run(); EQ(last_used(f), 24.f); EQ(f.height("c"), 24.f); EQ(f.text_height("c"), 24.f); }
        { fixture f(css.c_str(), kWrap, true); f.run(); EQ(f.height("c"), 72.f); }
    }
    // line-height 1: 16px -> 16 (3 lines 48), 100px -> 100 (3 lines 300), fragment height 100.
    { fixture f("#c{font-size:16px;width:60px;line-height:1}", kWrap, true); f.run(); EQ(f.height("c"), 48.f); }
    { fixture f("#c{font-size:100px;width:300px;line-height:1}", kText, true); f.run(); EQ(f.height("c"), 100.f); EQ(f.text_height("c"), 100.f); }
    { fixture f("#c{font-size:100px;width:300px;line-height:1}", kWrap, true); f.run(); EQ(f.height("c"), 300.f); }
    // wrapped normal: 3 x 18 = 54 (16px), 3 x 115 = 345 (100px).
    { fixture f("#c{font-size:16px;width:60px}", kWrap, true); f.run(); EQ(f.height("c"), 54.f); }
    { fixture f("#c{font-size:100px;width:300px}", kWrap, true); f.run(); EQ(f.height("c"), 345.f); }

    // inheritance (Chrome: <number> inherits as the number, lengths and percentages as the computed px).
    { fixture f("#p{font-size:16px;line-height:150%}#c{font-size:40px}", kText, true); f.run(); EQ(last_used(f), 24.f); EQ(f.height("c"), 24.f); }
    { fixture f("#p{font-size:16px;line-height:1.5}#c{font-size:40px}", kText, true); f.run(); EQ(last_used(f), 60.f); EQ(f.height("c"), 60.f); }
    { fixture f("#p{font-size:16px;line-height:24px}#c{font-size:40px}", kText, true); f.run(); EQ(last_used(f), 24.f); EQ(f.height("c"), 24.f); }
    { fixture f("#p{font-size:16px;line-height:1.5em}#c{font-size:40px}", kText, true); f.run(); EQ(last_used(f), 24.f); }
    { fixture f("#p{font-size:16px;line-height:2em}#c{font-size:40px}", kText, true); f.run(); EQ(last_used(f), 32.f); EQ(f.height("c"), 32.f); }
    // explicit normal on the child resets to the font's natural spacing (Chrome: 45 at 40px).
    { fixture f("#p{font-size:16px;line-height:24px}#c{font-size:40px;line-height:normal}", kText, true); f.run(); EQ(last_used(f), -1.f); EQ(f.height("c"), 45.f); }
    { fixture f("#p{font-size:16px;line-height:1.5}#c{font-size:40px;line-height:normal}", kText, true); f.run(); EQ(last_used(f), -1.f); EQ(f.height("c"), 45.f); }

    // negative descent: 100px text in 24px lines has baseline 47 > height 24. Chrome: 24 / 72, not 47 / 141.
    for (const char* value : {"24px", "1.5rem"}) {
        const auto css = std::string("#c{font-size:100px;width:300px;line-height:") + value + "}";
        { fixture f(css.c_str(), kText, true); f.run(); EQ(f.height("c"), 24.f); }
        { fixture f(css.c_str(), kWrap, true); f.run(); EQ(f.height("c"), 72.f); }
        // atomic child forces the legacy inline path (layout_inline_items / measure_inline_height).
        const char* atomic = "<div id='c'>Hello Hello Hello<span style='display:inline-block;width:0;height:0'></span></div>";
        // LH-02: Chrome measures 95 (real Arial, not only this double): the last line's strut ascent is 47 > L = 24
        // and the atom sits on the baseline, so the line is 47 + 0 tall. The earlier 72 pinned the pre-LH-02
        // top-aligned engine (known gap (b) of the LH-01 validation).
        { fixture f(css.c_str(), atomic, true); f.run(); EQ(f.height("c"), 95.f); }
    }
    { // the same through a doubled fixed answer {24, 47} (host answers independent of used)
      fixture f("#c{font-size:100px;width:300px}", kWrap, true);
      f.log.fixed = true; f.log.fixed_height = 24.f; f.log.fixed_baseline = 47.f; f.run(); EQ(f.height("c"), 72.f); }
    { // 40px in 24px lines: Chrome 24 / 26
      fixture f("#c{font-size:40px;width:300px;line-height:24px}", kText, true); f.run(); EQ(f.height("c"), 24.f); }

    // the `normal` strut: an inline formatting context without text still gets the host's natural line height.
    {
        const char* ib = "<div id='c'><span style='display:inline-block;width:10px;height:10px'></span></div>";
        { fixture f("#c{font-size:16px;width:200px}", ib, true); f.run(); EQ(f.height("c"), 18.f); REQUIRE(f.log.empty_calls >= 1);
          for (float u : f.log.empty_used) EQ(u, -1.f); }
        { fixture f("#c{font-size:16px;width:200px}", ib, false); f.run(); EQ(f.height("c"), 19.2f); REQUIRE(f.log.empty_calls == 0); }
        { fixture f("#c{font-size:16px;width:200px;line-height:24px}", ib, true); f.run(); EQ(f.height("c"), 24.f);
          // LH-02: with the opt-in the strut is an (ascent, descent) pair for every line-height, so an explicit
          // 24px line-height also asks the host once (the used value) for the strut baseline.
          REQUIRE(f.log.empty_calls >= 1); for (float u : f.log.empty_used) EQ(u, 24.f); }
    }
    // text plus an inline-block shorter than the line: line = 18 (strut and fragment), 19.2 unopted.
    {
        const char* mixed = "<div id='c'>Hello <span style='display:inline-block;width:10px;height:10px'></span></div>";
        { fixture f("#c{font-size:16px;width:200px}", mixed, true); f.run(); EQ(f.height("c"), 18.f); }
        { fixture f("#c{font-size:16px;width:200px}", mixed, false); f.run(); EQ(f.height("c"), 19.2f); }
    }
    // the option is dropped for unknown bits and ignored without a contextual measurer; a second
    // layout with the bit cleared returns to the legacy contract.
    {
        fixture f("#c{font-size:16px;width:200px}", kText, true); f.run();
        EQ(last_used(f), -1.f);
        aether_layout_set_text_measure_options(f.engine, 0);
        aether_layout_result_destroy(f.layout); f.layout = nullptr; f.log.used.clear(); f.run();
        EQ(last_used(f), 19.2f);
        aether_layout_set_text_measure_options(f.engine, 0xFFFFFFFEu);  // no known bit
        aether_layout_result_destroy(f.layout); f.layout = nullptr; f.log.used.clear(); f.run();
        EQ(last_used(f), 19.2f);
        aether_layout_set_text_measure_options(nullptr, 1u);  // must not crash
    }
    std::puts("text measure normal line-height PASS");
    return 0;
}
