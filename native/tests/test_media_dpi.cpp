// DPI-01: media queries compare CSS (logical) pixels = physical viewport / dpi_scale, and the
// resolution / device-pixel-ratio features read env.dpi_scale. The environment viewport and
// root font size are PHYSICAL (engine-owned scale). Expected numbers are what Chrome reports for
// the same page at device-pixel-ratio == dpi (cross-checked by tests/visual/fixtures/DPI-01).
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <string>
namespace {
int fails = 0;
void need(bool ok, const std::string& m) { if (!ok) { std::printf("FAIL %s\n", m.c_str()); ++fails; } }

// Returns the flat computed width (physical px) of #a, or -1 on failure.
float width_of(const std::string& css, float logical_w, float logical_h, float dpi) {
    aether_doc_t doc{}; aether_style_runtime_t rt{}; aether_style_map_t map{};
    aether_style_environment_t env{round(logical_w * dpi), round(logical_h * dpi), 1, 16, 0, 0, 0};
    env.dpi_scale = dpi; env.root_font_size = 16 * dpi;
    aether_doc_create(&doc);
    aether_doc_parse_html(doc, "<html><body><div id='a'></div></body></html>");
    aether_style_runtime_options_t o{};
    if (aether_style_runtime_create(&o, &env, nullptr, nullptr, &rt) != AETHER_OK) { need(false, "create"); return -1; }
    int64_t sheet = 0;
    std::string s = "html,body,div{display:block;margin:0;padding:0;border:0}#a{width:50px}" + css;
    aether_style_runtime_add_stylesheet(rt, s.c_str(), 0, "x.css", &sheet, nullptr);
    aether_style_update_t* u = nullptr;
    int n = aether_style_runtime_resolve_subtree(rt, aether_doc_get_document_element(doc), &u);
    aether_style_updates_free(u, n);
    aether_style_runtime_create_resolved_style_map(rt, doc, &map);
    auto h = aether_style_map_get(map, aether_doc_get_element_by_id(doc, "a"));
    aether_computed_style_t st{}; aether_computed_style_copy(h, &st);
    const float w = st.width.value;
    aether_computed_style_free(&st);
    aether_style_map_destroy(map); aether_style_runtime_destroy(rt); aether_doc_destroy(doc);
    return w;
}
// Width is 50 logical px unless the media rule matches (then 100 logical px). Returns true if it matched.
bool matches(const std::string& query, float logical_w, float logical_h, float dpi) {
    const float w = width_of("@media " + query + "{#a{width:100px}}", logical_w, logical_h, dpi);
    const bool matched = std::fabs(w - 100 * dpi) < 0.01f;
    need(matched || std::fabs(w - 50 * dpi) < 0.01f, query + " width unexpected " + std::to_string(w));
    return matched;
}
void expect(const char* q, float lw, float lh, float dpi, bool want) {
    const bool got = matches(q, lw, lh, dpi);
    need(got == want, std::string(q) + " @" + std::to_string(lw) + "x" + std::to_string(lh) + " dpr " + std::to_string(dpi) +
                      " expected " + (want ? "match" : "no match"));
}

// DPI-01 B2: background-size / background-position px were scaled twice at dpi != 1 (20px tile -> 80 at dpr 2).
// Chrome at dpr D paints a 20px tile as 20*D device px, offset 10px as 10*D.
void expect_background(float dpi, const std::string& css, float size_x, float size_y, float pos_x, float pos_y) {
    aether_doc_t doc{}; aether_style_runtime_t rt{}; aether_style_map_t map{};
    aether_style_environment_t env{round(500 * dpi), round(400 * dpi), 1, 16, 0, 0, 0};
    env.dpi_scale = dpi; env.root_font_size = 16 * dpi;
    aether_doc_create(&doc);
    aether_doc_parse_html(doc, "<html><body><div id='a'></div></body></html>");
    aether_style_runtime_options_t o{};
    aether_style_runtime_create(&o, &env, nullptr, nullptr, &rt);
    int64_t sheet = 0;
    std::string s = "html,body,div{display:block;margin:0;padding:0;border:0}#a{width:50px;height:50px;" + css + "}";
    aether_style_runtime_add_stylesheet(rt, s.c_str(), 0, "x.css", &sheet, nullptr);
    aether_style_update_t* u = nullptr;
    int n = aether_style_runtime_resolve_subtree(rt, aether_doc_get_document_element(doc), &u);
    aether_style_updates_free(u, n);
    aether_style_runtime_create_resolved_style_map(rt, doc, &map);
    auto h = aether_style_map_get(map, aether_doc_get_element_by_id(doc, "a"));
    aether_computed_style_t st{}; aether_computed_style_copy(h, &st);
    const std::string what = css + " @dpr " + std::to_string(dpi);
    need(st.background_layers.count >= 1, what + " layer");
    if (st.background_layers.count >= 1) {
        const auto& l = st.background_layers.items[0];
        std::printf("%s size=%g,%g pos=%g,%g\n", what.c_str(), l.size_x.value, l.size_y.value, l.position_x.value, l.position_y.value);
        need(std::fabs(l.size_x.value - size_x) < 0.01f, what + " size_x");
        need(std::fabs(l.size_y.value - size_y) < 0.01f, what + " size_y");
        need(std::fabs(l.position_x.value - pos_x) < 0.01f, what + " pos_x");
        need(std::fabs(l.position_y.value - pos_y) < 0.01f, what + " pos_y");
    }
    aether_computed_style_free(&st);
    aether_style_map_destroy(map); aether_style_runtime_destroy(rt); aether_doc_destroy(doc);
}

// DPI-01 (font rounding): the flat computed font-size / line-height keep the exact physical value at a fractional dpi
// (Chrome keeps fractional computed sizes and only snaps when painting): 15px at 1.5 = 22.5, line-height 18px = 27.
void expect_font(float dpi, const std::string& css, float font, float line) {
    aether_doc_t doc{}; aether_style_runtime_t rt{}; aether_style_map_t map{};
    aether_style_environment_t env{round(500 * dpi), round(400 * dpi), 1, 16, 0, 0, 0};
    env.dpi_scale = dpi; env.root_font_size = 16 * dpi;
    aether_doc_create(&doc);
    aether_doc_parse_html(doc, "<html><body><div id='a'>x</div></body></html>");
    aether_style_runtime_options_t o{};
    aether_style_runtime_create(&o, &env, nullptr, nullptr, &rt);
    int64_t sheet = 0;
    std::string s = "html,body,div{display:block;margin:0;padding:0;border:0}#a{" + css + "}";
    aether_style_runtime_add_stylesheet(rt, s.c_str(), 0, "x.css", &sheet, nullptr);
    aether_style_update_t* u = nullptr;
    int n = aether_style_runtime_resolve_subtree(rt, aether_doc_get_document_element(doc), &u);
    aether_style_updates_free(u, n);
    aether_style_runtime_create_resolved_style_map(rt, doc, &map);
    auto h = aether_style_map_get(map, aether_doc_get_element_by_id(doc, "a"));
    aether_computed_style_t st{}; aether_computed_style_copy(h, &st);
    const std::string what = css + " @dpr " + std::to_string(dpi);
    need(std::fabs(st.font_size - font) < 0.001f, what + " font_size " + std::to_string(st.font_size));
    if (line > 0) need(std::fabs(st.line_height - line) < 0.001f, what + " line_height " + std::to_string(st.line_height));
    aether_computed_style_free(&st);
    aether_style_map_destroy(map); aether_style_runtime_destroy(rt); aether_doc_destroy(doc);
}
}
int main() {
    // Headline: logical 626 wide at dpr 1.5 is 939 physical px; min-width:700px must NOT match.
    expect("(min-width:700px)", 626, 635, 1.5f, false);
    expect("(min-width:600px)", 626, 635, 1.5f, true);
    expect("(max-width:700px)", 626, 635, 1.5f, true);
    expect("(max-width:600px)", 626, 635, 1.5f, false);
    expect("(width:626px)", 626, 635, 1.5f, true);
    expect("(min-height:640px)", 626, 635, 1.5f, false);
    expect("(max-height:640px)", 626, 635, 1.5f, true);
    expect("(min-width:700px)", 626, 635, 1.25f, false);
    expect("(min-width:700px)", 626, 635, 2.f, false);
    expect("(min-width:700px)", 800, 600, 1.5f, true);
    expect("(min-width:700px)", 626, 635, 1.f, false);
    expect("(min-width:626px)", 626, 635, 1.f, true);
    // em/rem in a media query use the initial font size (16px), not the physical root font size.
    expect("(min-width:40em)", 626, 635, 1.5f, false);   // 640 logical
    expect("(min-width:39em)", 626, 635, 1.5f, true);    // 624 logical
    expect("(min-width:40em)", 626, 635, 2.f, false);
    expect("(min-width:39em)", 626, 635, 2.f, true);
    expect("(min-width:39rem)", 626, 635, 1.25f, true);
    // composition
    expect("(min-width:600px) and (max-width:650px)", 626, 635, 1.5f, true);
    expect("(min-width:600px) and (max-width:620px)", 626, 635, 1.5f, false);
    expect("not all and (min-width:700px)", 626, 635, 1.5f, true);
    expect("screen and (min-width:700px)", 626, 635, 1.5f, false);
    // resolution / device-pixel-ratio
    expect("(min-resolution:1.5dppx)", 626, 635, 1.5f, true);
    expect("(min-resolution:2dppx)", 626, 635, 1.5f, false);
    expect("(max-resolution:1.5dppx)", 626, 635, 1.5f, true);
    expect("(max-resolution:1dppx)", 626, 635, 1.5f, false);
    expect("(resolution:2dppx)", 626, 635, 2.f, true);
    expect("(resolution:2x)", 626, 635, 2.f, true);
    expect("(resolution:2dppx)", 626, 635, 1.f, false);
    expect("(min-resolution:144dpi)", 626, 635, 1.5f, true);   // 1.5dppx = 144dpi
    expect("(min-resolution:145dpi)", 626, 635, 1.5f, false);
    expect("(min-resolution:96dpi)", 626, 635, 1.f, true);
    expect("(min-resolution:56dpcm)", 626, 635, 1.5f, true);  // 56dpcm = 1.481dppx
    expect("(min-resolution:57dpcm)", 626, 635, 1.5f, false); // 57dpcm = 1.508dppx
    expect("(-webkit-min-device-pixel-ratio:1.5)", 626, 635, 1.5f, true);
    expect("(-webkit-min-device-pixel-ratio:2)", 626, 635, 1.5f, false);
    expect("(-webkit-max-device-pixel-ratio:1.25)", 626, 635, 1.25f, true);
    expect("(-webkit-max-device-pixel-ratio:1)", 626, 635, 1.25f, false);
    expect("(-webkit-device-pixel-ratio:2)", 626, 635, 2.f, true);
    expect("(min-resolution:2dppx), (min-width:600px)", 626, 635, 1.f, true);
    // nonsense stays unmatched (unknown -> false) and does not crash
    expect("(min-resolution:foo)", 626, 635, 2.f, false);
    // background px lengths are physical = css px * dpr exactly once
    const char* bg = "background-image:linear-gradient(red,blue);background-repeat:no-repeat;background-size:20px 30px;background-position:10px 5px";
    expect_background(1.f, bg, 20, 30, 10, 5);
    expect_background(1.25f, bg, 25, 37.5f, 12.5f, 6.25f);
    expect_background(1.5f, bg, 30, 45, 15, 7.5f);
    expect_background(2.f, bg, 40, 60, 20, 10);
    // em/rem resolve against the physical font sizes (16*dpr): 2em = 2*16*2, 1rem = 16*2
    expect_background(2.f, "background-image:linear-gradient(red,blue);background-size:2em 1rem;background-position:1rem 0", 64, 32, 32, 0);
    expect_font(1.f, "font-size:15px;line-height:18px", 15, 18);
    expect_font(1.25f, "font-size:15px;line-height:18px", 18.75f, 22.5f);
    expect_font(1.5f, "font-size:15px;line-height:18px", 22.5f, 27);
    expect_font(1.5f, "font-size:13px", 19.5f, 0);
    expect_font(2.f, "font-size:15px;line-height:18px", 30, 36);
    expect_font(1.25f, "font-size:1.1rem", 22, 0);    // 1.1 * (16 * 1.25)
    std::printf("fails=%d\n", fails);
    return fails ? 1 : 0;
}
