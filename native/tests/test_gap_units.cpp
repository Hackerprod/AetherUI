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
struct Page {
    aether_doc_t doc{}; aether_style_runtime_t rt{}; aether_style_map_t map{};
    aether_style_environment_t env{1280, 720, 1, 16, 0, 0, 0};
    int64_t sheet = 0;
    Page(const std::string& css, float dpi = 1, const char* markup = "<div id='a'><div id='c'></div></div>") {
        env.dpi_scale = dpi; env.root_font_size = 16 * dpi;
        aether_doc_create(&doc);
        std::string h = std::string("<html><body>") + markup + "</body></html>";
        aether_doc_parse_html(doc, h.c_str());
        aether_style_runtime_options_t o{};
        need(aether_style_runtime_create(&o, &env, nullptr, nullptr, &rt) == AETHER_OK, "create");
        std::string s = "html,body,div{display:block;margin:0;padding:0;border:0}" + css;
        aether_style_runtime_add_stylesheet(rt, s.c_str(), 0, "x.css", &sheet, nullptr);
        resolve();
    }
    void resolve() {
        aether_style_update_t* u = nullptr;
        int n = aether_style_runtime_resolve_subtree(rt, aether_doc_get_document_element(doc), &u);
        aether_style_updates_free(u, n);
        if (map) aether_style_map_destroy(map); map = nullptr;
        aether_style_runtime_create_resolved_style_map(rt, doc, &map);
    }
    void restyle(const std::string& css) {
        aether_style_runtime_remove_stylesheet(rt, sheet);
        std::string s = "html,body,div{display:block;margin:0;padding:0;border:0}" + css;
        aether_style_runtime_add_stylesheet(rt, s.c_str(), 0, "y.css", &sheet, nullptr);
        resolve();
    }
    void resize(float w, float h) {
        env.viewport_width = w; env.viewport_height = h;
        aether_style_update_t* u = nullptr;
        int n = aether_style_runtime_set_environment(rt, &env, aether_doc_get_document_element(doc), &u);
        aether_style_updates_free(u, n);
        if (map) aether_style_map_destroy(map); map = nullptr;
        aether_style_runtime_create_resolved_style_map(rt, doc, &map);
    }
    // GAP-01 regression: the flat aether_computed_style_t.gap (the single float the managed binding exposes as Style.Gap)
    // used to be resolved against a hard-coded 16px font / 16px root / 1920x1080 viewport. It must equal the physical px
    // that the contextual route already computes for the layout (sidecar row/column gap). Pure style-runtime test:
    // html{font-size:15px} is the document root (rem = 15px); the viewport comes from the style environment.
    void check(const char* id, const char* label, float flat, float row, float col, bool rowpct = false) {
        auto h = aether_style_map_get(map, aether_doc_get_element_by_id(doc, id));
        aether_computed_style_t st{}; aether_computed_style_copy(h, &st);
        float lh; aether_css_length r{}, c{}; uint64_t g, d, n;
        aether_computed_style_contextual_metrics(h, &lh, &r, &c, &g, &d, &n);
        std::printf("%-40s flat=%g (exp %g) row=%g%s col=%g%s (exp %g/%g)\n", label, st.gap, flat, r.value, r.unit == AETHER_CSS_UNIT_PERCENT ? "%" : r.unit == AETHER_CSS_UNIT_LINEAR ? "lin" : "", c.value,
            c.unit == AETHER_CSS_UNIT_PERCENT ? "%" : c.unit == AETHER_CSS_UNIT_LINEAR ? "lin" : "", row, col);
        need(std::fabs(st.gap - flat) < 1e-3f, std::string(label) + " flat");
        if (rowpct) {
            need(r.unit == AETHER_CSS_UNIT_PERCENT && c.unit == AETHER_CSS_UNIT_PERCENT, std::string(label) + " percent unit");
            need(std::fabs(r.value - row) < 1e-3f && std::fabs(c.value - col) < 1e-3f, std::string(label) + " percent value");
        } else { need(std::fabs(r.value - row) < 1e-3f, std::string(label) + " row"); need(std::fabs(c.value - col) < 1e-3f, std::string(label) + " col"); }
        aether_computed_style_free(&st);
    }
    ~Page() { if (map) aether_style_map_destroy(map); aether_style_runtime_destroy(rt); aether_doc_destroy(doc); }
};
}
#define H "html{font-size:15px}"
int main() {
    { Page p(H "#a{gap:1.5rem}"); p.check("a", "1.5rem", 22.5f, 22.5f, 22.5f); }
    { Page p(H "#a{gap:2em}"); p.check("a", "2em", 30, 30, 30); }
    { Page p(H "#a{font-size:20px;gap:2em}"); p.check("a", "20px 2em", 40, 40, 40); }
    { Page p(H "#a{gap:10vw}"); p.check("a", "10vw", 128, 128, 128); }
    { Page p(H "#a{gap:5vh}"); p.check("a", "5vh", 36, 36, 36); }
    { Page p(H "#a{gap:calc(1rem + 2px)}"); p.check("a", "calc(1rem+2px)", 17, 17, 17); }
    { Page p(H "#a{font-size:20px;gap:calc(1em + 2px)}"); p.check("a", "calc(1em+2px)", 22, 22, 22); }
    { Page p(H "#a{gap:10%}"); p.check("a", "10%", 0, 10, 10, true); }
    { Page p(H "#a{gap:calc(10% + 1rem)}"); p.check("a", "calc(10%+1rem)", 15, 15, 15); }
    { Page p(H "#a{column-gap:1em;row-gap:2rem;font-size:20px}"); p.check("a", "col 1em row 2rem", 20, 30, 20); }
    { Page p(H "#a{gap:1rem 2rem}"); p.check("a", "1rem 2rem", 30, 15, 30); }
    { Page p(H "#a{gap:max(1rem,10px)}"); p.check("a", "max()", 15, 15, 15); }
    { Page p(H "#a{font-size:20px}#c{font-size:10px;gap:1em}"); p.check("c", "child 1em", 10, 10, 10); }
    { Page p(H "#a{gap:1.5rem}", 2); p.check("a", "dpi2 1.5rem", 45, 45, 45); }
    { Page p(H "#a{gap:10px}", 2); p.check("a", "dpi2 10px", 20, 20, 20); }
    { Page p(H "#a{gap:10px}"); p.check("a", "10px", 10, 10, 10); }
    { Page p(H "#a{gap:1rem}"); p.check("a", "rev1 1rem", 15, 15, 15); p.restyle("html{font-size:20px}#a{gap:1rem}"); p.check("a", "rev2 html 20px", 20, 20, 20); }
    { Page p("#a{gap:10vw}"); p.check("a", "vw 1280", 128, 128, 128); p.resize(800, 600); p.check("a", "vw 800", 80, 80, 80); }
    { Page p(H "#a{gap:0}"); p.check("a", "0", 0, 0, 0); }
    { Page p("#a{gap:1rem}"); p.check("a", "default root 16", 16, 16, 16); }
    std::printf("fails=%d\n", fails);
    return fails ? 1 : 0;
}
