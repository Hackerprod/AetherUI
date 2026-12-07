// LAY-01: unsupported / private-state CSS values must never fail the host pipeline.
// Drives the public C ABI exactly like a host: style runtime -> style map -> per-node computed style copy -> layout.
// Text is measured at 10 px per character, 20 px line height (deterministic). Every check stays active under NDEBUG.
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {
int failures = 0, checks = 0;
std::string active = "setup";
void check(bool ok, const char* what) {
    ++checks;
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s: %s\n", active.c_str(), what); }
}
void require(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL infrastructure %s: %s\n", active.c_str(), what); std::exit(2); }
}
aether_text_metrics_t measure(const char* text, const aether_computed_style_t*, float, void*) {
    return {10.f * static_cast<float>(std::strlen(text)), 20.f, 15.f};
}
const char* reset = "*{margin:0;padding:0;border:0;box-sizing:border-box;}html,body,div,span{display:block;}body{width:400px;}";

struct Page {
    aether_doc_t doc = nullptr; aether_style_runtime_t runtime = nullptr; aether_style_map_t map = nullptr;
    aether_layout_engine_t engine = nullptr; aether_layout_result_t layout = nullptr;
    int copy_failures = 0, layout_status = 0, resolve_status = 0;
    Page(const std::string& html, const std::string& css) {
        require(aether_doc_create(&doc) == AETHER_OK, "doc");
        require(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK, "parse");
        aether_style_runtime_options_t options{};
        aether_style_environment_t env{640, 480, 1, 16, 0, 0, 0};
        require(aether_style_runtime_create(&options, &env, nullptr, nullptr, &runtime) == AETHER_OK, "runtime");
        const std::string sheet = std::string(reset) + css;
        int64_t id = 0;
        require(aether_style_runtime_add_stylesheet(runtime, sheet.c_str(), 0, "lay01.css", &id, nullptr) == AETHER_OK, "sheet");
        aether_style_update_t* updates = nullptr;
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        resolve_status = count < 0 ? count : 0;
        if (count >= 0) aether_style_updates_free(updates, count);
        require(count >= 0, "resolve subtree (a style value must never fail the resolution)");
        require(aether_style_runtime_create_resolved_style_map(runtime, doc, &map) == AETHER_OK, "style map");
        require(aether_layout_create(measure, nullptr, &engine) == AETHER_OK, "engine");
        layout_status = aether_layout_layout(engine, doc, map, 640, 480, nullptr, nullptr, &layout);
        // The host reads one flat computed style per element (StyleRuntimeInterop.ReadStyle).
        for (const char* id_name : {"p", "a", "b", "c", "d"}) {
            auto* node = aether_doc_get_element_by_id(doc, id_name);
            if (!node) continue;
            auto* handle = aether_style_map_get(map, node);
            if (!handle) { ++copy_failures; continue; }
            aether_computed_style_t flat{};
            if (aether_computed_style_copy(handle, &flat) != AETHER_OK) ++copy_failures; else aether_computed_style_free(&flat);
            aether_computed_style_handle_destroy(handle);
        }
    }
    ~Page() {
        if (layout) aether_layout_result_destroy(layout);
        aether_layout_destroy(engine); aether_style_map_destroy(map);
        aether_style_runtime_destroy(runtime); aether_doc_destroy(doc);
    }
    aether_rectf rect(const char* id) const {
        auto* node = aether_doc_get_element_by_id(doc, id);
        auto* box = node && layout ? aether_layout_result_find_primary_box(layout, node) : nullptr;
        if (!box) return {NAN, NAN, NAN, NAN};
        return aether_layout_box_get_border_box(box);
    }
};
bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }
void expect(const Page& page, const char* id, float x, float y, float w, float h) {
    const auto r = page.rect(id);
    const bool ok = near(r.x, x) && near(r.y, y) && near(r.width, w) && near(r.height, h);
    if (!ok) std::fprintf(stderr, "  %s %s actual %g,%g %gx%g expected %g,%g %gx%g\n", active.c_str(), id, r.x, r.y, r.width, r.height, x, y, w, h);
    check(ok, id);
}
void ok_page(const Page& page) {
    check(page.layout_status == AETHER_OK, "layout status OK");
    check(page.copy_failures == 0, "computed style copy OK for every element");
}

// One element per case: the declaration under test sits next to supported declarations.
void drop_matrix() {
    const char* decls[] = {
        "width:max-content", "width:min-content", "width:fit-content", "min-width:max-content", "max-width:min-content",
        "flex-basis:max-content", "flex-basis:min(100%,120px)", "flex:1 1 fit-content", "order:2", "order:-3", "order:var(--none,1)",
        "direction:rtl", "writing-mode:vertical-rl", "width:fit-content(50%)", "width:stretch", "width:-webkit-fill-available",
        "display:grid", "display:ruby", "display:flow-root", "position:sticky;top:0", "float:left", "overflow:overlay", "aspect-ratio:16/9",
        "gap:calc(1px + 2%)", "inset:0", "z-index:auto", "min-height:100svh", "grid-template-columns:1fr 1fr", "transform:perspective(100px)",
        "filter:blur(2px)", "clip-path:circle(50%)", "mask:linear-gradient(red,blue)", "object-fit:cover", "content-visibility:auto",
        "columns:2", "text-wrap:balance", "font:inherit", "width:calc(1e38px*10)", "margin:1e30px", "font-size:calc(1e38px*10)",
    };
    for (const char* declaration : decls) {
        active = std::string("drop ") + declaration;
        const std::string css = std::string("#p{display:flex;width:300px;}#a{") + declaration + ";height:20px;color:#123456;}#b{width:50px;height:20px;}";
        Page page("<body><div id='p'><div id='a'>aa bb</div><div id='b'>x</div></div></body>", css);
        ok_page(page);
        const auto r = page.rect("b");
        check(std::isfinite(r.x) && std::isfinite(r.width), "sibling box exists");
    }
}
void intrinsic_widths() {
    active = "intrinsic widths";
    const std::string html = "<body><div id='p'><div id='a'>aa bb cc</div><div id='b'>aa bb cc</div><div id='c'>aa bb cc</div></div></body>";
    {   // block boxes in a 400 px container; text "aa bb cc" = 80 px max-content, 20 px min-content (widest word)
        Page page(html, "#a{width:max-content;}#b{width:min-content;}#c{width:fit-content;}");
        ok_page(page);
        expect(page, "a", 0, 0, 80, 20); expect(page, "b", 0, 20, 20, 60); expect(page, "c", 0, 80, 80, 20);
    }
    {   // legacy -webkit- spellings are aliases
        Page page(html, "#a{width:-webkit-max-content;}#b{width:-webkit-min-content;}#c{width:-webkit-fit-content;}");
        ok_page(page);
        expect(page, "a", 0, 0, 80, 20); expect(page, "b", 0, 20, 20, 60); expect(page, "c", 0, 80, 80, 20);
    }
    {   // fit-content clamps to the available width; min/max-width keywords
        Page page(html, "#p{width:50px;}#a{width:fit-content;}#b{width:100px;min-width:max-content;}#c{width:100px;max-width:min-content;}");
        ok_page(page);
        expect(page, "a", 0, 0, 50, 40); expect(page, "b", 0, 40, 100, 20); expect(page, "c", 0, 60, 20, 60);
    }
}
void order_in_flex() {
    active = "order";
    const std::string html = "<body><div id='p'><div id='a'></div><div id='b'></div><div id='c'></div><div id='d'></div></div></body>";
    const std::string base = "#p{display:flex;width:400px;}#a{width:10px;height:5px;}#b{width:20px;height:5px;}#c{width:30px;height:5px;}#d{width:40px;height:5px;}";
    {   Page page(html, base + "#a{order:2;}#b{order:1;}#c{order:0;}#d{order:-1;}");
        ok_page(page);
        expect(page, "d", 0, 0, 40, 5); expect(page, "c", 40, 0, 30, 5); expect(page, "b", 70, 0, 20, 5); expect(page, "a", 90, 0, 10, 5); }
    {   // ties keep document order (stable)
        Page page(html, base + "#a{order:1;}#b{order:1;}#c{order:0;}#d{order:1;}");
        ok_page(page);
        expect(page, "c", 0, 0, 30, 5); expect(page, "a", 30, 0, 10, 5); expect(page, "b", 40, 0, 20, 5); expect(page, "d", 60, 0, 40, 5); }
    {   // row-reverse applies after ordering: sequence c,d,b,a (orders 0,0,1,2) runs from the right edge
        Page page(html, base + "#p{flex-direction:row-reverse;}#a{order:2;}#b{order:1;}");
        ok_page(page);
        expect(page, "c", 370, 0, 30, 5); expect(page, "d", 330, 0, 40, 5); expect(page, "b", 310, 0, 20, 5); expect(page, "a", 300, 0, 10, 5); }
    {   // column
        Page page(html, base + "#p{flex-direction:column;}#a{order:3;}#b{order:-1;}");
        ok_page(page);
        expect(page, "b", 0, 0, 20, 5); expect(page, "c", 0, 5, 30, 5); expect(page, "d", 0, 10, 40, 5); expect(page, "a", 0, 15, 10, 5); }
    {   // wrap: lines are built from the ordered sequence d(-1),b,c,a in a 60 px line
        Page page(html, base + "#p{width:60px;flex-wrap:wrap;}#a{order:2;}#d{order:-1;}");
        ok_page(page);
        expect(page, "d", 0, 0, 40, 5); expect(page, "b", 40, 0, 20, 5); expect(page, "c", 0, 5, 30, 5); expect(page, "a", 30, 5, 10, 5); }
}
void unsupported_declaration_keeps_previous() {
    active = "cascade fallback";
    const std::string html = "<body><div id='p'><div id='a'>x</div></div></body>";
    Page page(html, "#a{width:100px;width:fit-content(50%);height:20px;height:bogus;}");
    ok_page(page);
    expect(page, "a", 0, 0, 100, 20);
}
void display_contents_outside_flex() {
    active = "display:contents outside flex";
    // Outside the bounded flex profile the wrapper behaves like any plain inline wrapper (no box); it never fails the layout.
    Page page("<body><div id='p'><div id='a'>xx</div><div id='b'>yy</div></div></body>", "#a{display:contents;}");
    ok_page(page);
    expect(page, "p", 0, 0, 400, 40);
    expect(page, "b", 0, 20, 400, 20);
}
void display_contents_block_child() {
    active = "display:contents wrapper with a block child";
    // Out-of-profile display:contents is demoted to block (get_style): the block child keeps its box.
    Page page("<body><div id='p'><div id='a'><div id='b'></div></div><div id='c'>yy</div></div></body>",
              "#a{display:contents;}#b{height:10px;}");
    ok_page(page);
    expect(page, "b", 0, 0, 400, 10);
    expect(page, "c", 0, 10, 400, 20);
    expect(page, "p", 0, 0, 400, 30);
}
void intrinsic_flex_basis_in_column() {
    active = "intrinsic flex-basis in a column container";
    // Block-axis intrinsic keywords compute to `content` (Chrome): the item is as tall as its content, never a failure.
    const std::string html = "<body><div id='p'><div id='a'>aa bb cc</div><div id='b'>aa bb cc</div></div></body>";
    for (const char* direction : {"column", "column-reverse"}) {
        for (const char* basis : {"flex-basis:max-content", "flex-basis:min-content", "flex-basis:fit-content", "flex:0 0 min-content",
                                  "flex:0 0 max-content", "flex:1 1 fit-content"}) {
            active = std::string("column ") + direction + " " + basis;
            Page page(html, std::string("#p{display:flex;width:300px;flex-direction:") + direction + ";}#a{" + basis + ";}");
            ok_page(page);
            const auto a = page.rect("a");
            check(near(a.height, 20) && near(a.width, 300), "item height = content height (20), stretched width");
            const auto b = page.rect("b");
            check(near(b.height, 20), "sibling laid out");
        }
    }
    active = "nested column";
    Page page("<body><div id='p'><div id='c'><div id='a'>aa bb cc</div></div></div></body>",
              "#p{display:flex;flex-direction:column;width:300px;}#c{display:flex;flex-direction:column;}#a{flex-basis:max-content;}");
    ok_page(page);
    expect(page, "a", 0, 0, 300, 20);
}
void flat_copy_projection() {
    active = "flat copy projection";
    // aether_computed_style_copy projects private measure state neutrally: NaN placeholders become the initial value.
    Page page("<body><div id='a'>aa</div></body>", "#a{width:max-content;min-width:min-content;order:2;flex-basis:fit-content;padding-left:calc(1px + 2%);}");
    auto* handle = aether_style_map_get(page.map, aether_doc_get_element_by_id(page.doc, "a"));
    require(handle != nullptr, "handle");
    aether_computed_style_t flat{};
    check(aether_computed_style_copy(handle, &flat) == AETHER_OK, "copy OK");
    check(!std::isnan(flat.width.value) && !std::isnan(flat.min_width.value) && !std::isnan(flat.flex_basis.length.value) &&
          !std::isnan(flat.padding.left.value), "no NaN placeholder leaks into the flat copy");
    check(flat.width.unit == aether_css_length_auto().unit, "intrinsic width projects as auto");
    aether_computed_style_free(&flat);
    aether_computed_style_handle_destroy(handle);
}
}  // namespace

int main() {
    drop_matrix(); intrinsic_widths(); order_in_flex(); unsupported_declaration_keeps_previous(); display_contents_outside_flex();
    display_contents_block_child(); intrinsic_flex_basis_in_column(); flat_copy_projection();
    std::printf("lay01-robust: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
