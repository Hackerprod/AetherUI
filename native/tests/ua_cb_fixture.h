// UA-CB shared test fixture: parse HTML, resolve the UA defaults + an author sheet, lay out with the Arial-like host
// double of test_inline_flex.cpp (A = round(.9053 s), D = round(.2119 s), width = chars * size / 2).
#pragma once
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include <aether/aether_contextual_layout.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#define REQUIRE(condition) do { if (!(condition)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); std::abort(); } } while (false)

static aether_text_metrics_t ua_cb_host(const char* text, const aether_computed_style_t* style, float used, float max_width, void*) {
    (void)max_width;
    const float size = style->font_size;
    const float a = std::floor(.9053f * size + .5f), d = std::floor(.2119f * size + .5f), g = std::floor(.0327f * size + .5f);
    const float height = used < 0.f ? a + d + g : used;
    const float baseline = a + std::floor((height - (a + d)) / 2.f);
    const std::string s = text ? text : "";
    if (s.empty()) return {0.f, height, baseline};
    return {static_cast<float>(s.size()) * size * .5f, height, baseline};
}

struct ua_cb_page {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t map{};
    aether_style_revision_t revision{};
    aether_layout_engine_t engine{}; aether_layout_result_t layout{};
    float environment_dpi = 1.f;
    ua_cb_page(const std::string& body_html, const std::string& css, float dpi = 1.f) {
        REQUIRE(aether_doc_create(&doc) == AETHER_OK);
        environment_dpi = dpi;
        const auto html = std::string("<!doctype html><html><body>") + body_html + "</body></html>";
        REQUIRE(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK);
        aether_style_runtime_options_t options{};
        aether_style_environment_t environment{800 * dpi, 600 * dpi, dpi, 16 * dpi, 0, 0, 0};
        REQUIRE(aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime) == AETHER_OK);
        int64_t sheet;
        REQUIRE(aether_style_runtime_add_stylesheet(runtime, aether_style_runtime_defaults_css(), 0, "ua", &sheet, nullptr) == AETHER_OK);
        const auto source = std::string("body{margin:0;font-family:Arial}") + css;
        REQUIRE(aether_style_runtime_add_stylesheet(runtime, source.c_str(), 2, "author", &sheet, nullptr) == AETHER_OK);
        resolve_and_layout();
    }
    void resolve_and_layout() {
        if (layout) { aether_layout_result_destroy(layout); layout = nullptr; }
        if (engine) { aether_layout_destroy(engine); engine = nullptr; }
        if (map) { aether_style_map_destroy(map); map = nullptr; }
        aether_style_update_t* updates{};
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        REQUIRE(count >= 0); aether_style_updates_free(updates, count);
        if (revision) { aether_style_revision_destroy(revision); revision = nullptr; }
        REQUIRE(aether_style_runtime_retain_revision(runtime, &revision) == AETHER_OK);
        REQUIRE(aether_style_revision_create_map(revision, &map) == AETHER_OK);
        REQUIRE(aether_layout_create(nullptr, nullptr, &engine) == AETHER_OK);
        aether_layout_set_contextual_text_measurer(engine, ua_cb_host, nullptr);
        aether_layout_set_text_measure_options(engine, AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
        REQUIRE(aether_layout_layout(engine, doc, map, 800 * environment_dpi, 600 * environment_dpi, nullptr, nullptr, &layout) == AETHER_OK);
    }
    aether_node_t node(const char* id) { auto n = aether_doc_get_element_by_id(doc, id); REQUIRE(n != nullptr); return n; }
    aether_layout_box_t box(const char* id) { auto b = aether_layout_result_find_primary_box(layout, node(id)); REQUIRE(b != nullptr); return b; }
    aether_rectf r(const char* id) { return aether_layout_box_get_border_box(box(id)); }
    aether_computed_style_t style(const char* id) {
        aether_computed_style_t s{};
        const auto wanted = node(id);
        bool found = false;
        for (int k = 0; k < aether_style_revision_style_count(revision); ++k) {
            aether_node_t n{};
            aether_computed_style_handle_t h{};
            uint32_t impact{};
            REQUIRE(aether_style_revision_get_style(revision, k, &n, &h, &impact) == AETHER_OK);
            if (n == wanted) { REQUIRE(aether_computed_style_copy(h, &s) == AETHER_OK); found = true; }
            aether_computed_style_handle_destroy(h);
        }
        REQUIRE(found);
        return s;
    }
    ~ua_cb_page() {
        if (layout) aether_layout_result_destroy(layout);
        if (engine) aether_layout_destroy(engine);
        if (map) aether_style_map_destroy(map);
        if (revision) aether_style_revision_destroy(revision);
        aether_style_runtime_destroy(runtime); aether_doc_destroy(doc);
    }
};
