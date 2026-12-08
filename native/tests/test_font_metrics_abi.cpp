// V1a (ABI 0.48): aether_layout_set_font_metrics / AETHER_CAPABILITY_FONT_METRICS. Version, capability bit, struct layout, setter
// rules (NULL clears, INVALID_STATE during a layout, NULL engine) and the engine helper layout_font_metrics: one host call per distinct
// font and layout call, the documented fallbacks (callback absent, error status, NaN, zero) and the 0.56 x ascent x-height of
// Blink simple_font_data.cc:165. The layout consumer (vertical-align) is covered by test_valign_inline.
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include "../src/layout/layout_types.h"
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static int failures = 0;
#define EXPECT(cond, ...) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); std::fprintf(stderr, __VA_ARGS__); std::fputc(10, stderr); ++failures; } } while (0)

static_assert(sizeof(aether_font_metrics_t) == 16, "font metrics struct size");
static_assert(offsetof(aether_font_metrics_t, ascent) == 4 && offsetof(aether_font_metrics_t, descent) == 8 &&
              offsetof(aether_font_metrics_t, x_height) == 12, "font metrics struct layout");
static_assert(AETHER_CAPABILITY_FONT_METRICS == (UINT64_C(1) << 12), "font metrics capability bit");
static_assert(AETHER_ABI_VERSION_MINOR >= 48u, "ABI 0.48 or newer (>= on purpose: 0.49 only appends)");

static int g_calls = 0;
static int g_mode = 0;   // 0 ok, 1 error status, 2 NaN, 3 zero, 4 negative x only, 5 small struct
static uint32_t g_seen_size = 0;
static aether_status_t metrics_fn(const aether_computed_style_t* style, aether_font_metrics_t* out, void*) {
    ++g_calls;
    g_seen_size = out->size;
    switch (g_mode) {
    case 1: return AETHER_ERROR_INVALID_STATE;
    case 2: out->ascent = NAN; out->descent = NAN; out->x_height = NAN; return AETHER_OK;
    case 3: out->ascent = out->descent = out->x_height = 0.f; return AETHER_OK;
    case 4: out->ascent = 15.f; out->descent = 4.f; out->x_height = -1.f; return AETHER_OK;
    default: break;
    }
    out->ascent = std::floor(style->font_size * .9f + .5f);
    out->descent = std::floor(style->font_size * .2f + .5f);
    out->x_height = style->font_size * .51f;
    return AETHER_OK;
}
// Contextual text measurer double: A = round(.9 s), D = round(.2 s), gap = 1 for 16 px (so the `normal` strut baseline is A + 0).
static aether_text_metrics_t text_fn(const char*, const aether_computed_style_t* style, float used, float, void*) {
    const float a = std::floor(style->font_size * .9f + .5f), d = std::floor(style->font_size * .2f + .5f), g = style->font_size == 16.f ? 1.f : 0.f;
    const float height = used < 0.f ? a + d + g : used;
    return {0.f, height, a + std::floor((height - (a + d)) / 2.f)};
}
static aether_status_t during_layout_status = AETHER_OK;
static aether_layout_engine_t g_engine = nullptr;
static aether_text_metrics_t reentrant_text(const char* t, const aether_computed_style_t* s, float u, float w, void* d) {
    during_layout_status = aether_layout_set_font_metrics(g_engine, nullptr, nullptr);
    return text_fn(t, s, u, w, d);
}

// Real snapshots: one layout of five elements gives valid BoxStyleSnapshots (the helper copies the style for the callback).
struct page_s {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t map{}; aether_layout_result_t layout{};
    aether_layout_engine_t engine{};
    explicit page_s(aether_layout_engine_t e) : engine(e) {
        EXPECT(aether_doc_create(&doc) == AETHER_OK, "doc");
        EXPECT(aether_doc_parse_html(doc, "<html><body>"
            "<div id=a style='font-family:Arial;font-size:20px'>x</div><div id=b style='font-family:Arial;font-size:30px'>x</div>"
            "<div id=c style='font-family:Inter;font-size:20px'>x</div><div id=d style='font-family:Arial;font-size:20px;font-weight:700'>x</div>"
            "<div id=e style='font-family:Arial;font-size:16px'>x</div></body></html>") == AETHER_OK, "parse");
        aether_style_environment_t environment{800, 600, 1, 16, 0, 0, 0};
        EXPECT(aether_style_runtime_create(nullptr, &environment, nullptr, nullptr, &runtime) == AETHER_OK, "runtime");
        int64_t sheet;
        EXPECT(aether_style_runtime_add_stylesheet(runtime, "html,body,div{display:block}", 0, "v1a", &sheet, nullptr) == AETHER_OK, "sheet");
        aether_style_update_t* updates{};
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        aether_style_updates_free(updates, count);
        aether_style_revision_t revision{};
        EXPECT(aether_style_runtime_retain_revision(runtime, &revision) == AETHER_OK && aether_style_revision_create_map(revision, &map) == AETHER_OK, "map");
        aether_style_revision_destroy(revision);
        EXPECT(aether_layout_layout(engine, doc, map, 800, 600, nullptr, nullptr, &layout) == AETHER_OK, "layout");
    }
    const BoxStyleSnapshot& style(const char* id) const {
        auto* box = aether_layout_result_find_primary_box(layout, aether_doc_get_element_by_id(doc, id));
        if (!box) { std::fprintf(stderr, "no box for %s\n", id); std::abort(); }
        return box->style;
    }
    ~page_s() { aether_layout_result_destroy(layout); aether_style_map_destroy(map); aether_style_runtime_destroy(runtime); aether_doc_destroy(doc); }
};

int main() {
    EXPECT((aether_abi_capabilities() & AETHER_CAPABILITY_FONT_METRICS) == AETHER_CAPABILITY_FONT_METRICS, "capability bit 12 advertised");
    EXPECT(AETHER_ABI_VERSION_GET_MINOR(aether_abi_version()) >= 48u, "runtime reports ABI 0.48 or newer (0.49 only appends)");
    EXPECT(aether_layout_set_font_metrics(nullptr, metrics_fn, nullptr) == AETHER_ERROR_NULL_ARG, "NULL engine");

    aether_layout_engine_t engine = nullptr;
    if (aether_layout_create(nullptr, nullptr, &engine) != AETHER_OK) { std::fprintf(stderr, "layout create failed\n"); return 2; }
    g_engine = engine;
    aether_layout_set_contextual_text_measurer(engine, text_fn, nullptr);
    aether_layout_set_text_measure_options(engine, AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
    EXPECT(aether_layout_set_font_metrics(engine, metrics_fn, nullptr) == AETHER_OK, "set");

    page_s page(engine);
    {   // one host call per distinct font; the engine passes a versioned struct
        g_mode = 0; g_calls = 0;
        const auto a = layout_font_metrics(engine, page.style("a"));
        const auto again = layout_font_metrics(engine, page.style("a"));
        EXPECT(g_calls == 1, "same font twice = 1 call (got %d)", g_calls);
        EXPECT(g_seen_size == sizeof(aether_font_metrics_t), "engine sets out->size (got %u)", g_seen_size);
        EXPECT(a.ascent == 18.f && a.descent == 4.f && std::fabs(a.x_height - 10.2f) < 1e-4f && again.ascent == a.ascent, "values pass through unchanged (%.2f %.2f %.4f)", a.ascent, a.descent, a.x_height);
        (void)layout_font_metrics(engine, page.style("b"));
        (void)layout_font_metrics(engine, page.style("c"));
        (void)layout_font_metrics(engine, page.style("d"));
        EXPECT(g_calls == 4, "size, family and weight are part of the key (got %d)", g_calls);
    }
    {   // the cache is per layout call
        engine->font_metrics_cache.clear();
        g_calls = 0;
        (void)layout_font_metrics(engine, page.style("a"));
        EXPECT(g_calls == 1, "cleared cache asks again (got %d)", g_calls);
    }
    {   // fallbacks: the `normal` strut gives ascent / descent, 0.56 x ascent the x-height (16 px: A = 14, D = 3, gap 1 -> baseline 14, height 18)
        for (int mode : {1, 2, 3}) {
            engine->font_metrics_cache.clear(); g_mode = mode; g_calls = 0;
            const auto m = layout_font_metrics(engine, page.style("e"));
            EXPECT(g_calls == 1, "mode %d asked once", mode);
            EXPECT(m.ascent == 14.f && m.descent == 4.f, "mode %d falls back to the normal strut (A=%.2f D=%.2f)", mode, m.ascent, m.descent);
            EXPECT(std::fabs(m.x_height - 0.56f * 14.f) < 1e-4f, "mode %d x-height = 0.56 x ascent (%.4f)", mode, m.x_height);
        }
        engine->font_metrics_cache.clear(); g_mode = 4; g_calls = 0;
        const auto partial = layout_font_metrics(engine, page.style("e"));
        EXPECT(partial.ascent == 15.f && partial.descent == 4.f && std::fabs(partial.x_height - 0.56f * 15.f) < 1e-4f,
               "a missing x-height alone falls back to 0.56 x the host ascent (%.3f %.3f %.3f)", partial.ascent, partial.descent, partial.x_height);
        // no callback at all: same fallback, zero calls
        EXPECT(aether_layout_set_font_metrics(engine, nullptr, nullptr) == AETHER_OK, "NULL clears");
        g_calls = 0;
        const auto none = layout_font_metrics(engine, page.style("e"));
        EXPECT(g_calls == 0 && none.ascent == 14.f && none.descent == 4.f, "no callback -> strut fallback, no call");
    }
    {   // INVALID_STATE while a layout is in progress (the text measurer re-enters the setter during the layout call)
        aether_doc_t doc{};
        EXPECT(aether_doc_create(&doc) == AETHER_OK, "doc");
        EXPECT(aether_doc_parse_html(doc, "<html><body><p>x</p></body></html>") == AETHER_OK, "parse");
        aether_style_runtime_t runtime{};
        aether_style_environment_t environment{800, 600, 1, 16, 0, 0, 0};
        EXPECT(aether_style_runtime_create(nullptr, &environment, nullptr, nullptr, &runtime) == AETHER_OK, "runtime");
        aether_style_update_t* updates{};
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        aether_style_updates_free(updates, count);
        aether_style_revision_t revision{};
        aether_style_map_t map{};
        EXPECT(aether_style_runtime_retain_revision(runtime, &revision) == AETHER_OK && aether_style_revision_create_map(revision, &map) == AETHER_OK, "map");
        aether_style_revision_destroy(revision);
        aether_layout_set_contextual_text_measurer(engine, reentrant_text, nullptr);
        aether_layout_result_t layout{};
        EXPECT(aether_layout_layout(engine, doc, map, 800, 600, nullptr, nullptr, &layout) == AETHER_OK, "layout");
        EXPECT(during_layout_status == AETHER_ERROR_INVALID_STATE, "setter during layout -> INVALID_STATE (got %d)", during_layout_status);
        aether_layout_result_destroy(layout);
        aether_style_map_destroy(map); aether_style_runtime_destroy(runtime); aether_doc_destroy(doc);
    }
    aether_layout_destroy(engine);
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("PASS font metrics ABI 0.48: capability bit 12, 16-byte versioned struct, setter rules, one call per font, documented fallbacks");
    return 0;
}
