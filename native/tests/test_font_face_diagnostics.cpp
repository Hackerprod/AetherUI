// FONT-DIAG: AETHER-CSS-FONT-FORMAT diagnostics for @font-face src entries this engine cannot load.
// Engine-specific addition: Blink emits nothing at parse/selection time (font_face.cc:1042-1051 silently omits
// unsupported entries, css_font_face_src_value.cc:88-103). The entry stays in the face table and the host
// falls through to the next src (css_font_face.cc:157-201). "No usable src" is a host diagnostic, not tested here.
// Also covers the -variations format hints (at_rule_descriptor_parser.cc:85-91, css_parsing_utils.cc:6768-6775).
#include <aether/aether.h>
#include "../src/style_runtime/font_face_table.h"

#include <cstring>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool ok, const std::string& message) { if (!ok) throw std::runtime_error(message); }

struct Diag { std::string code, property, value, message; };

struct Fixture {
    aether_doc_t doc = nullptr;
    aether_style_runtime_t runtime = nullptr;
    aether_style_environment_t env{800, 600, 1, 16, 0, 0, 0};
    std::vector<Diag> diags;
    static void diag(const char* code, const char* property, const char* value, const char* message, void* user) {
        static_cast<Fixture*>(user)->diags.push_back({code ? code : "", property ? property : "", value ? value : "", message ? message : ""});
    }
    Fixture() {
        require(aether_doc_create(&doc) == AETHER_OK &&
                aether_doc_parse_html(doc, "<!doctype html><html><body><div id='a'></div></body></html>") == AETHER_OK, "document");
        aether_style_runtime_options_t options{};
        require(aether_style_runtime_create(&options, &env, diag, this, &runtime) == AETHER_OK, "runtime");
    }
    ~Fixture() {
        if (runtime) aether_style_runtime_destroy(runtime);
        if (doc) aether_doc_destroy(doc);
    }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    void add(const std::string& css) {
        int64_t handle = 0;
        require(aether_style_runtime_add_stylesheet(runtime, css.c_str(), 2, "faces", &handle, nullptr) == AETHER_OK, "add_stylesheet");
    }
    void resolve() {
        aether_style_update_t* updates = nullptr;
        const int n = aether_style_runtime_resolve_subtree(runtime, reinterpret_cast<aether_node_t>(doc), &updates);
        require(n >= 0, "resolve");
        for (int i = 0; i < n; ++i) {
            aether_node_t node = nullptr; aether_computed_style_handle_t handle = nullptr; uint32_t impact = 0;
            if (aether_style_runtime_get_update(updates[i], &node, &handle, &impact) == AETHER_OK) aether_computed_style_handle_destroy(handle);
        }
        aether_style_updates_free(updates, n);
    }
    int count(const char* code) const {
        int n = 0;
        for (const auto& d : diags) if (d.code == code) ++n;
        return n;
    }
    int supported(uint32_t face, uint32_t src) {
        aether_font_face_src_t s{}; s.struct_size = sizeof s;
        require(aether_style_runtime_font_face_get_src(runtime, face, src, &s) == AETHER_OK, "get_src");
        return s.supported;
    }
    uint32_t face_count() { return aether_style_runtime_font_face_count(runtime); }
};

const char* FORMAT = "AETHER-CSS-FONT-FORMAT";

void woff2_then_ttf() {
    Fixture f;
    f.add("@font-face{font-family:A;src:url(a.woff2) format(\"woff2\"),url(a.ttf) format(\"truetype\")}");
    require(f.face_count() == 1, "face kept");
    require(f.supported(0, 0) == 0 && f.supported(0, 1) == 1, "woff2 unsupported, ttf supported (fall-through order kept)");
    require(f.diags.size() == 1 && f.count(FORMAT) == 1, "exactly one diagnostic: the woff2 entry");
    require(f.diags[0].value == "a.woff2" && f.diags[0].property == "src", "value is the url as written");
    require(f.diags[0].message.find("woff2") != std::string::npos && f.diags[0].message.find("next src entry is tried") != std::string::npos, "message names format and fall-through");
}

void woff2_only_keeps_face() {
    Fixture f;
    f.add("@font-face{font-family:A;src:url(a.woff2) format(\"woff2\")}");
    require(f.face_count() == 1, "face stays in the table (ends failed at the host, css_font_face.cc:205-211)");
    require(f.diags.size() == 1 && f.count(FORMAT) == 1, "one FORMAT and nothing else (no compile-time no-src diagnostic)");
}

void seven_rules_per_add() {
    std::string css;
    for (int w = 300; w <= 900; w += 100)
        css += "@font-face{font-family:Inter;font-weight:" + std::to_string(w) + ";src:url(/lib/inter/i" + std::to_string(w) + ".woff2) format(\"woff2\")}";
    Fixture f;
    f.add(css);
    require(f.count(FORMAT) == 7 && f.diags.size() == 7, "7 FORMAT for 7 faces");
    f.resolve(); f.resolve();
    require(f.diags.size() == 7, "resolve never repeats compile-time diagnostics");
    f.add(css);
    require(f.count(FORMAT) == 14, "a new add_stylesheet reports again (per add)");
}

void variations_hints() {
    Fixture f;
    f.add("@font-face{font-family:V;src:url(v.bin) format(\"truetype-variations\"),url(w.bin) format(\"opentype-variations\")}");
    require(f.supported(0, 0) == 1 && f.supported(0, 1) == 1, "variations hints are decodable (sfnt)");
    require(f.diags.empty(), "no diagnostic for variations hints");
    Fixture g;
    g.add("@font-face{font-family:C;src:url(c.ttc) format(\"collection\"),url(c.woff) format(\"woff\")}");
    require(g.supported(0, 0) == 0 && g.supported(0, 1) == 0 && g.count(FORMAT) == 2, "collection and woff are reported");
}

void local_and_hintless() {
    Fixture f;
    f.add("@font-face{font-family:L;src:local(Arial)}");
    require(f.face_count() == 1 && f.diags.empty(), "local() is a valid source: no native diagnostic");
    Fixture g;
    g.add("@font-face{font-family:H;src:url(a.woff2)}");
    require(g.count(FORMAT) == 1 && g.diags[0].message.find("no format() hint") != std::string::npos, "hint-less url wording");
    Fixture d;
    d.add("@font-face{font-family:D;src:url(data:font/woff2;base64,AAAA)}");
    require(d.count(FORMAT) == 1 && d.diags[0].message.find("no format() hint") != std::string::npos, "hint-less data: woff2");
    Fixture ok;
    ok.add("@font-face{font-family:D;src:url(data:font/ttf;base64,AAAA)}");
    require(ok.diags.empty(), "hint-less ttf data url is fine");
}

void conditional_rules() {
    Fixture f;
    f.add("@media (min-width:99999px){@font-face{font-family:M;src:url(m.woff2) format(\"woff2\")}}");
    require(f.count(FORMAT) == 1, "conditional @media face is compiled, hence reported at compile time");
    Fixture g;
    g.add("@supports (not (display:block)){@font-face{font-family:S;src:url(s.woff2) format(\"woff2\")}}");
    require(g.diags.empty() && g.face_count() == 0, "false @supports: not compiled, not reported");
}

void code_prefix_and_long_value() {
    require(std::strncmp(FORMAT, "AETHER-CSS-FONT-FACE", 20) != 0, "code must not collide with the FONT-FACE prefix counter in test_font_face_table.cpp:46");
    Fixture f;
    f.add("@font-face{font-family:L;src:url(" + std::string(500, 'x') + ".woff2)}");
    require(f.count(FORMAT) == 1 && f.diags[0].value.size() <= 203, "long values are truncated");
}
} // namespace

int main() {
    struct Case { const char* name; void (*fn)(); };
    const Case cases[] = {
        {"woff2_then_ttf", woff2_then_ttf}, {"woff2_only_keeps_face", woff2_only_keeps_face},
        {"seven_rules_per_add", seven_rules_per_add}, {"variations_hints", variations_hints},
        {"local_and_hintless", local_and_hintless}, {"conditional_rules", conditional_rules},
        {"code_prefix_and_long_value", code_prefix_and_long_value},
    };
    int failed = 0;
    for (const auto& c : cases) {
        try { c.fn(); std::printf("ok   %s\n", c.name); }
        catch (const std::exception& e) { ++failed; std::printf("FAIL %s: %s\n", c.name, e.what()); }
    }
    return failed ? 1 : 0;
}
