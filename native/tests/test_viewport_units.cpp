// P0-01: viewport-relative units (dvh/svh/lvh/vmin/vmax) and percentage-free
// min()/max()/clamp() on sizing properties. Public C API only.
#include <aether/aether.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {
int checks = 0;
void require(bool ok, const std::string& message) {
    ++checks;
    if (!ok) { std::fprintf(stderr, "FAIL viewport-units: %s\n", message.c_str()); std::exit(1); }
}
bool near(float a, float b, float tolerance = .001f) { return std::isfinite(a) && std::fabs(a - b) < tolerance; }
void require_near(float actual, float expected, const std::string& message) {
    require(near(actual, expected), message + " (got " + std::to_string(actual) + ", expected " + std::to_string(expected) + ")");
}

aether_css_length flat(const char* source) {
    aether_css_length length{};
    require(aether_css_length_try_parse(source, &length) == AETHER_TRUE, std::string("flat parse accepts ") + source);
    return length;
}
bool flat_rejects(const char* source) {
    aether_css_length length{};
    return aether_css_length_try_parse(source, &length) == AETHER_FALSE;
}
float flat_px(const char* source, float root = 16, float vw = 1280, float vh = 720) {
    return aether_css_length_resolve(flat(source), 0, 16, root, vw, vh);
}

struct Style {
    aether_computed_style_t value{};
    explicit Style(aether_computed_style_handle_t handle) {
        require(handle != nullptr, "style handle");
        require(aether_computed_style_copy(handle, &value) == AETHER_OK, "copy style");
    }
    ~Style() { aether_computed_style_free(&value); }
    Style(const Style&) = delete;
    Style& operator=(const Style&) = delete;
};

aether_css_length field(const aether_computed_style_t& s, const std::string& property) {
    if (property == "width") return s.width;
    if (property == "height") return s.height;
    if (property == "min-width") return s.min_width;
    if (property == "min-height") return s.min_height;
    if (property == "max-width") return s.max_width;
    if (property == "max-height") return s.max_height;
    if (property == "margin-left") return s.margin.left;
    if (property == "margin-top") return s.margin.top;
    if (property == "padding-top") return s.padding.top;
    if (property == "padding-left") return s.padding.left;
    if (property == "left") return s.inset.left;
    if (property == "top") return s.inset.top;
    require(false, "unknown property " + property);
    return {};
}

// Style runtime + layout over: <div id=a><div id=c></div></div><div id=b></div>
struct Page {
    aether_doc_t doc{};
    aether_style_runtime_t runtime{};
    aether_style_map_t map{};
    aether_style_environment_t env{1280, 720, 1, 16, 0, 0, 0};
    int stylesheets_added = 0;
    explicit Page(const std::string& css, float width = 1280, float height = 720, float dpi = 1,
                  const char* markup = "<div id='a'><div id='c'></div></div><div id='b'></div>") {
        env.viewport_width = width; env.viewport_height = height; env.dpi_scale = dpi;
        require(aether_doc_create(&doc) == AETHER_OK, "create document");
        const std::string html = std::string("<html><body>") + markup + "</body></html>";
        require(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK, "parse document");
        aether_style_runtime_options_t options{};
        require(aether_style_runtime_create(&options, &env, nullptr, nullptr, &runtime) == AETHER_OK, "create runtime");
        const std::string sheet_css = "html,body,div{display:block;margin:0;padding:0;border:0}" + css;
        int64_t sheet = 0;
        require(aether_style_runtime_add_stylesheet(runtime, sheet_css.c_str(), 0, "viewport-units.css", &sheet, nullptr) == AETHER_OK, "add stylesheet");
        ++stylesheets_added;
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
    aether_css_length length(const char* id, const std::string& property) {
        Style s(aether_style_map_get(map, node(id)));
        return field(s.value, property);
    }
    // Computed value in px; the property must be a plain PX length.
    float px(const char* id, const std::string& property) {
        const auto value = length(id, property);
        // calc() stays LINEAR after computing (existing behavior); without a percentage it is a plain px value.
        const bool plain = value.unit == AETHER_CSS_UNIT_PX || (value.unit == AETHER_CSS_UNIT_LINEAR && value.linear_percent == 0);
        require(plain, property + " of #" + id + " is computed to px (unit " + std::to_string(static_cast<int>(value.unit)) + ")");
        return value.value;
    }
    aether_rectf layout(const char* id, bool content = false) {
        aether_layout_engine_t engine = nullptr;
        require(aether_layout_create(nullptr, nullptr, &engine) == AETHER_OK, "create layout engine");
        aether_layout_result_t result = nullptr;
        require(aether_layout_layout(engine, doc, map, env.viewport_width, env.viewport_height, nullptr, nullptr, &result) == AETHER_OK, "layout");
        const auto box = aether_layout_result_find_primary_box(result, node(id));
        require(box != nullptr, "box");
        const auto rect = content ? aether_layout_box_get_content_box(box) : aether_layout_box_get_border_box(box);
        aether_layout_result_destroy(result);
        aether_layout_destroy(engine);
        return rect;
    }
};

// A declaration that must be dropped: the earlier cascade winner survives.
void dropped(const std::string& declaration) {
    Page page("#a{width:50px;" + declaration + "}");
    require(page.length("a", "width").unit == AETHER_CSS_UNIT_PX, "dropped: " + declaration);
    require_near(page.px("a", "width"), 50, "dropped declaration keeps earlier winner: " + declaration);
}

void flat_units() {
    for (const char* source : {"100dvh", "100svh", "100lvh", "100DVH", "100Svh"}) {
        const auto l = flat(source);
        require(l.unit == AETHER_CSS_UNIT_VH && near(l.value, 100), std::string("alias to VH: ") + source);
        require_near(flat_px(source), 720, source);
    }
    for (const char* source : {"50dvw", "50svw", "50lvw"}) {
        const auto l = flat(source);
        require(l.unit == AETHER_CSS_UNIT_VW && near(l.value, 50), std::string("alias to VW: ") + source);
        require_near(flat_px(source), 640, source);
    }
    require(flat("10vmin").unit == AETHER_CSS_UNIT_VMIN && flat("10VMAX").unit == AETHER_CSS_UNIT_VMAX, "vmin/vmax units");
    require(flat("10dvmin").unit == AETHER_CSS_UNIT_VMIN && flat("10svmax").unit == AETHER_CSS_UNIT_VMAX &&
            flat("10lvmin").unit == AETHER_CSS_UNIT_VMIN, "prefixed vmin/vmax aliases");
    require_near(flat_px("10vmin"), 72, "10vmin 1280x720");
    require_near(flat_px("10vmax"), 128, "10vmax 1280x720");
    require_near(flat_px("10vmin", 16, 400, 900), 40, "10vmin 400x900");
    require_near(flat_px("10vmax", 16, 400, 900), 90, "10vmax 400x900");
    require_near(flat_px("0vmin"), 0, "0vmin");
    require_near(flat_px("-0vh"), 0, "-0vh");
    require_near(flat_px("-10vmin"), -72, "signed vmin");

    const auto linear = flat("calc(100dvh - 21rem)");
    require(linear.unit == AETHER_CSS_UNIT_LINEAR && near(linear.linear_vh, 100) && near(linear.linear_rem, -21), "calc dvh coefficients");
    require_near(flat_px("calc(100dvh - 21rem)", 16), 384, "calc(100dvh - 21rem) root 16");
    require_near(flat_px("calc(100dvh - 21rem)", 15), 405, "calc(100dvh - 21rem) root 15");

    for (const char* bad : {"calc(50vmin + 1px)", "calc(1vmax)", "10vm", "10dvx", "10dvhh", "1 dvh", "10d", "10lem", "10dpx", "dvh"})
        require(flat_rejects(bad), std::string("flat parser rejects ") + bad);

    require(sizeof(aether_css_length) == 28, "aether_css_length size unchanged");
    require(AETHER_CSS_UNIT_LINEAR == 7 && AETHER_CSS_UNIT_VMIN == 8 && AETHER_CSS_UNIT_VMAX == 9, "unit enum values");
}

void roadmap_acceptance() {
    // Criterion 1: body{height:100dvh} at 1280x720 is 720 (computed and used).
    for (const char* unit : {"dvh", "svh", "lvh", "vh"}) {
        Page page(std::string("body{height:100") + unit + "}", 1280, 720, 1, "<div id='a'></div>");
        aether_layout_engine_t engine = nullptr;
        require(aether_layout_create(nullptr, nullptr, &engine) == AETHER_OK, "engine");
        aether_layout_result_t result = nullptr;
        require(aether_layout_layout(engine, page.doc, page.map, 1280, 720, nullptr, nullptr, &result) == AETHER_OK, "layout");
        const aether_node_t body = aether_doc_get_body(page.doc);
        require(body != nullptr, "body element");
        Style style(aether_style_map_get(page.map, body));
        require(style.value.height.unit == AETHER_CSS_UNIT_PX, "body height computed to px");
        require_near(style.value.height.value, 720, std::string("computed body height 100") + unit);
        const auto box = aether_layout_result_find_primary_box(result, body);
        require(box != nullptr, "body box");
        const auto rect = aether_layout_box_get_border_box(box);
        require_near(rect.height, 720, std::string("layout body height 100") + unit);
        require_near(rect.width, 1280, "layout body width");
        aether_layout_result_destroy(result);
        aether_layout_destroy(engine);
    }

    // Criterion 2: max-height:min(70vh,440px).
    {
        Page page("#a{max-height:min(70vh,440px)}#c{height:600px}");
        require_near(page.px("a", "max-height"), 440, "min(70vh,440px) at 720");
        require_near(page.layout("a").height, 440, "layout height capped at 440");
        page.resize(1280, 500);
        require_near(page.px("a", "max-height"), 350, "min(70vh,440px) at 500");
        require_near(page.layout("a").height, 350, "layout height capped at 350");
    }

    // Criterion 3: rem against html font-size.
    {
        Page page("html{font-size:15px}#a{width:2.5rem}");
        require_near(page.px("a", "width"), 37.5, "2.5rem at 15px");
        require_near(page.layout("a").width, 37.5, "layout 2.5rem at 15px");
        Page twenty("html{font-size:20px}#a{width:2.5rem}");
        require_near(twenty.px("a", "width"), 50, "2.5rem at 20px");
    }

    // Criterion 4: dvh = svh = lvh = vh, before and after a resize.
    {
        const float percents[] = {10, 45, 90, 100};
        const char* units[] = {"dvh", "svh", "lvh", "vh"};
        for (float percent : percents) {
            for (const char* unit : units) {
                const std::string number = std::to_string(static_cast<int>(percent));
                Page page("#a{height:" + number + unit + "}");
                require_near(page.px("a", "height"), 720 * percent / 100, number + unit + " at 720");
                page.resize(1024, 600);
                require_near(page.px("a", "height"), 600 * percent / 100, number + unit + " at 600");
            }
        }
    }

    // Criterion 5: resize re-resolves with no stylesheet change.
    {
        Page page("#a{height:100dvh}#b{width:50vmin;height:calc(100dvh - 21rem)}");
        require(page.stylesheets_added == 1, "one stylesheet");
        require_near(page.layout("a").height, 720, "a layout at 720");
        require_near(page.layout("b").width, 360, "b width at 720");
        require_near(page.layout("b").height, 384, "b height at 720");
        page.resize(1024, 600);
        require(page.stylesheets_added == 1, "still one stylesheet after resize");
        require_near(page.layout("a").height, 600, "a layout at 600");
        require_near(page.layout("b").width, 300, "b width at 600");
        require_near(page.layout("b").height, 264, "b height at 600");
    }
}

void vmin_vmax() {
    struct Row { const char* declaration; const char* property; float wide; float narrow; };
    const Row rows[] = {
        {"width:50vmin", "width", 360, 200}, {"width:50vmax", "width", 640, 450},
        {"height:10vmin", "height", 72, 40}, {"height:10vmax", "height", 128, 90},
        {"width:50dvmin", "width", 360, 200}, {"width:50svmin", "width", 360, 200}, {"width:50lvmin", "width", 360, 200},
        {"width:50dvmax", "width", 640, 450}, {"width:50svmax", "width", 640, 450}, {"width:50lvmax", "width", 640, 450},
        {"margin-left:5vmin", "margin-left", 36, 20}, {"padding-top:2vmax", "padding-top", 25.6f, 18},
        {"max-width:10VMIN", "max-width", 72, 40}, {"left:10vmax", "left", 128, 90},
    };
    for (const auto& row : rows) {
        const std::string css = std::string("#a{position:relative;") + row.declaration + "}";
        Page page(css);
        require_near(page.px("a", row.property), row.wide, std::string(row.declaration) + " at 1280x720");
        page.resize(400, 900);
        require_near(page.px("a", row.property), row.narrow, std::string(row.declaration) + " at 400x900");
    }
    {
        Page page("#a{width:50vmin;height:50vmax;max-width:50vw;max-height:50vh}", 500, 500);
        require_near(page.px("a", "width"), 250, "square vmin");
        require_near(page.px("a", "height"), 250, "square vmax");
        require_near(page.px("a", "max-width"), 250, "square vw");
        require_near(page.px("a", "max-height"), 250, "square vh");
    }
    {
        // Only the viewport-dependent element changes on resize.
        Page page("#a{width:50vmin}#b{width:100px}");
        const float before_b = page.px("b", "width");
        const float before_a = page.px("a", "width");
        page.resize(400, 900);
        require_near(page.px("b", "width"), before_b, "px width independent of resize");
        require(!near(page.px("a", "width"), before_a), "vmin width changed on resize");
    }
    // Legacy flat consumers keep the raw unit; the runtime still resolves it.
    {
        Page page("#a{border-top-left-radius:10vmin}");
        Style s(aether_style_map_get(page.map, page.node("a")));
        const auto radius = s.value.border_radii.top_left.horizontal;
        require_near(aether_css_length_resolve(radius, 0, 16, 16, 1280, 720), 72, "radius 10vmin resolves");
    }
}

void math_functions() {
    {
        Page page("#a{height:calc(100dvh - 21rem)}");
        require_near(page.px("a", "height"), 384, "calc dvh rem at 720");
        page.resize(1280, 600);
        require_near(page.px("a", "height"), 264, "calc dvh rem at 600");
    }
    {
        Page page("html{font-size:15px}#a{height:calc(100dvh - 21rem)}");
        require_near(page.px("a", "height"), 405, "calc dvh rem root 15");
    }
    {
        Page page("#a{max-height:min(70vh,440px)}#b{max-height:min(90dvh,10000px)}#c{max-height:45dvh}");
        require_near(page.px("a", "max-height"), 440, "min(70vh,440px)");
        require_near(page.px("b", "max-height"), 648, "min(90dvh,10000px)");
        require_near(page.px("c", "max-height"), 324, "45dvh");
    }
    {
        const char* css = "#a{width:clamp(100px,50vw,300px)}";
        require_near(Page(css, 1280, 720).px("a", "width"), 300, "clamp upper");
        require_near(Page(css, 400, 720).px("a", "width"), 200, "clamp middle");
        require_near(Page(css, 150, 720).px("a", "width"), 100, "clamp lower");
    }
    {
        Page page("#a{width:max(10rem,5vw)}#b{width:min(10rem,5vw)}");
        require_near(page.px("a", "width"), 160, "max(10rem,5vw)");
        require_near(page.px("b", "width"), 64, "min(10rem,5vw)");
    }
    {
        Page page("#a{width:calc(50vmin - 2rem)}#b{width:min(50vmin,20rem)}#c{width:MIN(70VH,440PX)}");
        require_near(page.px("a", "width"), 328, "calc(50vmin - 2rem)");
        require_near(page.px("b", "width"), 320, "min(50vmin,20rem)");
        require_near(page.px("c", "width"), 440, "uppercase function and units");
    }
    {
        // Margins and insets are signed; min-/max- longhands take the same route.
        Page page("#a{margin-top:max(-5px,-1px);min-height:clamp(10px,5vh,50px);top:min(10vw,5vh)}");
        require_near(page.px("a", "margin-top"), -1, "signed margin math");
        require_near(page.px("a", "min-height"), 36, "min-height clamp");
        require_near(page.px("a", "top"), 36, "inset math");
    }
    {
        // Already-supported paths keep working on the stored tree route.
        Page page("#a{padding-left:max(1rem,2vw)}#b{display:flex;width:400px}#c{flex-basis:clamp(80px,30%,180px);flex-shrink:0;flex-grow:0}",
                  1280, 720, 1, "<div id='a'></div><div id='b'><div id='c'></div></div>");
        const auto border = page.layout("a");
        const auto content = page.layout("a", true);
        require_near(content.x - border.x, 25.6f, "padding-left:max(1rem,2vw)");
        require_near(page.layout("c").width, 120, "flex-basis:clamp(80px,30%,180px) of 400");
    }
    {
        // Percentage-free math through var() substitution, and inheritance of the stored px.
        Page page("#a{--h:100dvh;height:min(var(--h),500px)}#c{height:inherit}");
        require_near(page.px("a", "height"), 500, "var() inside min()");
        require_near(page.px("c", "height"), 500, "height:inherit of math result");
        Page plain("#a{--h:100dvh;height:var(--h)}");
        require_near(plain.px("a", "height"), 720, "var(--h) = 100dvh");
    }
    {
        // P0-04b: percentage-bearing math now applies (it used to be dropped); b resolves at layout: min(10% of 1280, 5vw).
        Page page("#a{width:50px;width:min(10vw,5vw)}#b{width:50px;width:min(10%,5vw)}#d{width:50px;width:min(10%,5)}",
                  1280, 720, 1, "<div id='a'></div><div id='b'></div><div id='d'></div>");
        require_near(page.px("a", "width"), 64, "valid math overrides earlier width");
        require_near(page.layout("b").width, 64, "percentage math applies: min(10% of 1280, 5vw)");
        require_near(page.px("d", "width"), 50, "length/number mix is invalid, earlier width wins");
    }
    {
        // Unclamped negative results: pinned at layout, never negative boxes.
        Page page("#a{height:calc(10px - 100dvh)}#b{height:max(-5px,-1px)}");
        require_near(page.px("a", "height"), -710, "negative calc stays unclamped in the computed value");
        require_near(page.px("b", "height"), -1, "negative math stays unclamped in the computed value");
        require(near(page.layout("a").height, 0) && near(page.layout("b").height, 0), "negative used heights lay out as 0");
    }
    {
        // device scale: px literals scale, viewport units do not.
        Page page("#a{max-height:min(70vh,440px)}#b{width:max(10vh,50px)}#c{width:max(0px,100vh - 20px)}#d{width:calc(100vh - 20px)}#e{width:50px}",
                  1280, 720, 2, "<div id='a'></div><div id='b'></div><div id='c'></div><div id='d'></div><div id='e'></div>");
        require_near(page.px("a", "max-height"), 504, "dpi 2: min(70vh,440px) = 504 physical");
        require_near(page.px("b", "width"), 100, "dpi 2: max(10vh,50px) scales the px literal");
        require_near(page.px("c", "width"), page.px("d", "width"), "dpi 2: math route equals calc route");
        require_near(page.px("d", "width"), 680, "dpi 2: 100vh - 20px");
        require_near(page.px("e", "width"), 100, "dpi 2: plain 50px");
    }
    {
        // Overflow fails the whole declaration atomically and never crashes.
        aether_doc_t doc = nullptr;
        require(aether_doc_create(&doc) == AETHER_OK, "doc");
        require(aether_doc_parse_html(doc, "<html><body><div id='a'></div></body></html>") == AETHER_OK, "parse");
        aether_style_runtime_options_t options{};
        const aether_style_environment_t env{1280, 720, 1, 16, 0, 0, 0};
        aether_style_runtime_t runtime = nullptr;
        require(aether_style_runtime_create(&options, &env, nullptr, nullptr, &runtime) == AETHER_OK, "runtime");
        int64_t sheet = 0;
        require(aether_style_runtime_add_stylesheet(runtime, "#a{width:50px;width:max(1px,3e38px*2)}", 0, "overflow.css", &sheet, nullptr) == AETHER_OK, "sheet");
        aether_style_update_t* updates = nullptr;
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        if (count > 0) {
            for (int i = 0; i < count; ++i) {
                aether_node_t n{}; aether_computed_style_handle_t h{};
                require(aether_style_runtime_get_update(updates[i], &n, &h, nullptr) == AETHER_OK, "update");
                if (n == aether_doc_get_element_by_id(doc, "a")) {
                    Style s(h);
                    require(std::isfinite(s.value.width.value) && std::fabs(s.value.width.value) < 1e30f, "overflowing math never reaches a style");
                } else aether_computed_style_handle_destroy(h);
            }
            aether_style_updates_free(updates, count);
        }
        aether_style_runtime_destroy(runtime);
        aether_doc_destroy(doc);
    }
}

void other_units() {
    {
        Page page("#a{font-size:10px;width:2em}");
        require_near(page.px("a", "width"), 20, "2em at 10px");
    }
    {
        Page page("#a{width:200px}#c{width:25%}#b{width:200px}", 1280, 720, 1,
                  "<div id='a'><div id='c'></div></div><div id='b'></div>");
        require_near(page.layout("c").width, 50, "25% of 200px");
        Page calc("#a{width:200px}#c{width:calc(50% - 10px)}");
        require_near(calc.layout("c").width, 90, "calc(50% - 10px) of 200px");
    }
    {
        Page page("#a{width:calc(10vw + 2rem)}");
        require_near(page.px("a", "width"), 160, "calc(10vw + 2rem)");
    }
}

void invalid_declarations() {
    for (const char* bad : {"width:100dvhh", "width:100dvx", "width:100 dvh", "width:-1dvh", "width:min(10%,5)",
                            "width:calc(50% + 1vmin * 1vmin)", "width:min()", "width:min(1px,)", "width:clamp(1px,2px)",
                            "width:max(1px,wat)", "width:100vm", "width:min(1px 2px)", "width:calc(1vmin * 1vmin)"})
        dropped(bad);
}

// P0-04b: the two declarations removed from invalid_declarations (percentage-bearing math is valid now).
void valid_percentage_math() {
    Page page("#a{width:min(10%,5px)}#b{width:calc(50% + 1vmin)}",
              1280, 720, 1, "<div id='a'></div><div id='b'></div>");
    require_near(page.layout("a").width, 5, "width:min(10%,5px) = min(128,5)");
    require_near(page.layout("b").width, 647.2f, "width:calc(50% + 1vmin) = 640 + 7.2");
}

void media() {
    // Relative units in media queries use the environment viewport.
    const char* css = "#a{width:10px}@media (min-height:100dvh){#a{width:37px}}@media (min-height:calc(100dvh + 1px)){#a{width:99px}}"
                      "@media (min-width:100vmax){#a{height:11px}}";
    Page match(css, 1280, 720);
    require_near(match.px("a", "width"), 37, "min-height:100dvh matches, +1px does not");
    require_near(match.px("a", "height"), 11, "min-width:100vmax matches at 1280x720");
    Page tall(css, 1280, 719);
    require_near(tall.px("a", "width"), 37, "min-height:100dvh follows the viewport at 719");
    Page narrow(css, 600, 720);
    require(narrow.length("a", "height").unit == AETHER_CSS_UNIT_AUTO, "min-width:100vmax misses at 600x720");
}
} // namespace

int main() {
    flat_units();
    roadmap_acceptance();
    vmin_vmax();
    math_functions();
    other_units();
    invalid_declarations();
    valid_percentage_math();
    media();
    std::printf("PASS viewport units (%d checks)\n", checks);
    return 0;
}
