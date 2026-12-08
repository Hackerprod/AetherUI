// TABLES: shared harness of the table layout tests. Loads HTML, adds the engine UA sheet (layer 0) and an author sheet
// (layer 2), lays the page out at 800x600 with a text measurer that is never asked for glyphs (the fixtures have no text:
// every cell has an explicit size, so the Chrome numbers do not depend on any font) and reads boxes by element id.
#pragma once
#include <aether/aether.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace table_test {
inline int failures = 0;
inline aether_text_metrics_t measure_text(const char* text, const aether_computed_style_t*, float, void*) {
    return {static_cast<float>(std::strlen(text)) * 10.f, 12.f, 9.f};
}
struct Page {
    aether_doc_t doc{};
    aether_style_runtime_t runtime{};
    aether_style_map_t styles{};
    aether_layout_engine_t engine{};
    aether_layout_result_t result{};
    Page(const std::string& html, const std::string& css, float width = 800.f, float height = 600.f) {
        if (aether_doc_create(&doc) != AETHER_OK || aether_doc_parse_html(doc, html.c_str()) != AETHER_OK) std::abort();
        aether_style_runtime_options_t options{};
        aether_style_environment_t environment{width, height, 1.f, 16.f, 0, 0, 0};
        if (aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime) != AETHER_OK) std::abort();
        int64_t sheet = 0; int32_t rules = 0;
        if (aether_style_runtime_add_stylesheet(runtime, aether_style_runtime_defaults_css(), 0, "ua", &sheet, &rules) != AETHER_OK) std::abort();
        if (aether_style_runtime_add_stylesheet(runtime, css.c_str(), 2, "author", &sheet, &rules) != AETHER_OK) std::abort();
        aether_style_update_t* updates = nullptr;
        const int32_t count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        if (count < 0) std::abort();
        aether_style_updates_free(updates, count);
        if (aether_style_runtime_create_resolved_style_map(runtime, doc, &styles) != AETHER_OK) std::abort();
        if (aether_layout_create(measure_text, nullptr, &engine) != AETHER_OK) std::abort();
        if (aether_layout_layout(engine, doc, styles, width, height, nullptr, nullptr, &result) != AETHER_OK) std::abort();
    }
    ~Page() {
        aether_layout_result_destroy(result); aether_layout_destroy(engine); aether_style_map_destroy(styles);
        aether_style_runtime_destroy(runtime); aether_doc_destroy(doc);
    }
    // nullptr rect fields (present == false) when the element has no box.
    bool has(const char* id) {
        auto e = aether_doc_get_element_by_id(doc, id);
        return e && aether_layout_result_find_primary_box(result, e);
    }
    aether_rectf rect(const char* id) {
        auto e = aether_doc_get_element_by_id(doc, id);
        auto b = e ? aether_layout_result_find_primary_box(result, e) : nullptr;
        if (!b) { std::fprintf(stderr, "FAIL: no layout box for #%s\n", id); ++failures; return {-9999, -9999, -9999, -9999}; }
        return aether_layout_box_get_border_box(b);
    }
    // Expect x,y,w,h of #id (Chrome getBoundingClientRect numbers) within eps.
    void expect(const char* id, float x, float y, float w, float h, float eps = 0.02f) {
        const auto r = rect(id);
        if (std::fabs(r.x - x) > eps || std::fabs(r.y - y) > eps || std::fabs(r.width - w) > eps || std::fabs(r.height - h) > eps) {
            std::fprintf(stderr, "FAIL #%s: engine [%g %g %g %g] chrome [%g %g %g %g]\n", id, r.x, r.y, r.width, r.height, x, y, w, h);
            ++failures;
        }
    }
    // Cells made of inline-block boxes: the engine's line box height around an inline-block with a zero strut is not the subject of the
    // table tests (inline layout), so only the inline axis (x, width) and optionally y are compared.
    void expect_xw(const char* id, float x, float w, float eps = 0.02f) {
        const auto r = rect(id);
        if (std::fabs(r.x - x) > eps || std::fabs(r.width - w) > eps) {
            std::fprintf(stderr, "FAIL #%s: engine x=%g w=%g chrome x=%g w=%g\n", id, r.x, r.width, x, w);
            ++failures;
        }
    }
    void expect_xyw(const char* id, float x, float y, float w, float eps = 0.02f) {
        const auto r = rect(id);
        if (std::fabs(r.x - x) > eps || std::fabs(r.y - y) > eps || std::fabs(r.width - w) > eps) {
            std::fprintf(stderr, "FAIL #%s: engine [%g %g w=%g] chrome [%g %g w=%g]\n", id, r.x, r.y, r.width, x, y, w);
            ++failures;
        }
    }
};
}
