// P0-09 phase 2: @font-face face table, selection and used font family (ABI 0.42).
// Expected numbers: weight matrix measured in headless Chrome (15 face sets x 20 requested weights,
// glyph advance = face weight, so the width names the chosen face); descriptor edge cases measured the
// same way. The engine never reads font bytes: faces are declared, "loaded" through the ABI, and the
// used family string is observed on the computed style.
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include "../src/style_runtime/font_face_table.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool ok, const std::string& message) { if (!ok) throw std::runtime_error(message); }
std::string num(long long v) { return std::to_string(v); }

// ---------------------------------------------------------------- runtime fixture
struct Src { int kind = 0; std::string value, format; int supported = 0; };
struct Face {
    uint32_t id = 0;
    std::string family;
    int lo = 0, hi = 0, style = 0;
    uint32_t state = 0;
    std::string range;
    std::vector<Src> srcs;
};
struct Item {
    std::string family, used;
    int weight = 0;
    uint32_t impact = 0;
    std::vector<unsigned char> bytes; // whole flat struct (no list payloads in these fixtures)
};
using Result = std::map<std::string, Item>;

struct Fixture {
    aether_doc_t doc = nullptr;
    aether_style_runtime_t runtime = nullptr;
    aether_style_environment_t env{800, 600, 1, 16, 0, 0, 0};
    int diagnostics = 0;
    static void diag(const char* code, const char*, const char*, const char*, void* user) {
        if (code && std::strncmp(code, "AETHER-CSS-FONT-FACE", 20) == 0) ++static_cast<Fixture*>(user)->diagnostics;
    }
    explicit Fixture(const std::string& body = "<div id='a'></div><div id='b'></div><div id='c'></div>") {
        require(aether_doc_create(&doc) == AETHER_OK &&
                aether_doc_parse_html(doc, ("<!doctype html><html><body>" + body + "</body></html>").c_str()) == AETHER_OK, "document");
        aether_style_runtime_options_t options{};
        require(aether_style_runtime_create(&options, &env, diag, this, &runtime) == AETHER_OK, "runtime");
    }
    ~Fixture() {
        if (runtime) aether_style_runtime_destroy(runtime);
        if (doc) aether_doc_destroy(doc);
    }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    int64_t add(const std::string& css, int layer = 2) {
        int64_t handle = 0;
        require(aether_style_runtime_add_stylesheet(runtime, css.c_str(), layer, "faces", &handle, nullptr) == AETHER_OK, "add_stylesheet");
        return handle;
    }
    std::vector<Face> faces() {
        std::vector<Face> out;
        const auto count = aether_style_runtime_font_face_count(runtime);
        for (uint32_t i = 0; i < count; ++i) {
            aether_font_face_info_t info{};
            info.struct_size = sizeof info;
            require(aether_style_runtime_font_face_get(runtime, i, &info) == AETHER_OK, "face_get");
            Face f;
            f.id = info.face_id; f.family = info.family; f.lo = info.weight_lo; f.hi = info.weight_hi;
            f.style = info.style; f.state = info.state; f.range = info.unicode_range ? info.unicode_range : "";
            for (uint32_t s = 0; s < info.src_count; ++s) {
                aether_font_face_src_t src{};
                src.struct_size = sizeof src;
                require(aether_style_runtime_font_face_get_src(runtime, i, s, &src) == AETHER_OK, "face_get_src");
                f.srcs.push_back({src.kind, src.url_or_name, src.format ? src.format : "", src.supported});
            }
            out.push_back(std::move(f));
        }
        return out;
    }
    void state(uint32_t id, uint32_t st) {
        require(aether_style_runtime_font_face_set_state(runtime, id, st) == AETHER_OK, "set_state " + num(id));
    }
    // Marks every face whose first src url equals `url` as loaded; returns its id.
    uint32_t load(const std::string& url) {
        for (const auto& f : faces())
            if (!f.srcs.empty() && f.srcs[0].value == url) { state(f.id, 1); return f.id; }
        throw std::runtime_error("no face for " + url);
    }
    std::string url_of(uint32_t id) {
        for (const auto& f : faces()) if (f.id == id) return f.srcs.empty() ? "" : f.srcs[0].value;
        return "?";
    }
    Result resolve(bool use_environment = false) {
        aether_style_update_t* updates = nullptr;
        const int count = use_environment
            ? aether_style_runtime_set_environment(runtime, &env, reinterpret_cast<aether_node_t>(doc), &updates)
            : aether_style_runtime_resolve_subtree(runtime, reinterpret_cast<aether_node_t>(doc), &updates);
        require(count >= 0, "resolve");
        Result out;
        for (int i = 0; i < count; ++i) {
            aether_node_t node = nullptr;
            aether_computed_style_handle_t handle = nullptr;
            uint32_t impact = 0;
            require(aether_style_runtime_get_update(updates[i], &node, &handle, &impact) == AETHER_OK, "get_update");
            char* id = aether_element_get_attribute(node, "id");
            if (id) {
                aether_computed_style_t style{};
                require(aether_computed_style_copy(handle, &style) == AETHER_OK, "style copy");
                Item item;
                item.family = style.font_family;
                item.used = style.font_used_family;
                require(std::memchr(style.font_used_family, 0, sizeof style.font_used_family) != nullptr, "used family terminated");
                item.weight = style.font_weight;
                item.impact = impact;
                item.bytes.assign(reinterpret_cast<unsigned char*>(&style), reinterpret_cast<unsigned char*>(&style) + sizeof style);
                aether_computed_style_free(&style);
                out[id] = std::move(item);
                aether_string_free(id);
            }
            aether_computed_style_handle_destroy(handle);
        }
        aether_style_updates_free(updates, count);
        return out;
    }
};

// ---------------------------------------------------------------- ABI shape
void abi_shape() {
    require(AETHER_ABI_VERSION_GET_MAJOR(aether_abi_version()) == 0 && AETHER_ABI_VERSION_GET_MINOR(aether_abi_version()) >= 42, "ABI >= 0.42");
    require((aether_abi_capabilities() & AETHER_CAPABILITY_FONT_FACES) == AETHER_CAPABILITY_FONT_FACES, "capability bit");
    require(AETHER_CAPABILITY_FONT_FACES == (UINT64_C(1) << 10), "capability bit 10");
    require(sizeof(aether_computed_style_t) == 1424 && aether_computed_style_size() == 1424, "style size 1424 (ABI 0.46 appended letter_spacing)");
    require(offsetof(aether_computed_style_t, font_used_family) == 1352, "used family appended at 1352");
    require(offsetof(aether_computed_style_t, transition_timing) == 1348, "earlier offsets unchanged");
    require(sizeof(((aether_computed_style_t*)nullptr)->font_used_family) == 64, "used family 64 bytes");
}

// ---------------------------------------------------------------- table parsing
void table_basics() {
    Fixture f;
    f.add("@font-face{font-family:Inter;font-weight:600;src:url(a.woff2) format(\"woff2\"),url(a.ttf) format(\"truetype\")}");
    const auto faces = f.faces();
    require(faces.size() == 1, "one face");
    const auto& face = faces[0];
    require(face.family == "Inter" && face.lo == 600 && face.hi == 600 && face.style == 0 && face.state == 0 && face.range.empty(), "face fields");
    require(face.srcs.size() == 2, "two srcs");
    require(face.srcs[0].kind == 0 && face.srcs[0].value == "a.woff2" && face.srcs[0].format == "woff2" && face.srcs[0].supported == 0,
            "woff2 entry kept, unsupported");
    require(face.srcs[1].kind == 0 && face.srcs[1].value == "a.ttf" && face.srcs[1].format == "truetype" && face.srcs[1].supported == 1,
            "ttf entry supported");
    require(face.id >= 1, "id");
}

struct One { std::vector<Face> faces; int diagnostics = 0; };
One parse_one(const std::string& block) {
    Fixture f;
    f.add(block);
    return {f.faces(), f.diagnostics};
}
std::string face_css(const std::string& descriptors) { return "@font-face{" + descriptors + "}"; }

void weight_descriptors() {
    struct W { const char* css; int lo, hi; };
    const W valid[] = {
        {"font-weight:200 900", 200, 900}, {"font-weight:900 100", 100, 900}, {"font-weight:bold", 700, 700},
        {"font-weight:normal", 400, 400}, {"font-weight:1", 1, 1}, {"font-weight:1000", 1000, 1000},
        {"font-weight:600", 600, 600}, {"font-weight:100 100", 100, 100},
        // later declaration wins; an invalid later one is ignored
        {"font-weight:300;font-weight:700", 700, 700}, {"font-weight:700;font-weight:bolder", 700, 700},
        {"", 400, 400},
    };
    for (const auto& w : valid) {
        const auto one = parse_one(face_css(std::string("font-family:W;src:url(w.ttf);") + w.css));
        require(one.faces.size() == 1, std::string("valid weight face: ") + w.css);
        require(one.faces[0].lo == w.lo && one.faces[0].hi == w.hi,
                std::string("weight ") + w.css + " -> " + num(one.faces[0].lo) + ".." + num(one.faces[0].hi));
    }
    // Chrome ignores an invalid weight descriptor and keeps the face valid with the default 400.
    for (const char* bad : {"font-weight:bolder", "font-weight:lighter", "font-weight:1500", "font-weight:0", "font-weight:calc(300 + 100)",
                            "font-weight:normal bold", "font-weight:350.5", "font-weight:foo", "font-weight:100 200 300"}) {
        const auto one = parse_one(face_css(std::string("font-family:W;src:url(w.ttf);") + bad));
        require(one.faces.size() == 1, std::string("face stays valid: ") + bad);
        require(one.faces[0].lo == 400 && one.faces[0].hi == 400, std::string("default weight for ") + bad);
    }
}

void style_descriptors() {
    struct S { const char* css; int style; };
    for (const S& s : {S{"font-style:normal", 0}, S{"font-style:italic", 1}, S{"font-style:oblique", 2}, S{"font-style:oblique 10deg", 2},
                       S{"font-style:oblique 10deg 20deg", 2}, S{"font-style:slanted", 0}, S{"font-style:italic oblique", 0}, S{"", 0}}) {
        const auto one = parse_one(face_css(std::string("font-family:S;src:url(s.ttf);") + s.css));
        require(one.faces.size() == 1 && one.faces[0].style == s.style, std::string("style ") + s.css);
    }
}

void dropped_rules() {
    // no src / no family / generic family / !important in a descriptor / malformed or src-less -> no face
    for (const char* css : {"font-family:A", "src:url(a.ttf)", "font-family:serif;src:url(a.ttf)", "font-family:sans-serif;src:url(a.ttf)",
                            "font-family:A;src:url(a.ttf)!important", "font-family:A!important;src:url(a.ttf)",
                            "font-family:A;src:foo", "font-family:A;src:format(\"truetype\")",
                            "font-family:A;src:", "font-family:A B C D;src:url(a.ttf) bogus(1)", "font-family:inherit;src:url(a.ttf)"}) {
        const auto one = parse_one(face_css(css));
        require(one.faces.empty(), std::string("rule dropped: ") + css);
        require(one.diagnostics == 1, std::string("diagnostic for dropped rule: ") + css);
    }
    // Inverted (was: `src:url(a.ttf), foo` dropped the rule). Blink's ConsumeFontFaceSrc skips only the bad entry up to
    // the next comma and keeps the descriptor when any entry survives (at_rule_descriptor_parser.cc:219-262,
    // "values->length() ? values : nullptr"), so the face keeps a.ttf.
    const auto keeps = parse_one(face_css("font-family:A;src:url(a.ttf), foo"));
    require(keeps.faces.size() == 1 && keeps.faces[0].srcs.size() == 1 && keeps.faces[0].srcs[0].value == "a.ttf" &&
            keeps.diagnostics == 0, "bad trailing entry skipped, a.ttf kept");
    // A later valid descriptor repairs an earlier invalid one; a quoted generic keyword is an ordinary name.
    require(parse_one(face_css("font-family:serif;font-family:Good;src:url(a.ttf)")).faces.size() == 1, "later valid family wins");
    require(parse_one(face_css("font-family:\"serif\";src:url(a.ttf)")).faces.size() == 1, "quoted generic accepted");
    // !important drops only that declaration; the rest of the rule survives.
    const auto mixed = parse_one(face_css("font-family:A;src:url(a.ttf);font-weight:700!important"));
    require(mixed.faces.size() == 1 && mixed.faces[0].lo == 400, "important weight ignored, face valid");
    // Unknown descriptors / font-display / comments are ignored.
    const auto extra = parse_one(face_css("font-display:swap;/* c */font-family:A /* x */;src:url(a.ttf);foo:bar;size-adjust:90%"));
    require(extra.faces.size() == 1 && extra.faces[0].family == "A", "extra descriptors ignored");
}

void family_names() {
    const auto q = parse_one(face_css("font-family:\"Q Q\";src:url(a.ttf)"));
    require(q.faces.size() == 1 && q.faces[0].family == "Q Q", "quoted multiword");
    const auto u = parse_one(face_css("font-family:Q Q;src:url(a.ttf)"));
    require(u.faces.size() == 1 && u.faces[0].family == "Q Q", "unquoted multiword");
    const auto e = parse_one(face_css("font-family:\\43 s;src:url(a.ttf)"));
    require(e.faces.size() == 1 && e.faces[0].family == "Cs", "escaped ident");
    const auto two = parse_one(face_css("font-family:A,B;src:url(a.ttf)"));
    require(two.faces.empty(), "a family list is not a valid descriptor");
}

void src_descriptors() {
    const auto local = parse_one(face_css("font-family:L;src:local(Arial)"));
    require(local.faces.size() == 1 && local.faces[0].srcs.size() == 1, "local face");
    require(local.faces[0].srcs[0].kind == 1 && local.faces[0].srcs[0].value == "Arial" && local.faces[0].srcs[0].supported == 0, "local() recorded, never supported");
    const auto q = parse_one(face_css("font-family:L;src:local(\"Arial Narrow\"),url(\"x y.ttf\") format('opentype') tech(variations)"));
    require(q.faces.size() == 1 && q.faces[0].srcs.size() == 2, "mixed srcs");
    require(q.faces[0].srcs[0].value == "Arial Narrow" && q.faces[0].srcs[1].value == "x y.ttf" &&
            q.faces[0].srcs[1].format == "opentype" && q.faces[0].srcs[1].supported == 1, "quoted url, format, tech");
    struct U { const char* src; int supported; const char* fmt; };
    for (const U& u : {U{"url(a.TTF?v=1#x)", 1, ""}, U{"url(a.otf)", 1, ""}, U{"url(a.woff2)", 0, ""}, U{"url(a.woff)", 0, ""},
                       U{"url(a.svg)", 0, ""}, U{"url(a)", 0, ""}, 
                       U{"url(a.bin) format(\"truetype\")", 1, "truetype"}, U{"url(a.ttf) format(\"woff2\")", 0, "woff2"},
                       U{"url(data:font/ttf;base64,AAAA)", 1, ""}, U{"url(data:application/octet-stream;base64,AAAA)", 0, ""},
                       U{"url(data:text/plain,hello)", 0, ""}}) {
        const auto one = parse_one(face_css(std::string("font-family:F;src:") + u.src));
        require(one.faces.size() == 1 && one.faces[0].srcs.size() == 1, std::string("src parsed: ") + u.src);
        require(one.faces[0].srcs[0].supported == u.supported && one.faces[0].srcs[0].format == u.fmt, std::string("supported flag: ") + u.src);
    }
    // Flipped (was: url(a.eot) format("embedded-opentype") kept as an unsupported entry). Blink drops the entry:
    // IsSupportedFontFormat is false for embedded-opentype/svg (at_rule_descriptor_parser.cc:85-91,
    // css_parsing_utils.cc:6768-6775) and ConsumeFontFaceSrcURI returns nullptr (at_rule_descriptor_parser.cc:150-153),
    // so a rule whose only entry is eot has no src and is dropped.
    require(parse_one(face_css("font-family:F;src:url(a.eot) format(\"embedded-opentype\")")).faces.empty(), "eot-only rule dropped");
    // The woff2-first launcher list resolves to the ttf entry (first supported entry).
    const auto both = parse_one(face_css("font-family:F;src:url(f.woff2) format(\"woff2\"),url(f.ttf) format(\"truetype\")"));
    int first_supported = -1;
    for (size_t i = 0; i < both.faces[0].srcs.size(); ++i) if (both.faces[0].srcs[i].supported) { first_supported = static_cast<int>(i); break; }
    require(first_supported == 1 && both.faces[0].srcs[first_supported].value == "f.ttf", "ttf entry wins");
    // Out-of-range indices.
    Fixture f;
    f.add(face_css("font-family:F;src:url(f.ttf)"));
    aether_font_face_src_t src{}; src.struct_size = sizeof src;
    aether_font_face_info_t info{}; info.struct_size = sizeof info;
    require(aether_style_runtime_font_face_get_src(f.runtime, 0, 1, &src) == AETHER_ERROR_INVALID_ARGUMENT, "src index range");
    require(aether_style_runtime_font_face_get_src(f.runtime, 1, 0, &src) == AETHER_ERROR_INVALID_ARGUMENT, "face index range");
    require(aether_style_runtime_font_face_get(f.runtime, 1, &info) == AETHER_ERROR_INVALID_ARGUMENT, "face get range");
    require(aether_style_runtime_font_face_get(f.runtime, 0, nullptr) == AETHER_ERROR_NULL_ARG, "null out");
    require(aether_style_runtime_font_face_set_state(f.runtime, 9999, 1) == AETHER_ERROR_INVALID_ARGUMENT, "unknown face id");
    require(aether_style_runtime_font_face_set_state(f.runtime, 1, 7) == AETHER_ERROR_INVALID_ARGUMENT, "bad state");
}

void unicode_range() {
    const auto one = parse_one(face_css("font-family:R;src:url(r.ttf);unicode-range:U+F000-F8FF,U+26"));
    require(one.faces.size() == 1 && one.faces[0].range == "U+F000-F8FF,U+26", "unicode-range stored canonical");
    const auto lower = parse_one(face_css("font-family:R;src:url(r.ttf);unicode-range:u+f000-f8ff, u+4??"));
    require(lower.faces[0].range == "U+F000-F8FF,U+4??", "canonical uppercase: " + lower.faces[0].range);
    for (const char* bad : {"unicode-range:foo", "unicode-range:U+110000", "unicode-range:U+5-3", "unicode-range:U+ZZ", "unicode-range:U+1234567"}) {
        const auto b = parse_one(face_css(std::string("font-family:R;src:url(r.ttf);") + bad));
        require(b.faces.size() == 1 && b.faces[0].range.empty(), std::string("invalid unicode-range ignored: ") + bad);
    }
    // Stored but not applied by layout: select with code point 0 ignores it, with a code point honours it.
    aether::fontface::candidate_s c;
    const auto def = aether::fontface::parse_font_face("font-family:R;src:url(r.ttf);unicode-range:U+42-43");
    require(def != nullptr, "def");
    c.id = 1; c.def = def.get();
    require(aether::fontface::select_face({c}, "R", 400, 0, 0) == 1, "code point 0 ignores the range");
    require(aether::fontface::select_face({c}, "R", 400, 0, 0x42) == 1, "inside range");
    require(aether::fontface::select_face({c}, "R", 400, 0, 0x41) == 0, "outside range");
}

void conditional_faces() {
    Fixture f;
    f.add("@media (min-width:500px){@font-face{font-family:Wide;src:url(wide.ttf)}}"
          "@media (max-width:300px){@font-face{font-family:Narrow;src:url(narrow.ttf)}}"
          "@supports (display:flex){@font-face{font-family:Sup;src:url(sup.ttf)}}"
          "@supports (foo:bar){@font-face{font-family:NoSup;src:url(nosup.ttf)}}"
          "@font-face{font-family:Plain;src:url(plain.ttf)}");
    auto names = [&] { std::string s; for (const auto& x : f.faces()) s += x.family + ","; return s; };
    require(names() == "Wide,Sup,Plain,", "800px: " + names());
    const auto version = aether_style_runtime_font_face_table_version(f.runtime);
    require(version > 0, "version");
    require(aether_style_runtime_font_face_table_version(f.runtime) == version, "version stable without change");
    f.env.viewport_width = 250;
    f.resolve(true);
    require(names() == "Narrow,Sup,Plain,", "250px: " + names());
    require(aether_style_runtime_font_face_table_version(f.runtime) != version, "environment change bumps the table version");
}

void ids_and_versions() {
    Fixture f;
    require(aether_style_runtime_font_face_count(f.runtime) == 0, "no faces");
    const auto v0 = aether_style_runtime_font_face_table_version(f.runtime);
    const auto h1 = f.add("@font-face{font-family:A;src:url(a.ttf)}");
    const auto v1 = aether_style_runtime_font_face_table_version(f.runtime);
    require(v1 != v0, "add bumps version");
    const auto a_id = f.faces().at(0).id;
    const auto h2 = f.add("@font-face{font-family:B;src:url(b.ttf)}");
    const auto v2 = aether_style_runtime_font_face_table_version(f.runtime);
    require(v2 != v1, "second add bumps version");
    auto faces = f.faces();
    require(faces.size() == 2 && faces[0].id == a_id && faces[1].id > a_id, "cascade order = source order, ids monotonic");
    const auto b_id = faces[1].id;
    f.state(b_id, 1);
    // Removing the first sheet must not renumber the second: ids stay stable, state is kept.
    require(aether_style_runtime_remove_stylesheet(f.runtime, h1) == AETHER_TRUE, "remove first sheet");
    faces = f.faces();
    require(faces.size() == 1 && faces[0].id == b_id && faces[0].family == "B" && faces[0].state == 1, "id and state stable after removal");
    require(aether_style_runtime_font_face_table_version(f.runtime) != v2, "removal bumps version");
    // New faces never reuse a removed id.
    f.add("@font-face{font-family:C;src:url(c.ttf)}");
    faces = f.faces();
    require(faces.size() == 2 && faces[1].family == "C" && faces[1].id > b_id && faces[1].id != a_id, "ids never reused");
    require(aether_style_runtime_remove_stylesheet(f.runtime, h2) == AETHER_TRUE, "remove second");
    require(f.faces().size() == 1, "one face left");
    // Layers: an engine-defaults face precedes an author face regardless of add order.
    Fixture g;
    g.add("@font-face{font-family:Author;src:url(author.ttf)}", 2);
    g.add("@font-face{font-family:Theme;src:url(theme.ttf)}", 1);
    require(g.faces().at(0).family == "Theme" && g.faces().at(1).family == "Author", "layer order");
    (void)h1;
}

// ---------------------------------------------------------------- selection
struct Cell { const char* faces; int expected[20]; };
// Chrome 125+ headless on Windows; see header comment. spec@file: font-weight descriptor, file weight.
const Cell kChrome[] = {
    {"400@400;900@900", {400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 900, 900, 900, 900, 900, 900, 900, 900, 400, 900}},
    {"300@300;400@400;700@700", {300, 300, 300, 300, 300, 300, 400, 400, 400, 400, 700, 700, 700, 700, 700, 700, 700, 700, 400, 700}},
    {"300@300;500@500", {300, 300, 300, 300, 300, 300, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500}},
    {"500@500", {500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500}},
    {"400@400", {400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400}},
    {"100@100;900@900", {100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 900, 900, 900, 900, 900, 900, 900, 900, 100, 900}},
    {"200@200", {200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200}},
    {"600@600", {600, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600}},
    {"400@400;500@500", {400, 400, 400, 400, 400, 400, 400, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 500, 400, 500}},
    {"300@300;600@600", {300, 300, 300, 300, 300, 300, 300, 300, 300, 300, 600, 600, 600, 600, 600, 600, 600, 600, 300, 600}},
    {"100@100;300@300;800@800", {100, 100, 100, 300, 300, 300, 300, 300, 300, 300, 800, 800, 800, 800, 800, 800, 800, 800, 300, 800}},
    {"300 500@300;700@700", {300, 300, 300, 300, 300, 300, 300, 300, 300, 300, 700, 700, 700, 700, 700, 700, 700, 700, 300, 700}},
    {"100 900@400", {400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400, 400}},
    {"400 600@600;200@200", {200, 200, 200, 200, 200, 200, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600, 600}},
    {"300 400@300;600 800@800", {300, 300, 300, 300, 300, 300, 300, 300, 300, 300, 800, 800, 800, 800, 800, 800, 800, 800, 300, 800}},
};
constexpr int kRequested[20] = {100, 200, 250, 300, 350, 399, 400, 401, 450, 500, 501, 550, 600, 650, 700, 800, 900, 1000, 400, 700};

void chrome_weight_matrix() {
    int cells = 0;
    for (const auto& cell : kChrome) {
        // Build the family "Fam" with one face per "spec@file" entry; src url = wt-<file>.ttf, all loaded.
        std::vector<std::shared_ptr<const aether::fontface::def_s>> defs;
        std::vector<aether::fontface::candidate_s> candidates;
        std::string spec = cell.faces;
        size_t pos = 0;
        int id = 0;
        while (pos <= spec.size()) {
            auto end = spec.find(';', pos);
            if (end == std::string::npos) end = spec.size();
            const auto item = spec.substr(pos, end - pos);
            const auto at = item.find('@');
            const auto def = aether::fontface::parse_font_face(
                "font-family:Fam;font-weight:" + item.substr(0, at) + ";src:url(wt-" + item.substr(at + 1) + ".ttf)");
            require(def != nullptr, "def " + item);
            defs.push_back(def);
            candidates.push_back({++id, def.get()});
            pos = end + 1;
        }
        for (int r = 0; r < 20; ++r) {
            const auto chosen = aether::fontface::select_face(candidates, "fAm", kRequested[r], 0);
            require(chosen != 0, "a face is chosen");
            const auto& url = defs[static_cast<size_t>(chosen - 1)]->srcs[0].value;
            const int file = std::atoi(url.c_str() + 3);
            require(file == cell.expected[r], std::string("set ") + cell.faces + " weight " + num(kRequested[r]) +
                    ": Chrome " + num(cell.expected[r]) + " engine " + num(file));
            ++cells;
        }
    }
    require(cells == 300, "300 cells compared");
}

void selection_rules() {
    using aether::fontface::select_face;
    auto make = [](std::vector<std::string> bodies) {
        struct Set { std::vector<std::shared_ptr<const aether::fontface::def_s>> defs; std::vector<aether::fontface::candidate_s> c; };
        Set set;
        int id = 0;
        for (const auto& b : bodies) {
            auto def = aether::fontface::parse_font_face(b);
            require(def != nullptr, "def " + b);
            set.defs.push_back(def);
            set.c.push_back({++id, def.get()});
        }
        return set;
    };
    // The proposal's numbers (Syn 400/900 and friends), through face ids.
    auto s = make({"font-family:Syn;font-weight:400;src:url(a.ttf)", "font-family:Syn;font-weight:900;src:url(b.ttf)"});
    require(select_face(s.c, "Syn", 400, 0) == 1 && select_face(s.c, "Syn", 900, 0) == 2 && select_face(s.c, "Syn", 550, 0) == 2 &&
            select_face(s.c, "Syn", 300, 0) == 1 && select_face(s.c, "Syn", 700, 0) == 2 && select_face(s.c, "Syn", 500, 0) == 1, "Syn 400/900");
    // Family matching ignores ASCII case and other families.
    require(select_face(s.c, "syn", 400, 0) == 1 && select_face(s.c, "SYN", 400, 0) == 1 && select_face(s.c, "Other", 400, 0) == 0, "family match");
    // Style: italic faces.
    auto st = make({"font-family:T;font-weight:400;src:url(n.ttf)", "font-family:T;font-weight:400;font-style:italic;src:url(i.ttf)"});
    require(select_face(st.c, "T", 400, 1) == 2 && select_face(st.c, "T", 400, 0) == 1 && select_face(st.c, "T", 400, 2) == 2, "italic vs normal");
    auto only = make({"font-family:T;font-weight:400;src:url(n.ttf)"});
    require(select_face(only.c, "T", 400, 1) == 1 && select_face(only.c, "T", 400, 2) == 1, "italic request falls back to normal");
    auto ital = make({"font-family:T;font-weight:700;font-style:italic;src:url(i.ttf)", "font-family:T;font-weight:400;src:url(n.ttf)"});
    require(select_face(ital.c, "T", 400, 1) == 1, "style outranks weight: italic 400 request picks the 700 italic face");
    require(select_face(ital.c, "T", 700, 0) == 2, "normal 700 request picks the 400 normal face");
    // Later duplicate wins (same family, weight and style).
    auto dup = make({"font-family:D;src:url(first.ttf)", "font-family:D;src:url(second.ttf)"});
    require(select_face(dup.c, "D", 400, 0) == 2, "later duplicate wins");
    require(select_face({}, "D", 400, 0) == 0, "no candidates");
}

// ---------------------------------------------------------------- used font family
const char* kSyn =
    "@font-face{font-family:Syn;font-weight:400;src:url(syn400.ttf)}"
    "@font-face{font-family:Syn;font-weight:900;src:url(syn900.ttf)}"
    "@font-face{font-family:Ic;font-weight:900;src:url(ic.ttf)}";

std::string token_for(uint32_t id) { return std::string(aether::fontface::kFaceTokenPrefix) + num(id); }

void used_family_with_faces() {
    Fixture f("<div id='a'></div><div id='b'></div><div id='c'></div><div id='p'><span id='k'>x</span></div>");
    f.add(std::string(kSyn) +
          "#a{font-family:Missing,Syn;font-weight:400}#b{font-family:Syn;font-weight:700}#c{font-family:Syn,Arial}"
          "#p{font-family:Syn;font-weight:400}#k{font-weight:700}");
    struct Probe { std::map<std::string, bool> installed; std::vector<std::string> asked;
        static aether_bool_t fn(const char* name, void* user) {
            auto* self = static_cast<Probe*>(user);
            self->asked.push_back(name);
            const auto it = self->installed.find(name);
            return it != self->installed.end() && it->second ? AETHER_TRUE : AETHER_FALSE;
        } } probe;

    // Nothing loaded, no probe: today's behaviour, nothing published for a first-family or exhausted list.
    auto r = f.resolve();
    require(r["a"].used.empty() && r["a"].family == "Missing", "no probe, first family not a face -> legacy: [" + r["a"].used + "]");
    require(r["b"].used.empty(), "Syn declared but not loaded, list exhausted -> legacy");
    require(r["c"].used == "Arial", "unloaded face is skipped, next family is used: [" + r["c"].used + "]");

    // Load both Syn faces; Missing is not installed (probe says no), Syn is a face.
    probe.installed = {{"Arial", true}};
    aether_style_runtime_set_font_probe(f.runtime, Probe::fn, &probe);
    const auto id400 = f.load("syn400.ttf");
    const auto id900 = f.load("syn900.ttf");
    r = f.resolve();
    require(r["a"].used == token_for(id400), "Missing,Syn at 400 -> 400 face: [" + r["a"].used + "]");
    require(r["a"].family == "Missing" && r["a"].weight == 400, "specified family and weight stay untouched");
    require(r["b"].used == token_for(id900), "Syn at 700 -> 900 face: [" + r["b"].used + "]");
    require(r["c"].used == token_for(id400), "Syn,Arial at 400 -> 400 face");
    // A child with its own weight re-selects, the inherited specified family and the parent's face stay.
    require(r["p"].used == token_for(id400), "parent 400 face");
    require(r["k"].used == token_for(id900) && r["k"].family == "Syn" && r["k"].weight == 700, "child 700 -> 900 face, specified values inherited");
    require(r["a"].impact != 0, "impact reported");
    bool asked_missing = false;
    for (const auto& n : probe.asked) asked_missing |= n == "Missing";
    require(asked_missing, "probe asked about the non-face family");

    // A failed face is never chosen; the walk continues with the next family.
    f.state(id900, 2);
    r = f.resolve();
    require(r["b"].used == token_for(id400), "failed 900 face -> only 400 face left (same family)");
    f.state(id400, 2);
    r = f.resolve();
    require(r["b"].used.empty(), "no loaded face, list exhausted -> legacy");
    require(r["c"].used == "Arial", "no loaded face -> Arial through the probe");
    // An element with no font-family list (UA default) is untouched.
    require(r.count("a") == 1, "elements resolved");
}

void used_family_probe_only() {
    Fixture f("<div id='a'></div><div id='b'></div><div id='c'></div>");
    f.add("#a{font-family:ui-monospace, Consolas, \"SF Mono\", monospace}#b{font-family:Missing, Other}#c{font-family:Arial}");
    // No probe: byte-identical legacy output (nothing published).
    auto r = f.resolve();
    for (const char* id : {"a", "b", "c"}) require(r[id].used.empty(), std::string("no probe, no faces: empty for ") + id);
    struct Probe { std::map<std::string, bool> installed; std::vector<std::string> asked;
        static aether_bool_t fn(const char* name, void* user) {
            auto* self = static_cast<Probe*>(user);
            self->asked.push_back(name);
            const auto it = self->installed.find(name);
            return it != self->installed.end() && it->second ? AETHER_TRUE : AETHER_FALSE;
        } } probe;
    probe.installed = {{"Consolas", true}, {"monospace", true}, {"Arial", true}};
    aether_style_runtime_set_font_probe(f.runtime, Probe::fn, &probe);
    r = f.resolve();
    require(r["a"].used == "Consolas", "ui-* asked and rejected, Consolas accepted: [" + r["a"].used + "]");
    require(probe.asked.size() >= 2 && probe.asked[0] == "ui-monospace" && probe.asked[1] == "Consolas", "generic keywords are asked too, in list order");
    require(r["b"].used.empty() || r["b"].used == "Missing", "nothing installed in b: [" + r["b"].used + "]");
    require(r["c"].used.empty(), "first family installed -> nothing to publish");
    // All false: the list's generic keyword is what the host maps.
    probe.installed.clear();
    aether_style_runtime_set_font_probe(f.runtime, Probe::fn, &probe);
    r = f.resolve();
    require(r["a"].used == "monospace", "all false -> generic keyword: [" + r["a"].used + "]");
    require(r["b"].used.empty(), "all false, no generic -> legacy first family");
    // Removing the probe restores the legacy output.
    aether_style_runtime_set_font_probe(f.runtime, nullptr, nullptr);
    r = f.resolve();
    for (const char* id : {"a", "b", "c"}) require(r[id].used.empty(), std::string("probe removed: empty for ") + id);
}

void byte_identical_without_faces() {
    const std::string body = "<div id='a'><span id='b'>t</span></div><p id='c'>x</p>";
    const std::string css = "body{font-family:'Segoe UI',sans-serif;font-weight:500}#a{font-family:Arial,monospace;font-size:20px}#b{font-weight:700}";
    Fixture plain(body), probed(body), other(body);
    plain.add(css);
    probed.add(css);
    other.add(css + "@font-face{font-family:Unused;src:url(u.ttf)}");
    struct Probe { static aether_bool_t yes(const char*, void*) { return AETHER_TRUE; } };
    aether_style_runtime_set_font_probe(probed.runtime, Probe::yes, nullptr);
    const auto a = plain.resolve();
    const auto b = probed.resolve();
    const auto c = other.resolve();
    require(a.size() == b.size() && a.size() == c.size() && a.size() >= 3, "same elements");
    for (const auto& [id, item] : a) {
        require(item.used.empty(), id + " empty used family");
        require(item.bytes == b.at(id).bytes, id + ": probe that accepts the first family -> identical flat style bytes");
        require(item.bytes == c.at(id).bytes, id + ": unrelated @font-face -> identical flat style bytes");
    }
}

void invalidation() {
    Fixture f;
    f.add(std::string(kSyn) + "#a{font-family:Syn}#b{font-family:Syn;font-weight:900}");
    auto r = f.resolve();
    require(r.size() >= 3 && r["a"].impact != 0, "first resolve is full");
    // Nothing changed: no impact.
    r = f.resolve();
    for (const auto& [id, item] : r) require(item.impact == 0, id + " unchanged resolve has no impact");
    // An unchanged state is a no-op and does not invalidate.
    const auto id400 = f.faces().at(0).id;
    f.state(id400, 1);
    r = f.resolve();
    for (const char* id : {"a", "b", "c"}) {
        require(r.count(id) == 1, std::string("element reported after set_state: ") + id);
        require((r[id].impact & AETHER_STYLE_IMPACT_LAYOUT) && (r[id].impact & AETHER_STYLE_IMPACT_TEXT_LAYOUT),
                std::string("set_state reports full impact for ") + id + ": " + num(r[id].impact));
    }
    require(r["a"].used == token_for(id400), "face used after set_state");
    require(aether_style_runtime_font_face_set_state(f.runtime, id400, 1) == AETHER_OK, "same state again");
    r = f.resolve();
    for (const auto& [id, item] : r) require(item.impact == 0, id + " idempotent set_state does not invalidate");
    // Replacing the probe invalidates like add_stylesheet.
    struct Probe { static aether_bool_t yes(const char*, void*) { return AETHER_TRUE; } };
    aether_style_runtime_set_font_probe(f.runtime, Probe::yes, nullptr);
    r = f.resolve();
    require(r["c"].impact & AETHER_STYLE_IMPACT_LAYOUT, "probe installation reports full impact");
    // Resetting a state to unavailable removes the face from use again.
    f.state(id400, 0);
    r = f.resolve();
    require(r["a"].used.empty() && (r["a"].impact & AETHER_STYLE_IMPACT_LAYOUT), "face unloaded again");
}

void transaction_candidate() {
    // The contextual (prepare/commit) path resolves in a private candidate that must carry the faces,
    // their states and the probe.
    Fixture f;
    f.add(std::string(kSyn) + "#a{font-family:Missing,Syn;font-weight:900}");
    struct Probe { static aether_bool_t no(const char*, void*) { return AETHER_FALSE; } };
    aether_style_runtime_set_font_probe(f.runtime, Probe::no, nullptr);
    const auto id900 = f.load("syn900.ttf");
    aether_style_transaction_t transaction = nullptr;
    require(aether_style_runtime_prepare_revision(f.runtime, reinterpret_cast<aether_node_t>(f.doc), &f.env, &transaction) == AETHER_OK, "prepare");
    aether_style_revision_t revision = nullptr;
    require(aether_style_runtime_commit_revision(f.runtime, transaction, &revision) == AETHER_OK, "commit");
    std::string used;
    const auto count = aether_style_revision_style_count(revision);
    for (int32_t i = 0; i < count; ++i) {
        aether_node_t node = nullptr;
        aether_computed_style_handle_t handle = nullptr;
        require(aether_style_revision_get_style(revision, i, &node, &handle, nullptr) == AETHER_OK, "revision style");
        char* id = aether_element_get_attribute(node, "id");
        if (id && std::strcmp(id, "a") == 0) {
            aether_computed_style_t style{};
            require(aether_computed_style_copy(handle, &style) == AETHER_OK, "copy");
            used = style.font_used_family;
            aether_computed_style_free(&style);
        }
        aether_string_free(id);
        aether_computed_style_handle_destroy(handle);
    }
    aether_style_transaction_destroy(transaction);
    aether_style_revision_destroy(revision);
    require(used == token_for(id900), "candidate resolved with faces: [" + used + "]");
    // A face load between prepare and commit invalidates the pending transaction (sheet epoch).
    aether_style_transaction_t stale = nullptr;
    require(aether_style_runtime_prepare_revision(f.runtime, reinterpret_cast<aether_node_t>(f.doc), &f.env, &stale) == AETHER_OK, "prepare 2");
    f.state(f.faces().at(0).id, 1);
    aether_style_revision_t none = nullptr;
    require(aether_style_runtime_commit_revision(f.runtime, stale, &none) != AETHER_OK, "stale transaction rejected after set_state");
    aether_style_transaction_destroy(stale);
}

void media_face_used() {
    Fixture f;
    f.add("@media (min-width:600px){@font-face{font-family:Wide;src:url(wide.ttf)}}#a{font-family:Wide,Arial}");
    // The host state belongs to the face id, so it survives the face leaving and re-entering the table.
    f.env.viewport_width = 400;
    f.resolve(true);
    require(f.faces().empty(), "inactive at 400px");
    uint32_t id = 0;
    f.env.viewport_width = 800;
    f.resolve(true);
    for (const auto& face : f.faces()) id = face.id;
    require(id != 0, "active at 800px");
    f.state(id, 1);
    auto r = f.resolve(true);
    require(r["a"].used == token_for(id), "media face loaded and active");
    f.env.viewport_width = 400;
    r = f.resolve(true);
    require(r["a"].used.empty() && r["a"].family == "Wide", "media face inactive again -> legacy: [" + r["a"].used + "]");
    f.env.viewport_width = 800;
    r = f.resolve(true);
    require(r["a"].used == token_for(id), "active again, state kept");
}

// BTN-FONT-FACE: Tailwind preflight flags every control with benign typography declarations
// (font-feature-settings, font-variation-settings). That must not lose the used face.
const char* kPreflightControls =
    "button,input,optgroup,select,textarea{font-family:inherit;font-feature-settings:inherit;font-variation-settings:inherit;"
    "font-size:100%;font-weight:inherit;line-height:inherit;letter-spacing:inherit;color:inherit;margin:0;padding:0}";

void used_family_controls() {
    Fixture f("<button id='k'>x<span id='s'>y</span></button><input id='i'><select id='e'></select><textarea id='t'></textarea>"
              "<optgroup id='o'></optgroup><span id='p'>z</span><button id='w' style='font-feature-settings:inherit'>a</button>"
              "<button id='x'>x<span id='xs'>y</span></button><button id='m'>m</button>");
    f.add(std::string(kSyn) + "body{font-family:Syn;font-weight:400}" + kPreflightControls +
          "#s{font-weight:700}#xs{font-weight:900}#m{word-spacing:2px;unicode-bidi:normal;font-stretch:condensed}");
    const auto id400 = f.load("syn400.ttf");
    const auto id900 = f.load("syn900.ttf");
    auto r = f.resolve();
    for (const char* id : {"k", "i", "e", "t", "o", "w", "p", "m"})
        require(r[id].used == token_for(id400), std::string("control ") + id + " keeps the 400 face: [" + r[id].used + "]");
    require(r["s"].used == token_for(id900) && r["s"].family == "Syn", "span 700 inside a button re-selects the 900 face: [" + r["s"].used + "]");
    require(r["xs"].used == token_for(id900), "span 900 inside a button: [" + r["xs"].used + "]");

    // A family-losing declaration (font shorthand is not understood) still publishes nothing.
    Fixture g("<button id='k'>x<span id='s'>y</span></button>");
    g.add(std::string(kSyn) + "body{font-family:Syn;font-weight:400}" + kPreflightControls + "#k{font:12px Arial}");
    g.load("syn400.ttf"); g.load("syn900.ttf");
    auto q = g.resolve();
    require(q["k"].used.empty(), "font shorthand loses the family: [" + q["k"].used + "]");
}

void used_family_html_flagged() {
    Fixture f("<div id='d'>x<span id='s'>y</span></div>");
    f.add(std::string(kSyn) + "html{font-family:Syn;font-weight:400;font-feature-settings:normal;font-variation-settings:normal}#s{font-weight:900}");
    const auto id400 = f.load("syn400.ttf");
    const auto id900 = f.load("syn900.ttf");
    auto r = f.resolve();
    require(r["d"].used == token_for(id400), "body-level div under a flagged html keeps the 400 face: [" + r["d"].used + "]");
    require(r["s"].used == token_for(id900), "span under it re-selects 900: [" + r["s"].used + "]");
}

void used_family_italic_through_controls() {
    Fixture f("<div id='d'><button id='k'>x<span id='s'>y</span></button></div><button id='n'>n<span id='ns'>y</span></button>");
    f.add(std::string(kSyn) + "@font-face{font-family:Syn;font-style:italic;font-weight:400;src:url(syn400i.ttf)}"
          "body{font-family:Syn;font-weight:400}#d{font-style:italic}" + kPreflightControls);
    f.load("syn400.ttf");
    const auto id900 = f.load("syn900.ttf");
    const auto idi = f.load("syn400i.ttf");
    auto r = f.resolve();
    require(r["k"].used == token_for(idi), "italic button gets the italic face: [" + r["k"].used + "]");
    require(r["s"].used == token_for(idi), "span inside an italic button keeps the italic face: [" + r["s"].used + "]");
    require(r["n"].used != token_for(idi) && !r["n"].used.empty(), "non-italic button does not get the italic face");
    (void)id900;
}
} // namespace

int main() {
    struct Case { const char* name; void (*fn)(); };
    const Case cases[] = {
        {"abi_shape", abi_shape}, {"table_basics", table_basics}, {"weight_descriptors", weight_descriptors},
        {"style_descriptors", style_descriptors}, {"dropped_rules", dropped_rules}, {"family_names", family_names},
        {"src_descriptors", src_descriptors}, {"unicode_range", unicode_range}, {"conditional_faces", conditional_faces},
        {"ids_and_versions", ids_and_versions}, {"chrome_weight_matrix", chrome_weight_matrix}, {"selection_rules", selection_rules},
        {"used_family_with_faces", used_family_with_faces}, {"used_family_probe_only", used_family_probe_only},
        {"byte_identical_without_faces", byte_identical_without_faces}, {"invalidation", invalidation},
        {"transaction_candidate", transaction_candidate}, {"media_face_used", media_face_used},
        {"used_family_controls", used_family_controls}, {"used_family_html_flagged", used_family_html_flagged},
        {"used_family_italic_through_controls", used_family_italic_through_controls},
    };
    int failed = 0;
    for (const auto& c : cases) {
        try { c.fn(); std::printf("ok   %s\n", c.name); }
        catch (const std::exception& e) { ++failed; std::printf("FAIL %s: %s\n", c.name, e.what()); }
    }
    return failed ? 1 : 0;
}
