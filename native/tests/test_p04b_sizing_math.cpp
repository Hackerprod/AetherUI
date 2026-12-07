// P0-04b: percentage-bearing min()/max()/clamp()/calc() on sizing, margin, inset and gap properties.
// Public C API only (style runtime -> style map -> layout). Expected numbers are the Chrome 159 measurements
// recorded in work/P0-04b/proposal.md section 2, re-based to the 900x600 test viewport (10vw = 90).
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {
int checks = 0;
void require(bool ok, const std::string& message) {
    ++checks;
    if (!ok) { std::fprintf(stderr, "FAIL p04b-sizing-math: %s\n", message.c_str()); std::exit(1); }
}
bool near(float a, float b, float tolerance = .01f) { return std::isfinite(a) && std::fabs(a - b) < tolerance; }
constexpr float ANY = NAN;   // "do not check this component"

struct Style {
    aether_computed_style_t value{};
    explicit Style(aether_computed_style_handle_t handle) {
        require(handle != nullptr, "style handle");
        require(aether_computed_style_copy(handle, &value) == AETHER_OK, "aether_computed_style_copy stays total");
    }
    ~Style() { aether_computed_style_free(&value); }
    Style(const Style&) = delete;
    Style& operator=(const Style&) = delete;
};

struct Page {
    aether_doc_t doc{};
    aether_style_runtime_t runtime{};
    aether_style_map_t map{};
    aether_style_environment_t env{900, 600, 1, 16, 0, 0, 0};
    Page(const std::string& css, const std::string& markup, float dpi = 1, float width = 900, float height = 600) {
        env.viewport_width = width; env.viewport_height = height; env.dpi_scale = dpi;
        require(aether_doc_create(&doc) == AETHER_OK, "create document");
        const std::string html = "<html><body>" + markup + "</body></html>";
        require(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK, "parse document");
        aether_style_runtime_options_t options{};
        require(aether_style_runtime_create(&options, &env, nullptr, nullptr, &runtime) == AETHER_OK, "create runtime");
        const std::string sheet_css = "html,body,div{display:block;margin:0;padding:0;border:0}" + css;
        int64_t sheet = 0;
        require(aether_style_runtime_add_stylesheet(runtime, sheet_css.c_str(), 0, "p04b.css", &sheet, nullptr) == AETHER_OK, "add stylesheet: " + css);
        aether_style_update_t* updates = nullptr;
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        require(count > 0, "resolve subtree");
        aether_style_updates_free(updates, count);
        rebuild_map();
    }
    ~Page() {
        if (map) aether_style_map_destroy(map);
        aether_style_runtime_destroy(runtime);
        aether_doc_destroy(doc);
    }
    void rebuild_map() {
        if (map) aether_style_map_destroy(map);
        map = nullptr;
        require(aether_style_runtime_create_resolved_style_map(runtime, doc, &map) == AETHER_OK, "create style map");
    }
    void resize(float width, float height) {
        env.viewport_width = width; env.viewport_height = height;
        aether_style_update_t* updates = nullptr;
        const int count = aether_style_runtime_set_environment(runtime, &env, aether_doc_get_document_element(doc), &updates);
        require(count >= 0, "set environment");
        aether_style_updates_free(updates, count);
        rebuild_map();
    }
    aether_node_t node(const char* id) {
        auto* found = aether_doc_get_element_by_id(doc, id);
        require(found != nullptr, std::string("element ") + id);
        return found;
    }
    aether_computed_style_t style_copy(const char* id, Style*& holder) {
        holder = new Style(aether_style_map_get(map, node(id)));
        return holder->value;
    }
    // Layout must succeed (status OK); returns the border box of `id`, or content box.
    aether_rectf box(const char* id, bool content = false) {
        aether_layout_engine_t engine = nullptr;
        require(aether_layout_create(nullptr, nullptr, &engine) == AETHER_OK, "create layout engine");
        aether_layout_result_t result = nullptr;
        require(aether_layout_layout(engine, doc, map, env.viewport_width, env.viewport_height, nullptr, nullptr, &result) == AETHER_OK, "layout status OK");
        const auto b = aether_layout_result_find_primary_box(result, node(id));
        require(b != nullptr, std::string("box of ") + id);
        const auto rect = content ? aether_layout_box_get_content_box(b) : aether_layout_box_get_border_box(b);
        aether_layout_result_destroy(result);
        aether_layout_destroy(engine);
        return rect;
    }
};

std::string describe(const aether_rectf& r) {
    return "(x " + std::to_string(r.x) + " y " + std::to_string(r.y) + " w " + std::to_string(r.width) + " h " + std::to_string(r.height) + ")";
}
void expect_box(const std::string& name, const std::string& css, const std::string& markup, const char* id,
                float x, float y, float w, float h, float dpi = 1) {
    Page page(css, markup, dpi);
    const auto r = page.box(id);
    const bool ok = (std::isnan(x) || near(r.x, x)) && (std::isnan(y) || near(r.y, y)) &&
                    (std::isnan(w) || near(r.width, w)) && (std::isnan(h) || near(r.height, h));
    require(ok, name + " got " + describe(r) + " expected x " + std::to_string(x) + " y " + std::to_string(y) +
                " w " + std::to_string(w) + " h " + std::to_string(h));
}

// <div id=c><div id=k></div></div>; c is `width:Wpx` (block, at the origin), k has height 20.
void in_block(const std::string& name, float container_width, const std::string& child_css, float x, float w, float dpi = 1) {
    expect_box(name, "#c{width:" + std::to_string(static_cast<int>(container_width)) + "px}#k{height:20px;" + child_css + "}",
               "<div id='c'><div id='k'></div></div>", "k", x, ANY, w, 20 * dpi, dpi);
}

void inline_axis_blocks() {
    in_block("max-width:min(100%,28rem) at 400", 400, "max-width:min(100%,28rem)", 0, 400);
    in_block("max-width:min(100%,28rem) at 600", 600, "max-width:min(100%,28rem)", 0, 448);
    in_block("max-width:min(100%,28rem) margin auto at 800", 800, "max-width:min(100%,28rem);margin:0 auto", 176, 448);
    in_block("clamp(280px,50%,520px) at 400", 400, "width:clamp(280px,50%,520px)", 0, 280);
    in_block("clamp(280px,50%,520px) at 800", 800, "width:clamp(280px,50%,520px)", 0, 400);
    in_block("clamp(280px,50%,520px) at 1200", 1200, "width:clamp(280px,50%,520px)", 0, 520);
    in_block("max(0px,calc(100% - 500px))", 400, "width:max(0px,calc(100% - 500px))", 0, 0);
    in_block("min(100%,max(200px,calc(50% + 20px)))", 400, "width:min(100%,max(200px,calc(50% + 20px)))", 0, 220);
    in_block("min(50%,10vw,20em) em of own font", 400, "width:min(50%,10vw,20em);font-size:10px", 0, 90);
    in_block("font-size declared after width", 400, "width:min(50%,20em);font-size:5px", 0, 100);
    in_block("min-width:max(50%,300px)", 400, "width:200px;min-width:max(50%,300px)", 0, 300);
    in_block("min(100%)", 400, "width:min(100%)", 0, 400);
    in_block("border-box max-width", 400, "width:50%;max-width:min(100%,100px);padding:0 10px;box-sizing:border-box", 0, 100);
    in_block("calc(100% - 32px) stays flat", 400, "width:calc(100% - 32px)", 0, 368);
    in_block("calc(100% - min(10px,5vw))", 400, "width:calc(100% - min(10px,5vw))", 0, 390);
    in_block("uppercase function and units", 400, "width:MIN(100%,50PX)", 0, 50);
    in_block("nested calc", 400, "width:min(100%,calc(1px * 2))", 0, 2);
    in_block("calc(100% + 20px) overflows", 400, "width:calc(100% + 20px)", 0, 420);
    // percent basis is the content box of the containing block
    expect_box("basis is content box", "#c{width:400px;padding:0 50px}#k{height:20px;width:min(100%,1000px)}",
               "<div id='c'><div id='k'></div></div>", "k", 50, ANY, 400, 20);
    expect_box("nested clamp", "#c{width:400px}#m{width:clamp(100px,50%,300px)}#k{height:20px;width:min(100%,150px)}",
               "<div id='c'><div id='m'><div id='k'></div></div></div>", "k", 0, ANY, 150, 20);
    expect_box("nested clamp parent", "#c{width:400px}#m{width:clamp(100px,50%,300px)}#k{height:20px}",
               "<div id='c'><div id='m'><div id='k'></div></div></div>", "m", 0, ANY, 200, 20);
}

void dpi_scale() {
    // dpi 2: every px literal scales; percentages and the container scale with it (physical px).
    in_block("dpi 2: min(100%,100px) in 400 css px", 400, "width:min(100%,100px)", 0, 200, 2);
    {
        // font-relative units follow the same convention as the flat route (rem/em scale like any other length).
        Page flat_rem("#c{width:800px}#k{height:20px;width:28rem}", "<div id='c'><div id='k'></div></div>", 2);
        Page tree_rem("#c{width:800px}#k{height:20px;max-width:min(100%,28rem)}", "<div id='c'><div id='k'></div></div>", 2);
        const float flat_w = flat_rem.box("k").width, tree_w = tree_rem.box("k").width;
        require(near(flat_w, tree_w), "dpi 2: min(100%,28rem) equals flat 28rem (flat " + std::to_string(flat_w) + ", tree " + std::to_string(tree_w) + ")");
    }
    // The latent defect fixed together with 04b: px literals inside padding trees were not scaled at dpi != 1.
    Page padding("#c{width:400px}#k{height:10px;padding-left:max(24px,5%)}", "<div id='c'><div id='k'></div></div>", 2);
    const auto border = padding.box("k");
    const auto content = padding.box("k", true);
    require(near(content.x - border.x, 48), "dpi 2: padding-left:max(24px,5%) = 48 physical (got " + std::to_string(content.x - border.x) + ")");
    Page basis("#c{display:flex;width:400px}#k{flex:0 0 max(30px,5%);height:10px}", "<div id='c'><div id='k'></div></div>", 2);
    require(near(basis.box("k").width, 60), "dpi 2: flex-basis:max(30px,5%) = 60 physical (got " + std::to_string(basis.box("k").width) + ")");
}

void margins() {
    const std::string flow = "#c{width:400px;overflow:hidden}#k{height:20px;";
    const std::string markup = "<div id='c'><div id='k'></div></div>";
    expect_box("margin-left:max(10px,5%)", flow + "width:100px;margin-left:max(10px,5%)}", markup, "k", 20, 0, 100, 20);
    expect_box("margin-left:calc(-5% + 4px)", flow + "width:100px;margin-left:calc(-5% + 4px)}", markup, "k", -16, 0, 100, 20);
    expect_box("margin-top:min(10%,30px) uses the width basis", flow + "margin-top:min(10%,30px)}", markup, "k", 0, 30, 400, 20);
    expect_box("margin:max(16px,5%) 0", flow + "margin:max(16px,5%) 0}", markup, "k", 0, 20, 400, 20);
    expect_box("margin:max(16px,5%) 0 container height", flow + "margin:max(16px,5%) 0}", markup, "c", 0, 0, 400, 60);
    expect_box("margin:min(10%,20px) auto", flow + "width:100px;margin:min(10%,20px) auto}", markup, "k", 150, 20, 100, 20);
    expect_box("margin:0 min(10%,20px) width:min(100%,50px)", flow + "margin:0 min(10%,20px);width:min(100%,50px)}", markup, "k", 20, 0, 50, 20);
    expect_box("padding:min(10%,20px)", flow + "padding:min(10%,20px);width:100px;height:10px}", markup, "k", 0, 0, 140, 50);
    expect_box("margin shorthand with four math components", flow + "width:100px;margin:min(10%, 20px) auto 0 max(1px, 2%)}", markup, "k", 8, 20, 100, 20);
    expect_box("margin-right auto with max()", flow + "width:100px;margin-left:max(10px,5%);margin-right:auto}", markup, "k", 20, 0, 100, 20);
}

void flex_and_grid() {
    const std::string row = "#c{display:flex;width:400px}";
    const std::string markup = "<div id='c'><div id='k'></div><div id='b'></div></div>";
    expect_box("flex-basis:min(100%,120px) in 300", "#c{display:flex;width:300px}#k{flex:0 0 min(100%,120px);height:10px}", markup, "k", 0, 0, 120, 10);
    expect_box("flex item width:max(25%,60px)", row + "#k{width:max(25%,60px);height:10px;flex:none}", markup, "k", 0, 0, 100, 10);
    expect_box("flex item width:max(25%,60px) sibling offset", row + "#k{width:max(25%,60px);height:10px;flex:none}#b{height:10px}", markup, "b", 100, 0, ANY, 10);
    expect_box("flex:1 1 0 with max-width:min(30%,100px)", row + "#k{flex:1 1 0;max-width:min(30%,100px);height:10px}", markup, "k", 0, 0, 100, 10);
    expect_box("flex shrink after resolving 400", row + "#k{flex:0 1 auto;width:min(100%,500px);height:10px}#b{width:100px;flex:0 1 auto}", markup, "k", 0, 0, 320, 10);
    expect_box("flex shrink sibling", row + "#k{flex:0 1 auto;width:min(100%,500px);height:10px}#b{width:100px;flex:0 1 auto;height:10px}", markup, "b", 320, 0, 80, 10);
    expect_box("flex min-width:min(100%,80px) beats width", row + "#k{flex:0 1 auto;width:10px;min-width:min(100%,80px);height:10px}", markup, "k", 0, 0, 80, 10);
    expect_box("flex min beats max", "#c{display:flex;width:300px}#k{flex:1 1 auto;min-width:max(50%,10px);max-width:min(50%,50px);height:10px}", markup, "k", 0, 0, 150, 10);
    expect_box("flex item max-width:min(100%,50px)", row + "#k{max-width:min(100%,50px);height:10px;flex:none;width:200px}#b{height:10px}", markup, "b", 50, 0, ANY, 10);
    expect_box("flex column margin-left:max(10px,5%)", "#c{display:flex;flex-direction:column;width:400px}#k{margin-left:max(10px,5%);height:10px}", markup, "k", 20, 0, 380, 10);
    // grid: the percent basis is the grid area
    expect_box("grid item width:min(100%,150px) in 1fr", "#c{display:grid;grid-template-columns:1fr;width:400px}#k{width:min(100%,150px);height:10px}", markup, "k", 0, 0, 150, 10);
    expect_box("grid item width in 200px col", "#c{display:grid;grid-template-columns:200px 1fr;width:400px}#k{width:min(100%,150px);height:10px}", markup, "k", 0, 0, 150, 10);
    expect_box("grid item margin-left:max(10px,5%)", "#c{display:grid;grid-template-columns:200px 1fr;width:400px}#k{margin-left:max(10px,5%);height:10px}", markup, "k", 10, 0, 190, 10);
}

void absolute_and_intrinsic() {
    expect_box("abs max-width:min(100%,50px) shrink-to-fit", "#c{width:400px;height:100px;position:relative}#k{position:absolute;max-width:min(100%,50px);height:10px}#s{width:200px;height:5px}",
               "<div id='c'><div id='k'><div id='s'></div></div></div>", "k", ANY, ANY, 50, 10);
    expect_box("abs width:clamp(50px,50%,300px)", "#c{width:400px;height:300px;position:relative}#k{position:absolute;width:clamp(50px,50%,300px);height:10px}",
               "<div id='c'><div id='k'></div></div>", "k", ANY, ANY, 200, 10);
    expect_box("abs margin-left:max(10px,5%)", "#c{width:400px;height:300px;position:relative}#k{position:absolute;left:0;width:50px;margin-left:max(10px,5%);height:10px}",
               "<div id='c'><div id='k'></div></div>", "k", 20, ANY, 50, 10);
    expect_box("float max-width:min(50%,80px)", "#c{width:400px}#k{float:left;max-width:min(50%,80px);height:10px}#s{width:200px;height:5px}",
               "<div id='c'><div id='k'><div id='s'></div></div></div>", "k", 0, 0, 80, 10);
    // Cyclic percentages inside a shrink-to-fit parent: the percentage width contributes as auto (its content, 0) and the
    // parent is sized by the 80px sibling; the child then resolves against 80 (CSS Sizing 3, 5.2.1).
    const std::string p = "#p{display:inline-block}#s{width:80px;height:10px}#k{height:10px;";
    const std::string m = "<div id='p'><div id='s'></div><div id='k'></div></div>";
    struct Row { const char* css; float parent; float child; };
    for (const Row& row : {Row{"width:min(100%,100px)", 80, 80}, Row{"width:calc(100% - 20px)", 80, 60},
                           Row{"width:calc(100% + 20px)", 80, 100}, Row{"width:max(50%,150px)", 80, 150},
                           Row{"min-width:min(100%,150px)", 80, 80}, Row{"max-width:min(100%,50px)", 80, 50}}) {
        expect_box(std::string("cyclic parent ") + row.css, p + row.css + "}" , m, "p", ANY, ANY, row.parent, ANY);
        expect_box(std::string("cyclic child ") + row.css, p + row.css + "}" , m, "k", ANY, ANY, row.child, 10);
    }
}

void cascade_and_inheritance() {
    const std::string markup = "<div id='c'><div id='k'></div></div>";
    const std::string c = "#c{width:400px}#k{height:20px;";
    expect_box("inherit takes the parent computed width", c + "width:min(100%,50px);width:inherit}", markup, "k", 0, ANY, 400, 20);
    expect_box("inherit of a math tree", "#c{width:400px}#m{width:min(100%,300px)}#k{height:20px;width:inherit}",
               "<div id='c'><div id='m'><div id='k'></div></div></div>", "k", 0, ANY, 300, 20);
    expect_box("initial clears the tree", c + "width:min(100%,50px);width:initial}", markup, "k", 0, ANY, 400, 20);
    expect_box("later flat width wins and clears the tree", c + "width:min(100%,50px);width:100px}", markup, "k", 0, ANY, 100, 20);
    expect_box("later tree wins over flat width", c + "width:100px;width:min(100%,50px)}", markup, "k", 0, ANY, 50, 20);
    expect_box("fit-content then tree", c + "width:fit-content;width:min(100%,50px)}", markup, "k", 0, ANY, 50, 20);
    expect_box("tree then fit-content", c + "width:min(100%,50px);width:fit-content}", markup, "k", 0, ANY, 0, 20);
    expect_box("!important keeps the tree", "#c{width:400px}#k{height:20px;width:min(100%,50px) !important}#k{width:100px}", markup, "k", 0, ANY, 50, 20);
    expect_box("media query overrides", "#c{width:400px}#k{height:20px;width:min(100%,50px)}@media (min-width:500px){#k{width:min(100%,70px)}}", markup, "k", 0, ANY, 70, 20);
    expect_box("custom property substitution", "#c{width:400px;--w:min(100%,64px)}#k{height:20px;width:var(--w)}", markup, "k", 0, ANY, 64, 20);
}

void invalid_declarations() {
    const std::string markup = "<div id='c'><div id='k'></div></div>";
    for (const char* bad : {"min()", "min(10px,)", "min(100%,5)", "min(100% 10px)", "max(100%,wat)", "calc(100%/0)",
                            "min(100%,-)", "clamp(1px,2%)", "-5%"}) {
        expect_box(std::string("invalid width:") + bad + " keeps the earlier declaration", std::string("#c{width:400px}#k{height:20px;width:100px;width:") + bad + "}",
                   markup, "k", 0, ANY, 100, 20);
    }
    // A tree that cannot be represented (cascade-time overflow) is dropped as a whole and the property falls back to
    // its initial value (auto) like any declaration that fails at computed-value time; Chrome saturates instead
    // (accepted deviation, work/P0-04b/proposal.md section 2).
    for (const char* overflow : {"max(100%,1e39px)", "max(100%,calc(3e38px*2))", "calc(100% * 1e30 * 1e30)"}) {
        expect_box(std::string("unrepresentable width:") + overflow + " acts as auto", std::string("#c{width:400px}#k{height:20px;width:100px;width:") + overflow + "}",
                   markup, "k", 0, ANY, 400, 20);
    }
    // A resolvable-at-parse tree that fails at layout never fails the layout call: it acts as auto / 0.
    Page overflow("#c{width:400px}#k{height:20px;width:calc(100% * 1e37)}", markup);
    const auto r = overflow.box("k");   // box() requires status OK
    require(std::isfinite(r.width) && r.width >= 0, "overflowing percent math lays out as auto");
    Page margin("#c{width:400px}#k{height:20px;margin-left:calc(100% * 1e37);width:100px}", markup);
    require(near(margin.box("k").x, 0), "overflowing percent margin lays out as 0");
}

// <div id=c><div id=k><div id=i></div></div></div>: c is a block of width 400 (height `ch`), k carries the math,
// the inner box i gives k its content height.
void in_height(const std::string& name, const std::string& container_css, const std::string& child_css, int inner,
               float expected_height) {
    expect_box(name, "#c{width:400px;" + container_css + "}#k{" + child_css + "}#i{height:" + std::to_string(inner) + "px}",
               "<div id='c'><div id='k'><div id='i'></div></div></div>", "k", 0, 0, 400, expected_height);
}

void block_axis() {
    const std::string h300 = "height:300px";
    in_height("height:min(50%,100px) of 300", h300, "height:min(50%,100px)", 0, 100);
    in_height("height:max(50%,20px) of 300", h300, "height:max(50%,20px)", 0, 150);
    in_height("min-height:clamp(10px,50%,100px) of 300", h300, "min-height:clamp(10px,50%,100px)", 30, 100);
    in_height("max-height:max(10%,40px) of 300", h300, "max-height:max(10%,40px)", 200, 40);
    in_height("height:calc(100% - 20px) of 300", h300, "height:calc(100% - 20px)", 0, 280);
    // An auto containing height makes the whole percentage expression auto / 0 / none (it is not evaluated with 0%).
    in_height("auto parent: height:min(50%,100px)", "", "height:min(50%,100px)", 30, 30);
    in_height("auto parent: height:max(50%,20px)", "", "height:max(50%,20px)", 30, 30);
    in_height("auto parent: min-height:clamp(10px,50%,100px)", "", "min-height:clamp(10px,50%,100px)", 30, 30);
    in_height("auto parent: max-height:max(10%,40px)", "", "max-height:max(10%,40px)", 200, 200);
    in_height("auto parent: height:max(10%,5px) is auto, not 5px", "", "height:max(10%,5px)", 0, 0);
    // percent basis is the content box of the containing block
    expect_box("height basis is the content box", "#c{width:400px;height:200px;padding:20px 0;box-sizing:border-box}#k{height:min(100%,1000px)}#i{height:5px}",
               "<div id='c'><div id='k'><div id='i'></div></div></div>", "k", 0, 20, 400, 160);
    // dpi 2: px literals scale, percentages follow the (scaled) container
    expect_box("dpi 2: height:max(10%,30px)", "#c{width:400px;height:300px}#k{height:max(10%,30px)}#i{height:0px}",
               "<div id='c'><div id='k'><div id='i'></div></div></div>", "k", 0, 0, 800, 60, 2);
    // flex
    const std::string markup = "<div id='c'><div id='k'></div><div id='b'></div></div>";
    expect_box("row flex h100: height:min(50%,30px)", "#c{display:flex;width:400px;height:100px;align-items:flex-start}#k{width:50px;height:min(50%,30px)}", markup, "k", 0, 0, 50, 30);
    expect_box("row flex h100: height:max(80%,10px)", "#c{display:flex;width:400px;height:100px;align-items:flex-start}#k{width:50px;height:max(80%,10px)}", markup, "k", 0, 0, 50, 80);
    expect_box("column flex auto height: height:min(50%,30px) is auto", "#c{display:flex;flex-direction:column;width:400px}#k{height:min(50%,30px)}", markup, "k", 0, 0, 400, 0);
    expect_box("column flex h300: flex:0 0 clamp(40px,50%,100px)", "#c{display:flex;flex-direction:column;width:400px;height:300px}#k{flex:0 0 clamp(40px,50%,100px)}", markup, "k", 0, 0, 400, 100);
    // grid: percent basis is the grid area
    expect_box("grid 1fr h300: width:min(100%,150px);height:max(50%,20px)", "#c{display:grid;grid-template-columns:1fr;width:400px;height:300px}#k{width:min(100%,150px);height:max(50%,20px)}",
               "<div id='c'><div id='k'></div></div>", "k", 0, 0, 150, 150);
}

void inset() {
    const std::string cb = "#c{width:400px;height:300px;position:relative}#k{position:absolute;";
    const std::string markup = "<div id='c'><div id='k'></div></div>";
    expect_box("left:min(10%,30px);top:max(10%,50px)", cb + "width:50px;height:20px;left:min(10%,30px);top:max(10%,50px)}", markup, "k", 30, 50, 50, 20);
    expect_box("right:clamp(10px,10%,30px);bottom:min(50%,60px)", cb + "width:50px;height:20px;right:clamp(10px,10%,30px);bottom:min(50%,60px)}", markup, "k", 320, 220, 50, 20);
    expect_box("left:max(0px,10%);right:max(0px,10%)", cb + "height:20px;left:max(0px,10%);right:max(0px,10%)}", markup, "k", 40, ANY, 320, 20);
    expect_box("top/bottom both math", cb + "width:50px;top:max(0px,10%);bottom:max(0px,10%)}", markup, "k", ANY, 30, 50, 240);
    expect_box("padding-box basis", "#c{width:400px;height:100px;padding:10px;position:relative}#k{position:absolute;width:min(100%,50px);height:min(100%,500px);left:min(10%,5px);top:max(10%,5px)}",
               markup, "k", 5, 12, 50, 120);
    expect_box("inset:min(10%,20px) in 400x200", "#c{width:400px;height:200px;position:relative}#k{position:absolute;inset:min(10%,20px)}", markup, "k", 20, 20, 360, 160);
    expect_box("inset:min(10%,20px) auto", "#c{width:400px;height:200px;position:relative}#k{position:absolute;width:50px;height:10px;inset:min(10%,20px) auto}", markup, "k", ANY, 20, 50, 10);
    expect_box("abs width:clamp(50px,50%,300px);height:min(50%,100px)", cb + "width:clamp(50px,50%,300px);height:min(50%,100px)}", markup, "k", ANY, ANY, 200, 100);
    expect_box("relative left:min(10%,30px);top:max(10%,10px)", "#c{width:400px;height:300px}#k{position:relative;width:50px;height:20px;left:min(10%,30px);top:max(10%,10px)}", markup, "k", 30, 30, 50, 20);
    expect_box("relative with auto containing height: top:max(10%,5px) is auto", "#c{width:400px}#k{position:relative;width:50px;height:20px;top:max(10%,5px)}", markup, "k", 0, 0, 50, 20);
    expect_box("dpi 2: left:max(10px,2%)", cb + "width:50px;height:20px;left:max(10px,2%)}", markup, "k", 20, ANY, 100, 40, 2);
}

void gaps() {
    const std::string two = "<div id='c'><div id='k'></div><div id='b'></div></div>";
    const std::string items = "#k,#b{width:50px;height:20px}";
    expect_box("flex gap:min(5%,10px)", "#c{display:flex;width:400px;gap:min(5%,10px)}" + items, two, "b", 60, 0, 50, 20);
    expect_box("flex column-gap:min(5%,30px)", "#c{display:flex;width:400px;column-gap:min(5%,30px)}" + items, two, "b", 70, 0, 50, 20);
    expect_box("flex column-gap:max(2%,10px)", "#c{display:flex;width:400px;column-gap:max(2%,10px)}" + items, two, "b", 60, 0, 50, 20);
    expect_box("percentage-free gap:min(10px,5vw)", "#c{display:flex;width:400px;gap:min(10px,5vw)}" + items, two, "b", 60, 0, 50, 20);
    expect_box("gap two values", "#c{display:flex;width:400px;gap:min(5%,10px) max(10%,5px)}" + items, two, "b", 90, 0, 50, 20);
    expect_box("grid column-gap:max(1%,12px)", "#c{display:grid;grid-template-columns:1fr 1fr;width:400px;column-gap:max(1%,12px)}#k,#b{height:20px}", two, "b", 206, 0, 194, 20);
    expect_box("grid gap:min(5%,10px)", "#c{display:grid;grid-template-columns:1fr 1fr;width:400px;gap:min(5%,10px)}#k,#b{height:20px}", two, "b", 205, 0, 195, 20);
    const std::string wrap = "#c{display:flex;flex-wrap:wrap;width:400px;";
    const std::string rows = "}#k,#b{width:400px;height:20px;flex:none}";
    expect_box("wrap row-gap:max(10%,5px) with height 200", wrap + "height:200px;align-content:flex-start;row-gap:max(10%,5px)" + rows, two, "b", 0, 40, 400, 20);
    expect_box("wrap row-gap:max(10%,5px) with auto height: percent is 0", wrap + "row-gap:max(10%,5px)" + rows, two, "b", 0, 25, 400, 20);
    expect_box("wrap row-gap auto height container", wrap + "row-gap:max(10%,5px)" + rows, two, "c", 0, 0, 400, 45);
    // inherit / initial / clearing, and invalid values keep the earlier declaration
    expect_box("column-gap:inherit takes the parent's tree", "#c{display:flex;width:400px;column-gap:min(5%,10px)}#m{display:flex;width:300px;column-gap:inherit}#k,#b{width:50px;height:20px}",
               "<div id='c'><div id='m'><div id='k'></div><div id='b'></div></div></div>", "b", 60, 0, 50, 20);
    expect_box("later flat gap clears the tree", "#c{display:flex;width:400px;column-gap:min(5%,10px);column-gap:4px}" + items, two, "b", 54, 0, 50, 20);
    expect_box("invalid gap math is dropped", "#c{display:flex;width:400px;column-gap:6px;column-gap:min(5%,)}" + items, two, "b", 56, 0, 50, 20);
    expect_box("function other than min/max/clamp/calc is dropped", "#c{display:flex;width:400px;column-gap:6px;column-gap:abs(5%)}" + items, two, "b", 56, 0, 50, 20);
    expect_box("negative gap math clamps to 0", "#c{display:flex;width:400px;column-gap:calc(5% - 30px)}" + items, two, "b", 50, 0, 50, 20);
    // The stored length is a finite 0px placeholder: the contextual metrics never expose NaN.
    Page page("#c{display:flex;width:400px;gap:min(5%,10px)}" + items, two);
    aether_computed_style_handle_t handle = aether_style_map_get(page.map, page.node("c"));
    float line_height = 0; aether_css_length row{}, column{};
    uint64_t generation = 0, document = 0, node = 0;
    require(aether_computed_style_contextual_metrics(handle, &line_height, &row, &column, &generation, &document, &node) == AETHER_OK, "contextual metrics");
    require(std::isfinite(row.value) && std::isfinite(column.value) && row.value == 0 && column.value == 0, "gap tree placeholder is a finite 0px");
    Style* holder = nullptr;
    (void)page.style_copy("c", holder);
    delete holder;
}

void host_copy() {
    Page page("#c{width:400px}#k{height:20px;width:min(100%,50px);min-width:max(10%,1px);max-width:min(100%,28rem);margin:max(1px,2%) min(1%,3px);}"
              "#m{width:calc(100% - 32px)}",
              "<div id='c'><div id='k'></div><div id='m'></div></div>");
    Style* holder = nullptr;
    const auto s = page.style_copy("k", holder);
    const aether_css_length lengths[] = {s.width, s.min_width, s.max_width, s.margin.top, s.margin.right, s.margin.bottom, s.margin.left};
    for (const auto& l : lengths) require(std::isfinite(l.value), "no NaN reaches the host copy");
    require(s.width.unit == AETHER_CSS_UNIT_AUTO && s.max_width.unit == AETHER_CSS_UNIT_AUTO,
            "tree-bearing width/max-width read as the neutral initial value (auto) in the host copy");
    require(s.margin.top.unit == AETHER_CSS_UNIT_PX && s.margin.top.value == 0 && s.margin.left.value == 0, "tree-bearing margin reads 0");
    delete holder;
    Page more("#c{width:400px;height:300px;position:relative}#k{position:absolute;height:min(50%,100px);min-height:max(1px,2%);max-height:min(100%,50px);top:max(1px,2%);left:min(1%,3px);right:min(1%,3px);bottom:max(1px,1%)}",
              "<div id='c'><div id='k'></div></div>");
    const auto t = more.style_copy("k", holder);
    const aether_css_length block[] = {t.height, t.min_height, t.max_height, t.inset.top, t.inset.left, t.inset.right, t.inset.bottom};
    for (const auto& l : block) require(std::isfinite(l.value) && l.unit == AETHER_CSS_UNIT_AUTO, "block-axis/inset trees read as auto in the host copy");
    delete holder;
    const auto m = page.style_copy("m", holder);
    require(m.width.unit == AETHER_CSS_UNIT_LINEAR && near(m.width.value, -32) && near(m.width.linear_percent, 100),
            "calc(100% - 32px) is still a flat LINEAR length in the copy");
    delete holder;
}

void environment_changes() {
    Page page("#c{width:400px}#k{height:20px;width:min(100%,10vw)}", "<div id='c'><div id='k'></div></div>");
    require(near(page.box("k").width, 90), "10vw at 900");
    page.resize(500, 600);
    require(near(page.box("k").width, 50), "10vw follows the viewport after the environment change");
}

void robustness() {
    const std::string markup = "<div id='c'><div id='k'></div></div>";
    std::string deep = "100%";
    for (int i = 0; i < 40; ++i) deep = "min(" + deep + ",1000px)";
    expect_box("depth beyond the limit is dropped", "#c{width:400px}#k{height:20px;width:100px;width:" + deep + "}", markup, "k", 0, ANY, 100, 20);
    std::string ok = "100%";
    for (int i = 0; i < 10; ++i) ok = "min(" + ok + ",1000px)";
    expect_box("ten nested levels apply", "#c{width:400px}#k{height:20px;width:" + ok + "}", markup, "k", 0, ANY, 400, 20);
    std::string wide = "min(100%";
    for (int i = 0; i < 300; ++i) wide += ",900px";
    wide += ")";
    Page many("#c{width:400px}#k{height:20px;width:100px;width:" + wide + "}", markup);
    require(many.box("k").width > 0, "node-limit declaration never fails layout");
    std::string longcss = "#c{width:400px}#k{height:20px;width:100px;width:min(100%,";
    longcss += std::string(5000, ' ') + "50px)}";
    Page longp(longcss, markup);
    require(longp.box("k").width > 0, "5000-char declaration never fails layout");
    // 1e30px literals alongside: layout still succeeds.
    Page big("#c{width:400px}#k{height:20px;margin-left:1e30px;width:min(100%,1e30px)}", markup);
    (void)big.box("k");
}
} // namespace

int main() {
    inline_axis_blocks();
    dpi_scale();
    margins();
    block_axis();
    inset();
    gaps();
    flex_and_grid();
    absolute_and_intrinsic();
    cascade_and_inheritance();
    invalid_declarations();
    host_copy();
    environment_changes();
    robustness();
    std::printf("PASS p04b sizing math (%d checks)\n", checks);
    return 0;
}
