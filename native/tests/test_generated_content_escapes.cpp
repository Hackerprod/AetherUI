// P0-09 phase 1: CSS string escapes in generated content (::before/::after content).
// Public API only. Text expectations are exact UTF-8 bytes of the generated text node.
#include <aether/aether.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool ok, const std::string& message) { if (!ok) throw std::runtime_error(message); }

std::string hex(const std::string& s) {
    std::string out;
    char buf[4];
    for (unsigned char c : s) { std::snprintf(buf, sizeof buf, "%02X", c); if (!out.empty()) out += ' '; out += buf; }
    return out;
}

struct Generated {
    int nodes = 0;          // generated children of #host (::before + ::after)
    std::string text;       // concatenated generated text
};

// Resolve a document `<div id='host'[ style=...]></div>` against `css` and collect
// the generated nodes (same enumeration as test_css_variable_strings.cpp).
Generated resolve(const std::string& css, const std::string& host_style = "") {
    aether_doc_t doc = nullptr;
    aether_style_runtime_t runtime = nullptr;
    require(aether_doc_create(&doc) == AETHER_OK &&
            aether_doc_parse_html(doc, "<!doctype html><html><body><div id='host'></div></body></html>") == AETHER_OK, "document");
    const auto host = aether_doc_get_element_by_id(doc, "host");
    if (!host_style.empty()) require(aether_element_set_attribute(host, "style", host_style.c_str()) == AETHER_OK, "style attribute");
    aether_style_environment_t env{800, 600, 1, 16, 0, 0, 0};
    require(aether_style_runtime_create(nullptr, &env, nullptr, nullptr, &runtime) == AETHER_OK, "runtime");
    int64_t sheet = 0;
    require(aether_style_runtime_add_stylesheet(runtime, css.c_str(), 2, "generated-content", &sheet, nullptr) == AETHER_OK, "stylesheet");
    aether_style_update_t* updates = nullptr;
    const int count = aether_style_runtime_resolve_subtree(runtime, reinterpret_cast<aether_node_t>(doc), &updates);
    require(count >= 0, "resolve");
    std::vector<aether_node_t> generated;
    for (int i = 0; i < count; ++i) {
        aether_node_t node = nullptr;
        aether_computed_style_handle_t handle = nullptr;
        require(aether_style_runtime_get_update(updates[i], &node, &handle, nullptr) == AETHER_OK, "get_update");
        if (node != host && aether_node_get_parent(node) == host) generated.push_back(node);
        aether_computed_style_handle_destroy(handle);
    }
    aether_style_updates_free(updates, count);
    Generated result;
    result.nodes = static_cast<int>(generated.size());
    std::vector<aether_node_t> pending(generated.rbegin(), generated.rend());
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        char* value = aether_node_get_text_content(current);
        if (value) result.text += value;
        aether_string_free(value);
        for (int i = aether_node_get_child_count(current); i > 0; --i) pending.push_back(aether_node_get_child(current, i - 1));
    }
    aether_style_runtime_destroy(runtime);
    aether_doc_destroy(doc);
    return result;
}

void expect_text(const std::string& value, const std::string& expected, const std::string& extra = "",
                 const std::string& host_style = "") {
    const auto g = resolve("#host::before{content:" + value + "}" + extra, host_style);
    require(g.nodes == 1 && g.text == expected,
            "content:" + value + " expected [" + hex(expected) + "] actual [" + hex(g.text) + "] nodes=" + std::to_string(g.nodes));
}
void expect_no_node(const std::string& value) {
    const auto g = resolve("#host::before{content:" + value + "}");
    require(g.nodes == 0, "content:" + value + " must not create a node, nodes=" + std::to_string(g.nodes));
}

void escapes() {
    expect_text(R"("\f00c")", "\xEF\x80\x8C");
    expect_text(R"('\f00d')", "\xEF\x80\x8D");
    expect_text(R"("\F00C ")", "\xEF\x80\x8C");              // one whitespace consumed
    expect_text(R"("\f00c x")", "\xEF\x80\x8C" "x");
    expect_text(R"("\f00c9")", "\xF3\xB0\x83\x89");           // greedy 6 digits: U+F00C9
    expect_text(R"("\41 B")", "AB");
    expect_text(R"("\0")", "\xEF\xBF\xBD");
    expect_text(R"("\d800")", "\xEF\xBF\xBD");
    expect_text(R"("\110000")", "\xEF\xBF\xBD");
    expect_text("\"a\\\nb\"", "ab");                          // backslash-newline continuation
    expect_text("\"a\\\r\nb\"", "ab");                        // CRLF is one unit
    expect_text(R"("\22 \27")", "\"'");
    expect_text(R"("\\")", "\\");
    expect_text(R"("\g")", "g");
    expect_text(R"("a" "\f00c")", "a\xEF\x80\x8C");
    expect_text(R"("a""b")", "ab");
    expect_text(R"("a"  "b")", "ab");
    expect_text(R"("a"/*c*/"b")", "ab");
    expect_text(R"("\f00c\a")", "\xEF\x80\x8C\n");
    expect_text("\"\xC3\xA9\\e9 \xE6\x97\xA5\"", "\xC3\xA9\xC3\xA9\xE6\x97\xA5");  // raw UTF-8 passes through
    expect_text(R"("\1f600")", "\xF0\x9F\x98\x80");
    expect_text(R"("\f00c")", "\xEF\x80\x8C", "", "");
}

void alt_text_tail() {
    expect_text(R"("\f00c" / "")", "\xEF\x80\x8C");
    expect_text(R"("\f00c"/"icon")", "\xEF\x80\x8C");
    expect_text(R"("a" "b" / "x" "y")", "ab");
    expect_no_node(R"(/ "x")");
    expect_no_node(R"("a" /)");
    expect_no_node(R"("a" / "x" / "y")");
    expect_no_node(R"("a" / attr(x))");
}

void variables() {
    expect_text("var(--fa)", "\xEF\x80\x8C", "#host{--fa:\"\\f00c\"}");
    expect_text("var(--fa)", "\xEF\x80\x8D", "", "--fa:'\\f00d'");   // inline style attribute
    expect_text("var(--fa)/\"\"", "\xEF\x80\x8C", "#host{--fa:\"\\f00c\"}");
    expect_text("var(--fa)", "a\xEF\x80\x8C", "#host{--fa:\"a\" \"\\f00c\"}");
}

void rejected_and_untouched() {
    expect_no_node("attr(x)");
    expect_no_node("counter(c)");
    expect_no_node("none");
    expect_no_node("normal");
    expect_no_node("open-quote");
    expect_no_node("\"a\" attr(x)");
    expect_no_node("\"a\nb\"");     // bare newline in a string
    expect_no_node("\"abc");        // unterminated
    expect_no_node("\"abc\\");
    expect_no_node("url(x.png)");
    // content:"" still creates an (empty) generated node.
    const auto empty = resolve("#host::before{content:\"\"}");
    require(empty.nodes == 1 && empty.text.empty(), "content:'' keeps an empty generated node");
}

// ---- layout ----
struct Measure {
    // 10px per Unicode scalar, height 10, baseline 8.
    static aether_text_metrics_t measure(const char* text, const aether_computed_style_t*, float, void*) {
        int scalars = 0;
        for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p; ++p) if ((*p & 0xC0) != 0x80) ++scalars;
        return {static_cast<float>(scalars) * 10.f, 10.f, 8.f};
    }
};
struct Layout {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t map{};
    aether_layout_engine_t engine{}; aether_layout_result_t result{};
    explicit Layout(const std::string& css, const std::string& host_style = "") {
        require(aether_doc_create(&doc) == AETHER_OK &&
                aether_doc_parse_html(doc, "<html><body><div id='host'></div></body></html>") == AETHER_OK, "document");
        if (!host_style.empty())
            require(aether_element_set_attribute(aether_doc_get_element_by_id(doc, "host"), "style", host_style.c_str()) == AETHER_OK, "style attr");
        aether_style_environment_t env{800, 600, 1, 16, 0, 0, 0};
        require(aether_style_runtime_create(nullptr, &env, nullptr, nullptr, &runtime) == AETHER_OK, "runtime");
        require(aether_layout_create(Measure::measure, nullptr, &engine) == AETHER_OK, "engine");
        const std::string all = "*{margin:0;padding:0;border:0;box-sizing:content-box}html,body,div{display:block}" + css;
        int64_t sheet = 0;
        require(aether_style_runtime_add_stylesheet(runtime, all.c_str(), 0, "layout", &sheet, nullptr) == AETHER_OK, "sheet");
        aether_style_update_t* updates{};
        const int n = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        require(n >= 0, "resolve");
        aether_style_updates_free(updates, n);
        require(aether_style_runtime_create_resolved_style_map(runtime, doc, &map) == AETHER_OK, "map");
        require(aether_layout_layout(engine, doc, map, 800, 600, nullptr, nullptr, &result) == AETHER_OK && result, "layout");
    }
    ~Layout() {
        aether_layout_result_destroy(result); aether_layout_destroy(engine);
        aether_style_map_destroy(map); aether_style_runtime_destroy(runtime); aether_doc_destroy(doc);
    }
    aether_layout_box_t host() {
        auto box = aether_layout_result_find_primary_box(result, aether_doc_get_element_by_id(doc, "host"));
        require(box, "host box");
        return box;
    }
};
void near(float actual, float expected, const std::string& what) {
    require(std::fabs(actual - expected) < 0.01f, what + " expected " + std::to_string(expected) + " actual " + std::to_string(actual));
}

void layout_cases() {
    // content:"" keeps the generated box: absolutely positioned 16x16 at (4,2).
    {
        Layout l("#host{position:relative;width:40px;height:20px}"
                 "#host::before{content:'';position:absolute;left:4px;top:2px;width:16px;height:16px}");
        require(aether_layout_box_get_child_count(l.host()) == 1, "content:'' box exists");
        const auto r = aether_layout_box_get_border_box(aether_layout_box_get_child(l.host(), 0));
        near(r.x, 4, "x"); near(r.y, 2, "y"); near(r.width, 16, "w"); near(r.height, 16, "h");
    }
    // Icon box via escape: one glyph (10px with the test measurer), not "f00c" (40px).
    {
        Layout l("#host{--fa:\"\\f00c\";width:200px}#host::before{content:var(--fa);display:inline-block}");
        require(aether_layout_box_get_child_count(l.host()) == 1, "icon box exists");
        const auto r = aether_layout_box_get_border_box(aether_layout_box_get_child(l.host(), 0));
        near(r.width, 10, "var(--fa) icon width");
    }
    {
        Layout l("#host{width:200px}#host::before{content:\"\\f00c\";display:inline-block}");
        const auto r = aether_layout_box_get_border_box(aether_layout_box_get_child(l.host(), 0));
        near(r.width, 10, "literal icon width");
    }
    // Alt-text tail and inline style attribute reach layout too.
    {
        Layout l("#host{width:200px}#host::before{content:var(--fa)/\"\";display:inline-block}", "--fa:'\\f00d'");
        const auto r = aether_layout_box_get_border_box(aether_layout_box_get_child(l.host(), 0));
        near(r.width, 10, "alt-tail icon width");
    }
    // text-transform must leave the PUA glyph untouched (width stays one scalar).
    {
        Layout l("#host{width:200px;text-transform:uppercase}#host::before{content:\"\\f00c\";display:inline-block}");
        const auto r = aether_layout_box_get_border_box(aether_layout_box_get_child(l.host(), 0));
        near(r.width, 10, "uppercase icon width");
    }
    const auto upper = resolve("#host{text-transform:uppercase}#host::before{content:\"\\f00c a\"}");
    // Uppercasing may rewrite the ASCII tail but must keep the PUA scalar bytes.
    // (the space after \f00c is consumed by the escape)
    require(upper.text == "\xEF\x80\x8C" "a" || upper.text == "\xEF\x80\x8C" "A",
            "text-transform keeps U+F00C, actual [" + hex(upper.text) + "]");
}
} // namespace

int main() {
    try {
        escapes();
        alt_text_tail();
        variables();
        rejected_and_untouched();
        layout_cases();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
    std::puts("generated content escapes ok");
    return 0;
}
