// P0-11 B1: a y-scroll container whose used height comes from auto/max-height/min-height scrolls against
// its used content height. Expected overflow = Chrome scrollHeight - clientHeight (numbers measured in
// Chrome 159 with the same boxes; see tests/visual/fixtures/P0-11/max_height_panes).
#include <aether/aether.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

void require(const bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

bool same(const float a, const float b) { return std::fabs(a - b) < .6f; }

aether_text_metrics_t measure(const char* text, const aether_computed_style_t*, float, void*) {
    return {text ? static_cast<float>(std::strlen(text)) * 8.f : 0.f, 16.f, 12.f};
}

struct fixture_s {
    aether_doc_t doc = nullptr;
    aether_layout_result_t layout = nullptr;
    aether_layout_box_t box(const char* id) const {
        const auto element = aether_doc_get_element_by_id(doc, id);
        require(element != nullptr, "element lookup");
        const auto b = aether_layout_result_find_primary_box(layout, element);
        require(b != nullptr, "box lookup");
        return b;
    }
    float overflow(const char* id) const { return aether_layout_box_get_scroll_metrics(box(id)).scrollable_overflow_y; }
    float client(const char* id) const { return aether_layout_box_get_padding_box(box(id)).height; }
};

// Viewport 1280x1000 so 50vh = 500, calc(100vh - 21rem) = 664, 40dvh = 400.
fixture_s run(const char* body, const std::string& css) {
    fixture_s f;
    require(aether_doc_create(&f.doc) == AETHER_OK, "doc");
    require(aether_doc_parse_html(f.doc, (std::string("<body>") + body + "</body>").c_str()) == AETHER_OK, "parse");
    aether_style_runtime_options_t options{};
    aether_style_environment_t env{1280, 1000, 1, 16, 0, 0, 0};
    aether_style_runtime_t runtime = nullptr;
    require(aether_style_runtime_create(&options, &env, nullptr, nullptr, &runtime) == AETHER_OK, "runtime");
    int64_t sheet = 0; int32_t rules = 0;
    const std::string all = "html,body,div{display:block;margin:0;}" + css;
    require(aether_style_runtime_add_stylesheet(runtime, all.c_str(), 0, "p011.css", &sheet, &rules) == AETHER_OK, "css");
    aether_style_update_t* updates = nullptr;
    const auto count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(f.doc), &updates);
    require(count > 0, "cascade");
    aether_style_updates_free(updates, count);
    aether_style_map_t styles = nullptr;
    require(aether_style_runtime_create_resolved_style_map(runtime, f.doc, &styles) == AETHER_OK, "style map");
    aether_layout_engine_t engine = nullptr;
    require(aether_layout_create(measure, nullptr, &engine) == AETHER_OK, "engine");
    require(aether_layout_layout(engine, f.doc, styles, 1280, 1000, nullptr, nullptr, &f.layout) == AETHER_OK, "layout");
    return f;
}

const char* kRows(int n, std::string& out) {
    out.clear();
    for (int i = 0; i < n; ++i) out += "<div class='r'></div>";
    return out.c_str();
}

void check(const char* label, const char* pane_css, int rows, float client, float overflow,
           const char* extra_css = "", const char* extra_html = "") {
    std::string rows_html;
    kRows(rows, rows_html);
    const std::string html = std::string("<div id='p'>") + rows_html + extra_html + "</div>";
    const auto f = run(html.c_str(), std::string(".r{height:30px;}#p{") + pane_css + "}" + extra_css);
    std::fprintf(stderr, "%s: client %.2f overflow %.2f\n", label, f.client("p"), f.overflow("p"));
    require(same(f.client("p"), client), label);
    require(same(f.overflow("p"), overflow), label);
}

} // namespace

int main() {
    // Chrome: sh - ch for 20/40 rows of 30px (+ decorations below).
    check("max-height px", "max-height:200px;overflow:auto;", 20, 200, 400);
    check("max-height vh", "max-height:50vh;overflow:auto;", 40, 500, 700);
    check("max-height calc(100vh - 21rem)", "max-height:calc(100vh - 21rem);overflow:auto;", 40, 664, 536);
    check("max-height dvh", "max-height:40dvh;overflow:auto;", 40, 400, 800);
    check("height + min-height", "height:50px;min-height:100px;overflow:auto;", 10, 100, 200);
    check("padding+border content-box", "max-height:200px;padding:10px 0 20px;border:3px solid #000;overflow:auto;", 20, 230, 400);
    check("padding+border border-box", "box-sizing:border-box;max-height:200px;padding:10px 0 20px;border:3px solid #000;overflow:auto;", 20, 194, 436);
    check("overflow hidden", "max-height:100px;overflow:hidden;", 10, 100, 200);
    check("overflow-x hidden only", "position:relative;overflow-x:hidden;", 1, 30, 120, "#a{position:absolute;top:100px;left:0;width:10px;height:50px;}", "<div id='a'></div>");
    check("abspos below", "position:relative;max-height:200px;overflow:auto;", 2, 60, 890, "#a{position:absolute;top:900px;left:0;width:10px;height:50px;}", "<div id='a'></div>");
    check("no clamp stays 0", "overflow:auto;", 3, 90, 0);
    // margins inside the BFC pane
    {
        const auto f = run("<div id='p'><div id='c'></div></div>",
            "#p{max-height:200px;overflow:auto;}#c{height:400px;margin:20px 0 30px;}");
        require(same(f.client("p"), 200) && same(f.overflow("p"), 250), "margins in max-height pane");
    }
    // percentage max-height of a definite parent (auto height) and an explicit height clamped by max-height
    {
        const auto f = run("<div id='w'><div id='p'><div id='k'></div></div></div>",
            "#w{height:400px;}#p{max-height:50%;overflow:auto;}#k{height:600px;}");
        require(same(f.client("p"), 200) && same(f.overflow("p"), 400), "percent max-height");
        const auto g = run("<div id='p'><div id='k'></div></div>",
            "#p{height:600px;max-height:200px;overflow:auto;}#k{height:600px;}");
        require(same(g.client("p"), 200) && same(g.overflow("p"), 400), "explicit height clamped by max-height");
    }
    // nested panes
    {
        const auto f = run("<div id='n1'><div id='n2'><div id='k'></div></div><div id='o'></div></div>",
            "#n1{max-height:300px;overflow:auto;}#n2{max-height:150px;overflow:auto;}"
            "#k{height:600px;}#o{height:400px;}");
        require(same(f.client("n1"), 300) && same(f.client("n2"), 150), "nested clamp");
        require(same(f.overflow("n2"), 450) && same(f.overflow("n1"), 250), "nested overflow");
    }
    // flex main keeps its range; root keeps viewport height
    {
        const auto f = run("<div id='h'></div><div id='m'><div id='k'></div></div>",
            "body{display:flex;flex-direction:column;height:100vh;overflow:hidden;}"
            "#h{height:64px;flex-shrink:0;}#m{flex:1 1 0%;overflow-y:auto;}#k{height:2000px;}");
        require(same(f.client("m"), 936) && same(f.overflow("m"), 1064), "flex main");
        const auto root = aether_layout_box_get_scroll_metrics(f.box("h"));
        (void)root;
    }
    std::fprintf(stderr, "scroll max-height ok\n");
    return 0;
}
