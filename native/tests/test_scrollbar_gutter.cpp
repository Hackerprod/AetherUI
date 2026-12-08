// SCROLL-GUTTER (ABI 0.47): classic, layout-taking scrollbars. Every Chrome number below was measured in Chrome 159
// (headless, no --hide-scrollbars) in work/SCROLL-GUTTER (proposal section 2, validator c1..c8). Text rows use an
// 8 px/char monospace measurer with `line-height:20px`; text-free rows use the Chrome pixel numbers verbatim.
// Blink references: core/layout/block_node.cc:553-641 (relayout loop), core/paint/paint_layer_scrollable_area.cc:1401-1412
// (rounded overflow test), core/layout/layout_custom_scrollbar_part.cc:100-197 (custom thickness),
// core/scroll/scrollbar_theme_fluent.cc:61-65 (native thickness), out_of_flow_layout_part.cc:627-633 (containing block).
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

int failures = 0;
#define EXPECT(cond, ...) do { if (!(cond)) { ++failures; std::fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
    std::fprintf(stderr, __VA_ARGS__); std::fprintf(stderr, "\n"); } } while (0)

void require(const bool value, const char* message) {
    if (!value) { std::fprintf(stderr, "FATAL: %s\n", message); std::exit(1); }
}
bool near(float a, float b, float tolerance = .01f) { return std::fabs(a - b) <= tolerance; }

struct engine_ref_s { aether_layout_engine_t engine = nullptr; bool probe = false; aether_status_t probe_status = AETHER_OK; };

aether_text_metrics_t measure(const char* text, const aether_computed_style_t*, float, void* user) {
    auto* ref = static_cast<engine_ref_s*>(user);
    if (ref && ref->probe && ref->engine) {
        const aether_scrollbar_model_t model{sizeof(aether_scrollbar_model_t), 1, 15.f, 0};
        ref->probe_status = aether_layout_set_scrollbar_model(ref->engine, &model);
        ref->probe = false;
    }
    return {text ? static_cast<float>(std::strlen(text)) * 8.f : 0.f, 16.f, 12.f};
}
aether_scroll_offset_t no_scroll(aether_node_t, void*) { return aether_scroll_offset_t{}; }

struct fx_s {
    aether_doc_t doc = nullptr;
    aether_style_runtime_t runtime = nullptr;
    aether_style_map_t styles = nullptr;
    aether_layout_engine_t engine = nullptr;
    aether_layout_result_t layout = nullptr;
    engine_ref_s ref;
    fx_s() = default;
    fx_s(const fx_s&) = delete;
    fx_s(fx_s&& o) noexcept { *this = std::move(o); }
    fx_s& operator=(fx_s&& o) noexcept {
        doc = o.doc; runtime = o.runtime; styles = o.styles; engine = o.engine; layout = o.layout; ref = o.ref;
        o.doc = nullptr; o.runtime = nullptr; o.styles = nullptr; o.engine = nullptr; o.layout = nullptr;
        return *this;
    }
    ~fx_s() {
        if (layout) aether_layout_result_destroy(layout);
        if (engine) aether_layout_destroy(engine);
        if (styles) aether_style_map_destroy(styles);
        if (runtime) aether_style_runtime_destroy(runtime);
        if (doc) aether_doc_destroy(doc);
    }
    aether_layout_box_t box(const char* id) const {
        const auto element = aether_doc_get_element_by_id(doc, id);
        require(element != nullptr, "element lookup");
        const auto b = aether_layout_result_find_primary_box(layout, element);
        require(b != nullptr, "box lookup");
        return b;
    }
    aether_rectf border(const char* id) const { return aether_layout_box_get_border_box(box(id)); }
    aether_rectf padding(const char* id) const { return aether_layout_box_get_padding_box(box(id)); }
    aether_scrollbar_geometry_t geometry(const char* id) const { return aether_layout_box_get_scrollbar_geometry(box(id)); }
    // Chrome clientWidth / clientHeight: padding box minus the bars (tracks are the reserved gutter).
    float cw(const char* id) const {
        const auto p = padding(id); const auto g = geometry(id);
        return p.width - (g.vertical_visible ? g.vertical_track.width : 0.f);
    }
    float ch(const char* id) const {
        const auto p = padding(id); const auto g = geometry(id);
        return p.height - (g.horizontal_visible ? g.horizontal_track.height : 0.f);
    }
    float x(const char* id) const { return border(id).x; }
    float w(const char* id) const { return border(id).width; }
    float h(const char* id) const { return border(id).height; }
    float scroll_y(const char* id) const { return aether_layout_box_get_scroll_metrics(box(id)).scrollable_overflow_y; }
};

// `classic` selects the opt-in model; dpi scales every CSS px (DPI-01 physical contract).
fx_s run(const std::string& body, const std::string& css, bool classic = true, float dpi = 1.f, float auto_px = 15.f, bool wrap_html = true) {
    fx_s f;
    require(aether_doc_create(&f.doc) == AETHER_OK, "doc");
    require(aether_doc_parse_html(f.doc, (wrap_html ? "<html><body>" + body + "</body></html>" : "<body>" + body + "</body>").c_str()) == AETHER_OK, "parse");
    aether_style_runtime_options_t options{};
    aether_style_environment_t env{1280 * dpi, 1000 * dpi, dpi, 16, 0, 0, 0};
    require(aether_style_runtime_create(&options, &env, nullptr, nullptr, &f.runtime) == AETHER_OK, "runtime");
    int64_t sheet = 0; int32_t rules = 0;
    const std::string all = "html,body,div,p{display:block;margin:0;padding:0;line-height:20px;}" + css;
    require(aether_style_runtime_add_stylesheet(f.runtime, all.c_str(), 0, "scroll-gutter.css", &sheet, &rules) == AETHER_OK, "css");
    aether_style_update_t* updates = nullptr;
    const auto count = aether_style_runtime_resolve_subtree(f.runtime, aether_doc_get_document_element(f.doc), &updates);
    require(count > 0, "cascade");
    aether_style_updates_free(updates, count);
    require(aether_style_runtime_create_resolved_style_map(f.runtime, f.doc, &f.styles) == AETHER_OK, "style map");
    require(aether_layout_create(measure, &f.ref, &f.engine) == AETHER_OK, "engine");
    f.ref.engine = f.engine;
    if (classic) {
        const aether_scrollbar_model_t model{sizeof(aether_scrollbar_model_t), 1, auto_px, 0};
        require(aether_layout_set_scrollbar_model(f.engine, &model) == AETHER_OK, "model");
    }
    require(aether_layout_layout(f.engine, f.doc, f.styles, 1280 * dpi, 1000 * dpi, no_scroll, nullptr, &f.layout) == AETHER_OK, "layout");
    return f;
}


// Applies the pending DOM mutations through the incremental cascade and lays the document out again.
void relayout(fx_s& f) {
    aether_style_update_t* updates = nullptr;
    const auto count = aether_style_runtime_resolve_subtree(f.runtime, aether_doc_get_document_element(f.doc), &updates);
    require(count >= 0, "re-cascade");
    aether_style_updates_free(updates, count);
    if (f.layout) aether_layout_result_destroy(f.layout);
    f.layout = nullptr;
    if (f.styles) aether_style_map_destroy(f.styles);
    f.styles = nullptr;
    require(aether_style_runtime_create_resolved_style_map(f.runtime, f.doc, &f.styles) == AETHER_OK, "style map 2");
    require(aether_layout_layout(f.engine, f.doc, f.styles, 1280, 1000, no_scroll, nullptr, &f.layout) == AETHER_OK, "layout 2");
}

const char* kPane = "#p{width:300px;height:100px;overflow:auto;}";
const char* kW6 = "::-webkit-scrollbar{width:6px;height:6px}";
std::string pane_with(const std::string& pane_css, const std::string& child_css, const std::string& more = "") {
    return pane_css + "#c{" + child_css + "}" + more;
}
const char* kBody1 = "<div id='p'><div id='c'></div></div>";

void row(const char* label, const std::string& css, float cw, float ch, float child_x = NAN, float child_w = NAN,
         const char* html = kBody1, bool classic = true) {
    const auto f = run(html, css, classic);
    const float got_cw = f.cw("p"), got_ch = f.ch("p");
    // cw = NAN: the client width is not readable from the public tracks (mirrored both-edges gutter): only the child is checked.
    EXPECT((std::isnan(cw) || near(got_cw, cw)) && near(got_ch, ch), "%s: client %.2fx%.2f, Chrome %.2fx%.2f", label, got_cw, got_ch, cw, ch);
    if (!std::isnan(child_x)) EXPECT(near(f.x("c") - f.x("p"), child_x), "%s: child.x %.2f, Chrome %.2f", label, f.x("c") - f.x("p"), child_x);
    if (!std::isnan(child_w)) EXPECT(near(f.w("c"), child_w), "%s: child.w %.2f, Chrome %.2f", label, f.w("c"), child_w);
}

} // namespace

int main() {
    // -- default default thickness 15, w6, not overflowing --------------------------------------------------------------
    row("auto overflowing", pane_with(kPane, "height:200px;"), 285, 100, 0, 285);
    row("auto + w6", pane_with(kPane, "height:200px;", kW6), 294, 100, 0, 294);
    row("auto not overflowing", pane_with(kPane, "height:50px;"), 300, 100, 0, 300);
    row("overflow:scroll content 50 (both bars always)", pane_with("#p{width:300px;height:100px;overflow:scroll;}", "height:50px;"), 285, 85);
    row("overflow:scroll + w6", pane_with("#p{width:300px;height:100px;overflow:scroll;}", "height:50px;", kW6), 294, 94);
    row("width-only rule keeps the 15 px horizontal bar", pane_with(kPane, "width:600px;height:20px;", "::-webkit-scrollbar{width:6px}"), 300, 85);
    row("height-only rule: vertical bar stays 15", pane_with(kPane, "height:200px;", "::-webkit-scrollbar{height:6px}"), 285, 100);
    row("::-webkit-scrollbar{display:none}", pane_with(kPane, "height:200px;", "::-webkit-scrollbar{display:none}"), 300, 100);
    row("::-webkit-scrollbar{width:0}", pane_with(kPane, "height:200px;", "::-webkit-scrollbar{width:0}"), 300, 100);
    row("width 50% (container 0)", pane_with(kPane, "height:200px;", "::-webkit-scrollbar{width:50%}"), 300, 100);
    row("overflow-y:clip / display:table: no bars", pane_with("#p{width:300px;height:100px;overflow-y:clip;}", "height:200px;"), 300, 100);
    row("display:table never grows bars", pane_with("#p{display:table;width:300px;height:100px;overflow:auto;}", "height:200px;"), 300, 100);

    // -- used overflow: overflow-y:auto makes x auto too ---------------------------------------------------------------------
    row("overflow-y:auto, 600 wide child -> horizontal bar (used overflow)", pane_with("#p{width:300px;height:100px;overflow-y:auto;}", "width:600px;height:20px;", kW6), 300, 94);

    // -- decorations -----------------------------------------------------------------------------------------------------------
    row("border 3 + padding 10 + w6 (border-box)",
        pane_with("#p{box-sizing:border-box;width:300px;height:100px;border:3px solid #000;padding:10px;overflow:auto;}", "height:300px;", kW6),
        288, 94, 13, 268);
    {
        const auto f = run(kBody1, pane_with("#p{box-sizing:border-box;width:300px;height:100px;border:3px solid #000;padding:10px;overflow:auto;}", "height:300px;", kW6));
        EXPECT(near(f.w("p"), 300) && near(f.h("p"), 100), "border-box offset size 300x100, got %.2fx%.2f", f.w("p"), f.h("p"));
    }

    // -- RTL: the bar goes on the left ------------------------------------------------------------------------------------------
    row("rtl + w6", pane_with("#p{direction:rtl;width:300px;height:100px;overflow:auto;}", "height:200px;", kW6), 294, 100, 6, 294);
    row("rtl default", pane_with("#p{direction:rtl;width:300px;height:100px;overflow:auto;}", "height:200px;"), 285, 100, 15, 285);

    // -- abspos containing block = padding box minus bars -----------------------------------------------------------------
    {
        const auto f = run("<div id='p'><div id='c'></div><div id='a'></div></div>",
            pane_with("#p{position:relative;width:300px;height:100px;overflow:auto;}", "height:200px;", kW6 + std::string("#a{position:absolute;left:0;right:0;top:0;height:10px;}")));
        EXPECT(near(f.x("a") - f.x("p"), 0) && near(f.w("a"), 294), "abspos left:0;right:0 -> x 0, w 294 (got %.2f, %.2f)", f.x("a") - f.x("p"), f.w("a"));
    }
    row("percent child 50% of the narrower client", pane_with(kPane, "width:50%;height:200px;", kW6), 294, 100, 0, 147);

    // -- circularity -------------------------------------------------------------------------------------------------------------
    row("circularity A: 300x105 child in 300x100, w6 -> v then h", pane_with(kPane, "width:300px;height:105px;", kW6), 294, 94);
    row("circularity B: 297x120 child", pane_with(kPane, "width:297px;height:120px;", kW6), 294, 94);
    row("104 tall, narrow child: vertical bar only", pane_with(kPane, "width:100px;height:104px;", kW6), 294, 100);
    row("no speculative bar: 290x100 child in 300x100", pane_with(kPane, "width:290px;height:100px;"), 300, 100);

    // -- the rounded overflow test (paint_layer_scrollable_area.cc:1401-1412) --------------------------------------------
    row("child 100.4 tall: no bar", pane_with(kPane, "height:100.4px;"), 300, 100);
    row("child 100.5 tall: bar", pane_with(kPane, "height:100.5px;"), 285, 100);
    row("padded pane 84 tall child: no bar", pane_with("#p{box-sizing:border-box;width:300px;height:100px;padding:8px;overflow:auto;}", "height:84px;"), 300, 100);
    row("padded pane 85 tall child: bar", pane_with("#p{box-sizing:border-box;width:300px;height:100px;padding:8px;overflow:auto;}", "height:85px;"), 285, 100);

    // -- auto height ----------------------------------------------------------------------------------------------------------------
    {
        const auto f = run(kBody1, pane_with("#p{width:300px;overflow-x:auto;}", "width:600px;height:40px;", kW6));
        EXPECT(near(f.h("p"), 46) && near(f.ch("p"), 40), "auto height + h-bar: offsetHeight 46 (got %.2f, client %.2f)", f.h("p"), f.ch("p"));
        const auto g = run(kBody1, pane_with("#p{width:300px;overflow:scroll;}", "height:40px;", kW6));
        EXPECT(near(g.cw("p"), 294) && near(g.ch("p"), 40) && near(g.h("p"), 46) && near(g.w("p"), 300),
            "overflow:scroll auto-height: client 294x40, offset 300x46 (got %.2fx%.2f, %.2fx%.2f)", g.cw("p"), g.ch("p"), g.w("p"), g.h("p"));
    }

    // -- the extra wrap: the final layout is the one WITH the bar (proposal 2, row "extra wrap") ---------------------
    {
        const char* text = "<div id='p'>aaaaa bbbbb aaaaa bbbbb aaaaa bbbbb</div>";
        const std::string pane = "#p{width:100px;max-height:50px;overflow-y:auto;}";
        const auto d = run(text, pane);
        EXPECT(near(d.cw("p"), 85) && near(d.scroll_y("p") + d.ch("p"), 120), "extra wrap default: client 85, scrollHeight 120 (got %.2f, %.2f)", d.cw("p"), d.scroll_y("p") + d.ch("p"));
        const auto w = run(text, pane + kW6);
        EXPECT(near(w.cw("p"), 94) && near(w.scroll_y("p") + w.ch("p"), 60), "extra wrap w6: client 94, scrollHeight 60 (got %.2f, %.2f)", w.cw("p"), w.scroll_y("p") + w.ch("p"));
        const auto s = run("<div id='p'>aaaaa bbbbb aaaaa bbbbb</div>", pane);
        EXPECT(near(s.cw("p"), 100) && near(s.h("p"), 40), "2 lines fit 50: 100x40, no bar (got %.2fx%.2f)", s.cw("p"), s.h("p"));
    }

    // -- shrink-to-fit scrollers include the bar that exists now (86 = 80 + 6, 95 = 80 + 15; 80 when not overflowing) -------
    {
        const std::string css = "#p{display:inline-block;height:100px;overflow:auto;vertical-align:top;}#c{width:80px;height:200px;}";
        EXPECT(near(run(kBody1, css + kW6).w("p"), 86), "inline-block shrink-to-fit w6 = 86 (got %.2f)", run(kBody1, css + kW6).w("p"));
        EXPECT(near(run(kBody1, css).w("p"), 95), "inline-block shrink-to-fit default = 95 (got %.2f)", run(kBody1, css).w("p"));
        EXPECT(near(run(kBody1, "#p{display:inline-block;height:100px;overflow:auto;}#c{width:80px;height:50px;}" + std::string(kW6)).w("p"), 80), "not overflowing = 80");
        // float shrink-to-fit is not implemented by the engine (floats lay out as blocks): not asserted here.
    }
    // overflow:scroll is the static case (always has the bar)
    EXPECT(near(run(kBody1, "#p{display:inline-block;height:100px;overflow:scroll;vertical-align:top;}#c{width:80px;height:20px;}" + std::string(kW6)).w("p"), 86), "scroll shrink-to-fit 86");

    // -- flex:none item: the max-content contribution includes the bar (86 / 95), 80 when the content fits ---------------------------
    {
        const std::string css = "#f{display:flex;height:100px;}#p{flex:none;overflow:auto;}#c{width:80px;height:200px;}";
        const char* html = "<div id='f'><div id='p'><div id='c'></div></div></div>";
        const auto a = run(html, css + kW6), b = run(html, css);
        EXPECT(near(a.w("p"), 86) && near(b.w("p"), 95), "flex:none item 86 (w6) / 95 (default) (got %.2f / %.2f)", a.w("p"), b.w("p"));
        const auto c = run(html, "#f{display:flex;height:100px;}#p{flex:none;overflow:auto;}#c{width:80px;height:50px;}" + std::string(kW6));
        EXPECT(near(c.w("p"), 80), "flex:none, not overflowing: 80 (got %.2f)", c.w("p"));
    }

    // -- flex item flex:1;min-width:0 -------------------------------------------------------------------------------------------
    {
        const std::string css = "#f{display:flex;width:300px;}#p{flex:1;min-width:0;height:100px;overflow:auto;}#c{height:200px;}";
        const auto a = run("<div id='f'><div id='p'><div id='c'></div></div></div>", css + kW6);
        const auto b = run("<div id='f'><div id='p'><div id='c'></div></div></div>", css);
        EXPECT(near(a.cw("p"), 294) && near(b.cw("p"), 285), "flex:1 item client 294 / 285 (got %.2f / %.2f)", a.cw("p"), b.cw("p"));
    }

    // -- nested panes: an inner overflowing pane reserves its own bar only --------------------------------------------------
    {
        const auto f = run("<div id='p'><div id='n'><div id='c'></div></div><div id='k'></div></div>",
            "#p{width:300px;height:100px;overflow:auto;}#n{height:50px;overflow:auto;}#c{height:200px;}#k{height:100px;}" + std::string(kW6));
        EXPECT(near(f.cw("p"), 294) && near(f.cw("n"), 288) && near(f.w("n"), 294), "nested: outer 294, inner 288 inside it (got %.2f, %.2f)", f.cw("p"), f.cw("n"));
    }

    // -- sticky and fixed are not affected ----------------------------------------------------------------------------------------
    {
        const auto f = run("<div id='p'><div id='c'></div><div id='s'></div></div>",
            "#p{width:300px;height:100px;overflow:auto;}#c{height:200px;}#s{position:sticky;top:0;height:10px;}" + std::string(kW6));
        EXPECT(near(f.w("s"), 294), "sticky item width 294 (got %.2f)", f.w("s"));
    }

    // -- the app shell: body column, main (flex column, flex:1 1 0%, min-height:0) with a padded wrapper -----------------
    {
        const std::string shell =
            "body{display:flex;flex-direction:column;width:375px;height:300px;}"
            "#p{flex:1 1 0%;min-height:0;overflow-y:auto;display:flex;flex-direction:column;}"
            "#wrap{padding:15px;}#blk{height:300px;}";
        const char* html = "<div id='p'><div id='wrap'><div id='t'>aaaa bbbb cccc dddd</div><div id='blk'></div></div></div>";
        const auto a = run(html, shell + kW6);
        EXPECT(near(a.cw("p"), 369) && near(a.w("wrap"), 369), "shell w6: main client 369, wrapper laid out at 369 (got %.2f, %.2f)", a.cw("p"), a.w("wrap"));
        const auto b = run(html, shell);
        EXPECT(near(b.cw("p"), 360) && near(b.w("wrap"), 360), "shell default: 360 (got %.2f, %.2f)", b.cw("p"), b.w("wrap"));
        // the block-main variant (`main p-4`, no flex): content 339 at 375 with 15px padding and 6px bars
        const auto c = run("<div id='p'><div id='blk'></div></div>",
            "body{width:375px;height:300px;}#p{height:300px;overflow-y:auto;padding:15px;box-sizing:border-box;}#blk{height:900px;}" + std::string(kW6));
        EXPECT(near(c.w("blk"), 375 - 30 - 6), "block main p-4: content 339 (got %.2f)", c.w("blk"));
    }

    // -- scrollbar geometry: the tracks are the reserved gutter -------------------------------------------------------------
    {
        const auto f = run(kBody1, pane_with(kPane, "height:200px;", kW6));
        const auto g = f.geometry("p");
        EXPECT(g.vertical_visible && !g.horizontal_visible, "vertical track only");
        EXPECT(near(g.vertical_track.x, f.padding("p").x + f.padding("p").width - 6) && near(g.vertical_track.width, 6) &&
               near(g.vertical_track.height, 100) && near(g.vertical_thumb.width, 6), "track x = padding right - 6, thickness 6");
        const auto both = run(kBody1, pane_with(kPane, "width:600px;height:200px;", kW6));
        const auto bg = both.geometry("p");
        EXPECT(bg.vertical_visible && bg.horizontal_visible && near(bg.corner.width, 6) && near(bg.corner.height, 6) &&
               near(bg.vertical_track.height, 94) && near(bg.horizontal_track.width, 294), "both tracks and a 6x6 corner");
        // hit test: the gutter is the scrollbar, content stays content
        aether_input_hit_part_t part = 0; aether_node_t owner = nullptr;
        const auto p = f.padding("p");
        require(aether_layout_result_hit_test_input(f.layout, f.styles, p.x + p.width - 3, p.y + 20, nullptr, nullptr, &part, &owner) == AETHER_OK, "hit");
        EXPECT(part == AETHER_INPUT_HIT_VERTICAL_THUMB || part == AETHER_INPUT_HIT_VERTICAL_TRACK, "gutter hit is scrollbar chrome (part %d)", part);
        require(aether_layout_result_hit_test_input(f.layout, f.styles, p.x + 50, p.y + 20, nullptr, nullptr, &part, &owner) == AETHER_OK, "hit2");
        EXPECT(part == AETHER_INPUT_HIT_CONTENT, "over the content stays content (part %d)", part);
        // scroll metrics follow the narrower client
        EXPECT(near(f.scroll_y("p"), 100), "scrollable overflow y 100 (got %.2f)", f.scroll_y("p"));
    }

    // -- scrolled content never paints under the gutter: the push-clip is the client box --------------------------------------
    {
        const auto f = run(kBody1, pane_with(kPane, "height:200px;", kW6));
        aether_display_list_builder_t builder = nullptr;
        aether_display_list_t list = nullptr;
        require(aether_display_list_builder_create(measure, nullptr, &builder) == AETHER_OK, "builder");
        require(aether_display_list_build(builder, f.layout, nullptr, &list) == AETHER_OK, "list");
        bool found = false;
        const auto p = f.padding("p");
        for (int32_t i = 0; i < aether_display_list_get_count(list); ++i) {
            aether_paint_command_t command{};
            require(aether_display_list_get_command(list, i, &command) == AETHER_OK, "command");
            if (command.tag == AETHER_PAINT_PUSH_CLIP && near(command.data.push_clip.rect.x, p.x) && near(command.data.push_clip.rect.y, p.y)) {
                found = true;
                EXPECT(near(command.data.push_clip.rect.width, 294), "clip rect is the client box, 294 wide (got %.2f)", command.data.push_clip.rect.width);
            }
            aether_paint_command_free(&command);
        }
        EXPECT(found, "a push_clip at the scroller exists");
        aether_display_list_destroy(list);
        aether_display_list_builder_destroy(builder);
    }

    // -- selector forms (Blink: custom_scrollbar.cc:60-72, computed_style.cc:2514-2531) -----------------------------------------
    {
        const std::string base = pane_with(kPane, "width:600px;height:300px;");
        row(":vertical{width:20px} applies when a plain rule matches", base + kW6 + "::-webkit-scrollbar:vertical{width:20px}", 280, 94);
        row(":horizontal{height:20px}", base + kW6 + "::-webkit-scrollbar:horizontal{height:20px}", 294, 80);
        row(":vertical{display:none}", base + kW6 + "::-webkit-scrollbar:vertical{display:none}", 300, 94);
        row("qualified rule alone never activates the custom bar", base + "::-webkit-scrollbar:vertical{width:20px}", 285, 85);
        row("min-width beats width", pane_with(kPane, "height:300px;", "::-webkit-scrollbar{width:4px;min-width:9px}"), 291, 100);
        row("max-width caps width", pane_with(kPane, "height:300px;", "::-webkit-scrollbar{width:30px;max-width:11px}"), 289, 100);
        row("list: the :horizontal branch is dropped, .l2 kept",
            pane_with(kPane, "height:300px;", kW6 + std::string(".l::-webkit-scrollbar:horizontal, .l2::-webkit-scrollbar{width:12px}")), 294, 100);
        row("-thumb / -track / -thumb:hover have no layout effect", pane_with(kPane, "height:300px;",
            std::string(kW6) + "::-webkit-scrollbar-track{width:30px}::-webkit-scrollbar-thumb:hover{width:30px}"), 294, 100);
        row("*::-webkit-scrollbar (universal, site.css form)", pane_with(kPane, "height:300px;", "*::-webkit-scrollbar{width:6px;height:6px}"), 294, 100);
        row("div::-webkit-scrollbar", pane_with(kPane, "height:300px;", "div::-webkit-scrollbar{width:6px}"), 294, 100);
        row("class specificity wins over the universal rule", "#p{width:300px;height:100px;overflow:auto;}#c{height:300px;}.a::-webkit-scrollbar{width:20px}" + std::string(kW6),
            280, 100, NAN, NAN, "<div id='p' class='a'><div id='c'></div></div>");
        row("!important beats an id rule", "#p{width:300px;height:100px;overflow:auto;}#c{height:300px;}.b::-webkit-scrollbar{width:4px !important}#p::-webkit-scrollbar{width:9px}",
            296, 100, NAN, NAN, "<div id='p' class='b'><div id='c'></div></div>");
        row("a rule on an ancestor is not inherited", "#w::-webkit-scrollbar{width:20px}#p{width:300px;height:100px;overflow:auto;}#c{height:300px;}" + std::string(kW6),
            294, 100, NAN, NAN, "<div id='w'><div id='p'><div id='c'></div></div></div>");
        row("1em with a 20px font on the scroller", "#p{width:300px;height:100px;overflow:auto;font-size:20px;}#c{height:300px;}::-webkit-scrollbar{width:1em}",
            280, 100);
        row("the rule only matters for scroll containers (no overflow:auto -> no bar)", "#p{width:300px;height:100px;}#c{height:300px;}" + std::string(kW6), 300, 100);
    }


    // -- incremental cascade: toggling the class that a ::-webkit-scrollbar rule hangs on re-lays the scroller out ---------------
    {
        auto f = run("<div id='p' class='a'><div id='c'></div></div>",
            "#p{width:300px;height:100px;overflow:auto;}#c{height:300px;}.b::-webkit-scrollbar{width:6px}");
        EXPECT(near(f.cw("p"), 285), "before the toggle: native 15 px bar (got %.2f)", f.cw("p"));
        require(aether_element_set_attribute(aether_doc_get_element_by_id(f.doc, "p"), "class", "b") == AETHER_OK, "set class");
        relayout(f);
        EXPECT(near(f.cw("p"), 294), "after class b: 6 px bar (got %.2f)", f.cw("p"));
        require(aether_element_set_attribute(aether_doc_get_element_by_id(f.doc, "p"), "class", "a") == AETHER_OK, "set class back");
        relayout(f);
        EXPECT(near(f.cw("p"), 285), "class removed again: 15 px (got %.2f)", f.cw("p"));
    }

    // -- fractional device scale: native bars round, custom bars truncate (Blink fluent ClampRound / ToInt) -------------
    {
        const auto native125 = run(kBody1, pane_with(kPane, "height:300px;"), true, 1.25f);
        EXPECT(near(native125.cw("p"), 375 - 19), "dpr 1.25 native bar 19 device px (client %.2f)", native125.cw("p"));
        const auto custom125 = run(kBody1, pane_with(kPane, "height:300px;", kW6), true, 1.25f);
        EXPECT(near(custom125.cw("p"), 375 - 7), "dpr 1.25 custom 6px -> 7 device px (client %.2f)", custom125.cw("p"));
        const auto native2 = run(kBody1, pane_with(kPane, "height:300px;"), true, 2.f);
        EXPECT(near(native2.cw("p"), 600 - 30), "dpr 2 native 30 (client %.2f)", native2.cw("p"));
        const auto custom2 = run(kBody1, pane_with(kPane, "height:300px;", kW6), true, 2.f);
        EXPECT(near(custom2.cw("p"), 600 - 12), "dpr 2 custom 12 (client %.2f)", custom2.cw("p"));
        const auto custom15 = run(kBody1, pane_with(kPane, "height:300px;", kW6), true, 1.5f);
        EXPECT(near(custom15.cw("p"), 450 - 9), "dpr 1.5 custom 6px -> 9 (client %.2f)", custom15.cw("p"));
    }

    // -- the host picks the native thickness (Windows controls would pass its OS metric) ---------------------------------------
    EXPECT(near(run(kBody1, pane_with(kPane, "height:300px;"), true, 1.f, 17.f).cw("p"), 283), "auto_px 17 -> 283");

    // -- the default model is the historic overlay, bit-identical ---------------------------------------------------------------
    {
        const auto o = run(kBody1, pane_with(kPane, "height:300px;", kW6), false);
        EXPECT(near(o.w("c"), 300) && o.padding("p").width == 300, "overlay model: nothing is reserved");
        EXPECT(o.geometry("p").vertical_track.width == 4.f, "overlay geometry keeps the 4px track");
    }

    // -- the model is rejected while a layout is running and validates its input ---------------------------------------------
    {
        fx_s f;
        require(aether_doc_create(&f.doc) == AETHER_OK && aether_doc_parse_html(f.doc, "<body><div id='p'>aaaa</div></body>") == AETHER_OK, "doc");
        aether_style_runtime_options_t options{};
        aether_style_environment_t env{800, 600, 1, 16, 0, 0, 0};
        require(aether_style_runtime_create(&options, &env, nullptr, nullptr, &f.runtime) == AETHER_OK, "runtime");
        int64_t sheet; int32_t rules;
        require(aether_style_runtime_add_stylesheet(f.runtime, "body,div{display:block}", 0, "m.css", &sheet, &rules) == AETHER_OK, "css");
        aether_style_update_t* updates = nullptr;
        const auto count = aether_style_runtime_resolve_subtree(f.runtime, aether_doc_get_document_element(f.doc), &updates);
        aether_style_updates_free(updates, count);
        require(aether_style_runtime_create_resolved_style_map(f.runtime, f.doc, &f.styles) == AETHER_OK, "styles");
        require(aether_layout_create(measure, &f.ref, &f.engine) == AETHER_OK, "engine");
        f.ref.engine = f.engine; f.ref.probe = true;
        require(aether_layout_layout(f.engine, f.doc, f.styles, 800, 600, no_scroll, nullptr, &f.layout) == AETHER_OK, "layout");
        EXPECT(f.ref.probe_status == AETHER_ERROR_INVALID_STATE, "set_scrollbar_model during layout -> INVALID_STATE (got %d)", f.ref.probe_status);
        aether_scrollbar_model_t bad{sizeof(aether_scrollbar_model_t), 1, 200.f, 0};
        EXPECT(aether_layout_set_scrollbar_model(f.engine, &bad) == AETHER_ERROR_INVALID_ARGUMENT, "auto_px 200 rejected");
        bad = {sizeof(aether_scrollbar_model_t), 2, 15.f, 0};
        EXPECT(aether_layout_set_scrollbar_model(f.engine, &bad) == AETHER_ERROR_INVALID_ARGUMENT, "classic 2 rejected");
        bad = {4, 1, 15.f, 0};
        EXPECT(aether_layout_set_scrollbar_model(f.engine, &bad) == AETHER_ERROR_INVALID_ARGUMENT, "short struct rejected");
        EXPECT(aether_layout_set_scrollbar_model(f.engine, nullptr) == AETHER_ERROR_NULL_ARG, "null model");
        EXPECT((aether_abi_capabilities() & AETHER_CAPABILITY_SCROLLBAR_MODEL) != 0 && AETHER_CAPABILITY_SCROLLBAR_MODEL == (UINT64_C(1) << 11), "capability bit 11");
        EXPECT(AETHER_ABI_VERSION_MINOR >= 47, "ABI 0.47 or newer (0.48 added the font metrics callback)");
    }

    // -- cost guard: a discarded pass of a big subtree is freed in one sweep (bulk unregister) --------------------------------
    {
        std::string html = "<div id='p'>";
        for (int i = 0; i < 20000; ++i) html += "<div class='r'></div>";
        html += "</div>";
        const auto start = std::chrono::steady_clock::now();
        const auto f = run(html, "#p{width:300px;height:100px;overflow:auto;}.r{height:20px;}");
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        EXPECT(near(f.cw("p"), 285), "20000 rows: bar reserved");
        EXPECT(seconds < 20.0, "20000-box pane relayout took %.2fs", seconds);
        std::fprintf(stderr, "20000-box classic pane: %.2fs\n", seconds);
    }

    // -- COMMIT 2: scrollbar-width / scrollbar-gutter (Chrome 159 numbers, proposal section 2) ---------------------------------
    {
        const std::string tall = "height:200px;";
        row("scrollbar-width:thin = 10 px (290)", pane_with("#p{width:300px;height:100px;overflow:auto;scrollbar-width:thin;}", tall), 290, 100);
        row("scrollbar-width:thin, horizontal bar = 10 (client 300x90)", pane_with("#p{width:300px;height:100px;overflow:auto;scrollbar-width:thin;}", "width:600px;height:20px;"), 300, 90);
        row("scrollbar-width:none: no bars", pane_with("#p{width:300px;height:100px;overflow:auto;scrollbar-width:none;}", tall), 300, 100);
        row("scrollbar-width:none beats overflow:scroll", pane_with("#p{width:300px;height:100px;overflow:scroll;scrollbar-width:none;}", "height:50px;"), 300, 100);
        row("thin + ::-webkit-scrollbar w6: the standard property wins (290)", pane_with("#p{width:300px;height:100px;overflow:auto;scrollbar-width:thin;}", tall, kW6), 290, 100);
        row("scrollbar-width:auto + w6 keeps the pseudo (294)", pane_with("#p{width:300px;height:100px;overflow:auto;scrollbar-width:auto;}", tall, kW6), 294, 100);
        row("scrollbar-width:none + ::-webkit-scrollbar{width:20px}: none", pane_with("#p{width:300px;height:100px;overflow:auto;scrollbar-width:none;}", tall, "::-webkit-scrollbar{width:20px}"), 300, 100);
        row("scrollbar-color disables the webkit pseudo (native 15)", pane_with("#p{width:300px;height:100px;overflow:auto;scrollbar-color:#f00 #0f0;}", tall, kW6), 285, 100);
        row("scrollbar-width is not inherited", "#w{scrollbar-width:none}#p{width:300px;height:100px;overflow:auto;}#c{height:200px;}", 285, 100, NAN, NAN,
            "<div id='w'><div id='p'><div id='c'></div></div></div>");
        // scrollbar-gutter
        row("gutter stable, no overflow: reserved (285)", pane_with("#p{width:300px;height:100px;overflow:auto;scrollbar-gutter:stable;}", "height:50px;"), 285, 100, 0, 285);
        row("gutter stable both-edges, no overflow: 270, child.x 15", pane_with("#p{width:300px;height:100px;overflow:auto;scrollbar-gutter:stable both-edges;}", "height:50px;"), NAN, 100, 15, 270);
        row("gutter stable both-edges, overflowing: 270, child.x 15", pane_with("#p{width:300px;height:100px;overflow:auto;scrollbar-gutter:stable both-edges;}", tall), NAN, 100, 15, 270);
        row("gutter stable + w6, not overflowing: 294", pane_with("#p{width:300px;height:100px;overflow:auto;scrollbar-gutter:stable;}", "height:50px;", kW6), 294, 100);
        row("overflow:hidden + stable: reserved (285)", pane_with("#p{width:300px;height:100px;overflow:hidden;scrollbar-gutter:stable;}", "height:50px;"), 285, 100);
        row("overflow:visible + stable: nothing (300)", pane_with("#p{width:300px;height:100px;overflow:visible;scrollbar-gutter:stable;}", "height:50px;"), 300, 100);
        row("gutter auto, no overflow: nothing", pane_with("#p{width:300px;height:100px;overflow:auto;scrollbar-gutter:auto;}", "height:50px;"), 300, 100);
        row("rtl + stable both-edges + w6, overflowing: 288 wide, child.x 6", pane_with("#p{direction:rtl;width:300px;height:100px;overflow:auto;scrollbar-gutter:stable both-edges;}", tall, kW6), 294, 100, 6, 288);
        row("scrollbar-gutter: both-edges alone is invalid (ignored)", pane_with("#p{width:300px;height:100px;overflow:auto;scrollbar-gutter:both-edges;}", "height:50px;"), 300, 100);
        row("overflow:scroll + stable both-edges: 270 wide, bars on one side", pane_with("#p{width:300px;height:100px;overflow:scroll;scrollbar-gutter:stable both-edges;}", "height:50px;"), NAN, 85, 15, 270);
    }
    // gutter on the track geometry: the track is on the bar side only
    {
        const auto f = run(kBody1, pane_with("#p{width:300px;height:100px;overflow:auto;scrollbar-gutter:stable both-edges;}", "height:50px;"));
        const auto g = f.geometry("p");
        EXPECT(g.vertical_visible && near(g.vertical_track.x, f.padding("p").x + 300 - 15) && near(g.vertical_track.width, 15),
            "stable gutter: the vertical track is the right gutter");
    }
    // flex item whose bar appears after it was measured: converges with one restart (86 / 95), also in a wrapping row
    {
        const std::string css = "#f{display:flex;height:100px;align-items:flex-start;}#p{flex:none;height:100px;overflow:auto;}#c{width:80px;height:200px;}";
        const char* html = "<div id='f'><div id='p'><div id='c'></div></div></div>";
        const auto a = run(html, css + kW6), b = run(html, css);
        EXPECT(near(a.w("p"), 86) && near(b.w("p"), 95), "flex:none item with its own height: 86 / 95 (got %.2f / %.2f)", a.w("p"), b.w("p"));
    }
    // viewport scrollbar
    {
        const std::string tallbody = "#c{height:2000px;}";
        const auto a = run("<div id='c'></div>", tallbody);
        EXPECT(near(a.w("c"), 1280 - 15), "viewport bar: body/child 1265 wide at innerWidth 1280 (got %.2f)", a.w("c"));
        const auto b = run("<div id='c'></div>", tallbody + kW6);
        EXPECT(near(b.w("c"), 1280 - 6), "viewport bar with ::-webkit-scrollbar w6 (got %.2f)", b.w("c"));
        const auto c = run("<div id='c'></div>", tallbody + "html{overflow:hidden}");
        EXPECT(near(c.w("c"), 1280), "html{overflow:hidden}: no viewport bar (got %.2f)", c.w("c"));
        const auto d = run("<div id='c'></div>", tallbody + "html{scrollbar-width:none}");
        EXPECT(near(d.w("c"), 1280), "html{scrollbar-width:none}: no viewport bar (got %.2f)", d.w("c"));
        const auto e = run("<div id='c'></div>", "#c{height:20px;}body{overflow-y:scroll}");
        EXPECT(near(e.w("c"), 1280 - 15), "body{overflow-y:scroll} propagates (got %.2f)", e.w("c"));
        const auto f = run("<div id='c'></div>", "#c{height:20px;}html{scrollbar-gutter:stable}");
        EXPECT(near(f.w("c"), 1280 - 15), "html{scrollbar-gutter:stable} on a short document (got %.2f)", f.w("c"));
        const auto g = run("<div id='c'></div>", "#c{height:20px;}");
        EXPECT(near(g.w("c"), 1280), "short document: no viewport bar (got %.2f)", g.w("c"));
        // a document without an explicit <html>: the body is also the document element
        const auto bare = run("<div id='c'></div>", tallbody, true, 1.f, 15.f, false);
        EXPECT(near(bare.w("c"), 1280 - 15), "bare <body> document: viewport bar (got %.2f)", bare.w("c"));
        const auto h = run("<div id='c'></div>", tallbody, false);
        EXPECT(near(h.w("c"), 1280), "overlay model: the viewport takes no space (got %.2f)", h.w("c"));
    }

    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::printf("scrollbar gutter PASS\n");
    return 0;
}
