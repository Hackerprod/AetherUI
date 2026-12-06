// P0-02 modern colour syntax through the public stylesheet/runtime ABI. Every
// case compares the computed style of a modern-syntax declaration with the
// equivalent literal declaration (or `unset` for computed-invalid values).
// No assert(): these checks must also run in release builds.
#include <aether/aether.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {
int checks = 0;
int failures = 0;
void require(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "HARNESS FAIL: %s\n", message); std::exit(2); }
}
struct Styles {
    aether_computed_style_t actual{}, expected{};
    ~Styles() { aether_computed_style_free(&actual); aether_computed_style_free(&expected); }
};
void append(std::vector<float>& out, aether_color_rgba c) {
    out.insert(out.end(), {c.r, c.g, c.b, c.a});
}
std::vector<float> signature(const aether_computed_style_t& s, const std::string& property) {
    std::vector<float> out;
    if (property == "color") append(out, s.color);
    else if (property == "border" || property == "border-color") {
        for (auto c : {s.border_colors.top, s.border_colors.right, s.border_colors.bottom, s.border_colors.left}) append(out, c);
        if (property == "border") {
            for (auto length : {s.border_width.top, s.border_width.right, s.border_width.bottom, s.border_width.left}) {
                out.push_back(float(length.unit)); out.push_back(length.value);
            }
            out.insert(out.end(), {float(s.border_styles.top), float(s.border_styles.right),
                                  float(s.border_styles.bottom), float(s.border_styles.left)});
        }
    } else if (property == "border-top-color") {
        append(out, s.border_colors.top);
    } else if (property == "box-shadow" || property == "text-shadow") {
        const auto& list = property == "box-shadow" ? s.box_shadows : s.text_shadows;
        out.push_back(float(list.count));
        for (int i = 0; i < list.count; ++i) {
            const auto& shadow = list.items[i];
            append(out, shadow.color);
            out.insert(out.end(), {shadow.offset_x, shadow.offset_y, shadow.blur_radius, shadow.spread_radius, float(shadow.inset)});
        }
    } else {
        append(out, s.background_color);
        out.push_back(float(s.background_layers.count));
        for (int i = 0; i < s.background_layers.count; ++i) {
            const auto& layer = s.background_layers.items[i];
            out.push_back(float(layer.kind));
            out.push_back(float(layer.gradient.stop_count));
            for (int j = 0; j < layer.gradient.stop_count; ++j) append(out, layer.gradient.stops[j].color);
        }
    }
    return out;
}
void compare(const std::string& property, const std::string& actual,
             const std::string& expected, const std::string& label, bool inlined = false) {
    aether_doc_t doc{};
    aether_style_runtime_t runtime{};
    require(aether_doc_create(&doc) == AETHER_OK, "create document");
    const std::string html = "<html><body><div id='parent'><div id='actual' style='" +
        (inlined ? actual : "") + "'></div><div id='expected'></div></div></body></html>";
    require(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK, "parse HTML");
    aether_style_runtime_options_t options{};
    options.max_variable_depth = 32;
    options.max_variable_expansion_length = 65536;
    aether_style_environment_t environment{800, 600, 1, 16, 0, 0, 0};
    require(aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime) == AETHER_OK, "create runtime");
    const std::string css = "#parent{color:#2468ac;text-shadow:7px 8px #2468ac;}#actual{" +
        (inlined ? "" : actual) + "}#expected{" + expected + "}";
    int64_t sheet{};
    require(aether_style_runtime_add_stylesheet(runtime, css.c_str(), 2, "color-modern-runtime.css", &sheet, nullptr) == AETHER_OK, "compile stylesheet");
    aether_style_update_t* updates{};
    const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
    require(count > 0 && updates, "resolve styles");
    Styles styles;
    bool found_actual = false, found_expected = false;
    const auto actual_node = aether_doc_get_element_by_id(doc, "actual");
    const auto expected_node = aether_doc_get_element_by_id(doc, "expected");
    for (int i = 0; i < count; ++i) {
        aether_node_t node{};
        aether_computed_style_handle_t handle{};
        require(aether_style_runtime_get_update(updates[i], &node, &handle, nullptr) == AETHER_OK, "read update");
        if (node == actual_node) {
            require(aether_computed_style_copy(handle, &styles.actual) == AETHER_OK, "copy actual"); found_actual = true;
        }
        if (node == expected_node) {
            require(aether_computed_style_copy(handle, &styles.expected) == AETHER_OK, "copy expected"); found_expected = true;
        }
        aether_computed_style_handle_destroy(handle);
    }
    require(found_actual && found_expected, "both styles present");
    const auto a = signature(styles.actual, property), e = signature(styles.expected, property);
    bool equal = a.size() == e.size();
    // 1e-4 is far below 1/255; the same float operations produce both sides.
    for (size_t i = 0; i < a.size() && i < e.size(); ++i)
        equal = std::isfinite(a[i]) && std::isfinite(e[i]) && std::fabs(a[i] - e[i]) < .0001f && equal;
    ++checks;
    if (!equal) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s [%s, %s]\n  actual CSS: %s\n  expected CSS: %s\n", label.c_str(), property.c_str(),
                     inlined ? "inline" : "sheet", actual.c_str(), expected.c_str());
        std::fprintf(stderr, "  actual:"); for (float v : a) std::fprintf(stderr, " %g", v);
        std::fprintf(stderr, "\n  expected:"); for (float v : e) std::fprintf(stderr, " %g", v);
        std::fprintf(stderr, "\n");
    }
    aether_style_updates_free(updates, count);
    aether_style_runtime_destroy(runtime);
    aether_doc_destroy(doc);
}
// Direct numeric check of the computed colour of one element.
void check_color(const std::string& css, const char* property, aether_color_rgba want, const std::string& label) {
    aether_doc_t doc{};
    aether_style_runtime_t runtime{};
    require(aether_doc_create(&doc) == AETHER_OK, "create document");
    require(aether_doc_parse_html(doc, "<html><body><div id='x'></div></body></html>") == AETHER_OK, "parse HTML");
    aether_style_runtime_options_t options{};
    options.max_variable_depth = 32;
    options.max_variable_expansion_length = 65536;
    aether_style_environment_t environment{800, 600, 1, 16, 0, 0, 0};
    require(aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime) == AETHER_OK, "create runtime");
    int64_t sheet{};
    require(aether_style_runtime_add_stylesheet(runtime, ("#x{" + css + "}").c_str(), 2, "c.css", &sheet, nullptr) == AETHER_OK, "compile stylesheet");
    aether_style_update_t* updates{};
    const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
    require(count > 0 && updates, "resolve styles");
    const auto node = aether_doc_get_element_by_id(doc, "x");
    bool found = false;
    for (int i = 0; i < count; ++i) {
        aether_node_t n{};
        aether_computed_style_handle_t handle{};
        require(aether_style_runtime_get_update(updates[i], &n, &handle, nullptr) == AETHER_OK, "read update");
        if (n == node) {
            Styles styles;
            require(aether_computed_style_copy(handle, &styles.actual) == AETHER_OK, "copy style");
            const aether_color_rgba got = !std::strcmp(property, "color") ? styles.actual.color : styles.actual.background_color;
            ++checks;
            if (std::fabs(got.r - want.r) > 1e-4f || std::fabs(got.g - want.g) > 1e-4f ||
                std::fabs(got.b - want.b) > 1e-4f || std::fabs(got.a - want.a) > 1e-4f) {
                ++failures;
                std::fprintf(stderr, "FAIL: %s got %g %g %g %g\n", label.c_str(), got.r, got.g, got.b, got.a);
            }
            found = true;
        }
        aether_computed_style_handle_destroy(handle);
    }
    require(found, "element style present");
    aether_style_updates_free(updates, count);
    aether_style_runtime_destroy(runtime);
    aether_doc_destroy(doc);
}

struct Consumer { const char* property; const char* prefix; const char* suffix; };
const Consumer consumers[] = {
    {"color", "", ""}, {"background-color", "", ""}, {"background", "", ""},
    {"border-color", "", ""}, {"border", "3px solid ", ""},
    {"box-shadow", "1px 2px 3px ", ""}, {"text-shadow", "1px 2px 3px ", ""},
    {"background-image", "linear-gradient(", ", #abcdef)"},
    {"background", "linear-gradient(", ", #abcdef)"}
};
std::string declaration(const Consumer& c, const std::string& color) {
    return std::string(c.property) + ":" + c.prefix + color + c.suffix + ";";
}
void invalid(const std::string& value, bool inlined) {
    for (const auto& c : consumers) {
        const auto lower = declaration(c, "#e13c72");
        compare(c.property, lower + declaration(c, value), lower,
                "invalid literal preserves lower declaration", inlined);
        compare(c.property, "--bad:" + value + ";" + lower + declaration(c, "var(--bad, #00ff00)"),
                std::string(c.property) + ":unset;",
                "defined invalid var does not use fallback or revive lower declaration", inlined);
    }
}
} // namespace

int main() {
    // Modern/hsl value equals the legacy literal, on every colour consumer.
    for (const auto& c : consumers) {
        for (bool inlined : {false, true}) {
            compare(c.property, declaration(c, "rgb(255 0 0)"), declaration(c, "#ff0000"), "space rgb", inlined);
            compare(c.property, declaration(c, "rgb(255 0 0 / 50%)"), declaration(c, "rgba(255,0,0,.5)"), "slash percent alpha", inlined);
            compare(c.property, declaration(c, "rgb(255 0 0/.25)"), declaration(c, "rgba(255,0,0,.25)"), "slash without spaces", inlined);
            compare(c.property, declaration(c, "rgba(255 0 0 / .5)"), declaration(c, "rgba(255,0,0,.5)"), "rgba modern", inlined);
            compare(c.property, declaration(c, "rgb(10 10 10 / 50%)"), declaration(c, "rgba(10,10,10,.5)"), "identity with legacy", inlined);
            compare(c.property, declaration(c, "hsla(0,0%,4%,.6)"), declaration(c, "rgba(10.2,10.2,10.2,.6)"), "hsla legacy", inlined);
            compare(c.property, declaration(c, "hsl(0 0% 4% / .6)"), declaration(c, "rgba(10.2,10.2,10.2,.6)"), "hsl modern", inlined);
            compare(c.property, declaration(c, "hsl(120 100% 50% / 25%)"), declaration(c, "rgba(0,255,0,.25)"), "hsl percent alpha", inlined);
            compare(c.property, "--o:.5;" + declaration(c, "rgb(59 130 246/var(--o,1))"), declaration(c, "rgba(59,130,246,.5)"), "var alpha", inlined);
            compare(c.property, "--o:1;" + declaration(c, "rgb(59 130 246/var(--o,1))"), declaration(c, "rgb(59,130,246)"), "var alpha 1", inlined);
            compare(c.property, declaration(c, "rgb(59 130 246/var(--undefined,1))"), declaration(c, "rgb(59,130,246)"), "var alpha fallback", inlined);
            compare(c.property, "--o:50%;" + declaration(c, "rgb(59 130 246 / var(--o,1))"), declaration(c, "rgba(59,130,246,.5)"), "var percent alpha", inlined);
            compare(c.property, "--c:59 130 246;" + declaration(c, "rgb(var(--c)/.5)"), declaration(c, "rgba(59,130,246,.5)"), "var channel list", inlined);
            compare(c.property, "--r:10%;--g:20%;--b:30%;" + declaration(c, "rgb(var(--r) var(--g) var(--b))"), declaration(c, "rgb(10%,20%,30%)"), "var percentages", inlined);
            // Empty custom property leaves `rgb(... /)`: invalid at computed time.
            compare(c.property, "--o:;" + declaration(c, "rgb(59 130 246/var(--o))"), std::string(c.property) + ":unset;", "empty var is invalid", inlined);
            // Substitution cannot manufacture a percentage in modern form either.
            compare(c.property, "--n:10;" + declaration(c, "#e13c72") + declaration(c, "rgb(var(--n)% 20% 30%)"),
                    std::string(c.property) + ":unset;", "substitution cannot manufacture percentage", inlined);
            // Regression guards.
            compare(c.property, declaration(c, "transparent"), declaration(c, "rgba(0,0,0,0)"), "transparent", inlined);
        }
    }
    // Literal and var-time invalid values, modern spellings.
    for (const char* value : {"rgb(1 2 3 /)", "rgb(1 2 3 4)", "rgb(1, 2, 3 / .5)", "rgb(1 2, 3)", "rgb(10, 20%, 30)",
                              "rgb(none, 0, 0)", "hsl(oops)", "hsl(120, 100, 50)", "hsl(120 100%)", "rgb(1 2 3px)",
                              "rgb(10/**/% 20% 30%)", "hsl(120 100% 50% /)"})
        invalid(value, false);
    invalid("rgb(1 2 3 /)", true);
    invalid("hsl(120, 100, 50)", true);

    // Cascade/isolation: only the bad declaration is dropped.
    compare("color", "color:red;color:rgb(1 2 3 /);padding:4px;", "color:red;padding:4px;", "color keeps red");
    compare("background-color", "background-color:blue;background-color:hsl(oops);", "background-color:blue;", "background keeps blue");
    compare("border-color", "border-color:red;border-color:rgb(1 2 3 4);", "border-color:red;", "border keeps red");
    compare("border-top-color", "border-top-color:rgb(34 34 34/var(--d,1));", "border-top-color:#222222;", "border-top-color var");

    // Multi-shadow list with mixed syntaxes.
    compare("box-shadow", "box-shadow:0 1px 2px hsl(0 0% 0% / .5), 0 2px 4px rgb(0 0 0/var(--x,.25));",
            "box-shadow:0 1px 2px rgba(0,0,0,.5), 0 2px 4px rgba(0,0,0,.25);", "box-shadow list");
    compare("box-shadow", "box-shadow:0 0 0 1px rgb(255 255 255 / 5%);", "box-shadow:0 0 0 1px rgba(255,255,255,.05);", "box-shadow ring");
    compare("background-image", "background-image:linear-gradient(to right, rgb(0 0 0 / 50%), hsl(120 100% 50% / .25) 50%, transparent);",
            "background-image:linear-gradient(to right, rgba(0,0,0,.5), rgba(0,255,0,.25) 50%, transparent);", "gradient stops");
    compare("background-image", "--a:.5;background-image:radial-gradient(rgb(255 255 255/var(--a,1)), rgb(0 0 0/0));",
            "background-image:radial-gradient(rgba(255,255,255,.5), rgba(0,0,0,0));", "radial gradient var stops");

    // currentColor is unchanged.
    compare("background-color", "background-color:currentColor;", "background-color:currentColor;", "currentColor background");
    compare("box-shadow", "box-shadow:0 0 2px currentColor;", "box-shadow:0 0 2px currentColor;", "currentColor shadow");

    // Roadmap numbers read directly from the computed style.
    check_color("color:rgb(59 130 246/var(--o,1));--o:.5;", "color", {59 / 255.f, 130 / 255.f, 246 / 255.f, .5f}, "tailwind text opacity");
    check_color("background-color:hsla(0,0%,4%,.6);", "background-color", {10.2f / 255, 10.2f / 255, 10.2f / 255, .6f}, "hsla roadmap");

    std::printf("color_modern_runtime: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
