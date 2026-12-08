// TABLES T2: per-cell measurement cache + performance guard. Every table measures each of its cells ONCE per layout result (the
// column constraints are cached by table node), however many times its widths are asked for: the used-width computation, the
// column distribution, the min/max contribution of a nested table to its cell and a shrink-to-fit parent all share them.
// The guard counts host text-measure calls (a deterministic proxy for time):
//   * a wide table (200 rows x 8 columns, text in every cell) must cost a constant number of measure calls per cell (linear growth);
//   * nested tables must stay LINEAR: the calls per innermost cell may not grow with the nesting depth (a quadratic / exponential
//     re-measure of nested tables multiplies the cost by the depth or by 2^depth).
#include <aether/aether.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

static long measure_calls = 0;
static aether_text_metrics_t measure_text(const char* text, const aether_computed_style_t*, float, void*) {
    ++measure_calls;
    return {static_cast<float>(std::strlen(text)) * 8.f, 16.f, 12.f};
}

static double layout_cost(const std::string& html, const std::string& css, long& calls, double& seconds) {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t styles{}; aether_layout_engine_t engine{}; aether_layout_result_t result{};
    if (aether_doc_create(&doc) != AETHER_OK || aether_doc_parse_html(doc, html.c_str()) != AETHER_OK) std::abort();
    aether_style_runtime_options_t options{};
    aether_style_environment_t environment{1000.f, 800.f, 1.f, 16.f, 0, 0, 0};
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
    measure_calls = 0;
    const auto begin = std::chrono::steady_clock::now();
    if (aether_layout_layout(engine, doc, styles, 1000.f, 800.f, nullptr, nullptr, &result) != AETHER_OK) std::abort();
    seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    calls = measure_calls;
    aether_layout_result_destroy(result); aether_layout_destroy(engine); aether_style_map_destroy(styles);
    aether_style_runtime_destroy(runtime); aether_doc_destroy(doc);
    return static_cast<double>(calls);
}

static std::string nested(int depth) {   // 3x2 table; its first cell holds the next level, the others hold text
    if (depth == 0) return "leaf";
    const std::string inner = nested(depth - 1);
    return "<table><tr><td>" + inner + "</td><td>aa bb</td></tr><tr><td>cc dd</td><td>ee ff</td></tr></table>";
}

int main() {
    int failures = 0;
    const auto fail = [&](const char* what) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; };
    {   // wide table: the cost is linear in the number of cells (50 rows -> 200 rows must cost ~4x, a quadratic algorithm 16x)
        const auto wide = [](int rows) {
            std::string html = "<table id=t><tbody>";
            for (int r = 0; r < rows; ++r) {
                html += "<tr>";
                for (int c = 0; c < 8; ++c) html += "<td>cell " + std::to_string(r) + "x" + std::to_string(c) + " text</td>";
                html += "</tr>";
            }
            return html + "</tbody></table>";
        };
        long small_calls = 0, big_calls = 0; double small_seconds = 0, seconds = 0;
        layout_cost(wide(50), "table{width:100%}", small_calls, small_seconds);
        layout_cost(wide(200), "table{width:100%}", big_calls, seconds);
        const double ratio = static_cast<double>(big_calls) / static_cast<double>(small_calls);
        std::printf("wide table: %ld calls for 400 cells, %ld for 1600 (ratio %.2f, %.2f per cell), %.3f s\n", small_calls, big_calls,
                    ratio, static_cast<double>(big_calls) / 1600.0, seconds);
        if (ratio > 4.4) fail("wide table: the measure calls grow faster than the number of cells");
        if (static_cast<double>(big_calls) / 1600.0 > 14.0) fail("wide table: measure calls per cell above 14 (cells measured repeatedly)");
        if (seconds > 20.0) fail("wide table: layout above 20 s");
    }
    {   // nested tables: calls per innermost text must not grow with the depth
        double per_leaf[6] = {};
        for (int depth = 1; depth <= 5; ++depth) {
            long calls = 0; double seconds = 0;
            layout_cost("<div id=w>" + nested(depth) + "</div>", "table{border-spacing:0}td{padding:1px}", calls, seconds);
            // the number of text cells of a depth-d nest: 3 per level + 1 innermost "leaf"
            const double texts = 3.0 * depth + 1.0;
            per_leaf[depth] = static_cast<double>(calls) / texts;
            std::printf("nested depth %d: %ld calls, %.2f per text cell, %.3f s\n", depth, calls, per_leaf[depth], seconds);
        }
        if (per_leaf[5] > per_leaf[1] * 2.5 + 4.0) fail("nested tables: measure calls per text cell grow with the depth (re-measure of nested tables)");
    }
    if (failures) return 1;
    std::puts("PASS table measure cache: wide and nested tables measure each cell a constant number of times");
    return 0;
}
