// P0-06 shared harness for the layout / intrinsic tests: a host measurer with exact integer advances (so every
// expected number is host independent) and a fixture that exposes the text fragments of a container line by line.
// Advances at font:10px/12px: A=6, B=5, C=4, space=3, any other ASCII 5; a non-ASCII base code point 5, combining
// marks / ZWJ / variation selectors / tags 0. Chrome 159 measurements of the same synthetic font (aethersyn-400.ttf).
// P0-06b adds the advances of aethersyn-lb-400.ttf for the code points its rows use (see advance_of).
#pragma once
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include <aether/aether_contextual_layout.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define REQUIRE(condition) do { if (!(condition)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); std::abort(); } } while (false)

namespace tbt {

inline std::vector<std::string>& host_log() { static std::vector<std::string> log; return log; }
inline bool& host_logging() { static bool on = false; return on; }

// P0-06b tests switch this on: the advances of aethersyn-lb-400.ttf (em dash / CJK 10, NBSP 3, ZWSP 0). Off, every non-ASCII base is 5
// as before (the P0-06 rows use CJK clusters with 5px advances).
inline bool& lb_advances() { static bool on = false; return on; }

inline float advance_of(uint32_t cp) {
    if (cp == 0x200D || cp == 0xFE0F || (cp >= 0x0300 && cp <= 0x036F)) return 0.f;
    // P0-06b (aethersyn-lb-400.ttf): em dash and CJK / kana / Hangul / fullwidth forms are 10, NBSP 3, ZWSP / WJ / BOM 0.
    if (lb_advances() && (cp == 0x200B || cp == 0x2060 || cp == 0xFEFF)) return 0.f;
    if (lb_advances() && (cp == 0xA0 || cp == 0x2007 || cp == 0x202F)) return 3.f;
    if (lb_advances() && (cp == 0x2014 || cp == 0x2015 || (cp >= 0x3000 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xFF00 && cp <= 0xFFEF))) return 10.f;
    if (cp == 'A') return 6.f;
    if (cp == 'B') return 5.f;
    if (cp == 'C') return 4.f;
    if (cp == ' ') return 3.f;
    return 5.f;
}
inline float text_width(const std::string& s) {
    float width = 0.f;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = c; size_t n = 1;
        if (c >= 0xF0) { cp = c & 7; n = 4; } else if (c >= 0xE0) { cp = c & 15; n = 3; } else if (c >= 0xC0) { cp = c & 31; n = 2; }
        for (size_t k = 1; k < n && i + k < s.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        width += advance_of(cp);
        i += n;
    }
    return width;
}
inline aether_text_metrics_t host(const char* text, const aether_computed_style_t* style, float used, float, void*) {
    const std::string s = text ? text : "";
    // P0-07: advances scale with font-size/10 (every P0-06 row is 10px, so scale == 1 there; heights stay put).
    const float scale = style && style->font_size > 0.f ? style->font_size / 10.f : 1.f;
    if (host_logging()) host_log().push_back(s);
    const float height = used > 0.f ? used : 12.f;
    const float baseline = std::floor((height - 12.f) / 2.f) + 9.f;
    return {text_width(s) * scale, height, baseline};
}
inline std::string u8(std::initializer_list<uint32_t> cps) {
    std::string out;
    for (uint32_t cp : cps) {
        if (cp < 0x80) out += char(cp);
        else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
        else { out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 0x3F)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
    }
    return out;
}
inline std::string rep(const std::string& s, int n) { std::string out; for (int i = 0; i < n; ++i) out += s; return out; }

struct frag { std::string text; float x, y, w, h; };
struct line { std::string text; float x, y, w; };

struct fixture {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t map{};
    aether_layout_engine_t engine{}; aether_layout_result_t layout{};
    aether_status_t status{};
    // `css` is appended to the base sheet; `body_html` is the whole body. Text boxes are laid out in block #p.
    fixture(const std::string& css, const std::string& body_html, float viewport_width = 800.f, float viewport_height = 600.f,
            aether_text_measurer_contextual_fn measurer = host) {
        REQUIRE(aether_doc_create(&doc) == AETHER_OK);
        const auto html = std::string("<!doctype html><html><body>") + body_html + "</body></html>";
        REQUIRE(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK);
        aether_style_runtime_options_t options{};
        aether_style_environment_t environment{viewport_width, viewport_height, 1, 16, 0, 0, 0};
        REQUIRE(aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime) == AETHER_OK);
        int64_t sheet;
        const auto source = std::string("*{display:block;margin:0;padding:0}html,body{font-family:Arial;font-size:10px;line-height:12px}span,b,i{display:inline}") + css;
        REQUIRE(aether_style_runtime_add_stylesheet(runtime, source.c_str(), 0, "p006", &sheet, nullptr) == AETHER_OK);
        aether_style_update_t* updates{};
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        REQUIRE(count >= 0); aether_style_updates_free(updates, count);
        aether_style_revision_t revision{};
        REQUIRE(aether_style_runtime_retain_revision(runtime, &revision) == AETHER_OK);
        REQUIRE(aether_style_revision_create_map(revision, &map) == AETHER_OK);
        aether_style_revision_destroy(revision);
        REQUIRE(aether_layout_create(nullptr, nullptr, &engine) == AETHER_OK);
        aether_layout_set_contextual_text_measurer(engine, measurer, nullptr);
        status = aether_layout_layout(engine, doc, map, viewport_width, viewport_height, nullptr, nullptr, &layout);
    }
    ~fixture() {
        if (layout) aether_layout_result_destroy(layout);
        aether_layout_destroy(engine); aether_style_map_destroy(map); aether_style_runtime_destroy(runtime); aether_doc_destroy(doc);
    }
    aether_layout_box_t box(const char* id) {
        auto node = aether_doc_get_element_by_id(doc, id);
        auto b = node ? aether_layout_result_find_primary_box(layout, node) : nullptr;
        if (!b) { std::fprintf(stderr, "missing box #%s\n", id); std::abort(); }
        return b;
    }
    aether_rectf rect(const char* id) { return aether_layout_box_get_border_box(box(id)); }
    // Every text fragment below box `id` in tree order.
    std::vector<frag> fragments(const char* id) {
        std::vector<frag> out;
        collect(box(id), out);
        return out;
    }
    static void collect(aether_layout_box_t b, std::vector<frag>& out) {
        for (int i = 0; i < aether_layout_box_get_child_count(b); ++i) {
            auto child = aether_layout_box_get_child(b, i);
            char* text = aether_layout_box_get_text(child);
            const bool is_text = text && *text;
            if (is_text) {
                const auto r = aether_layout_box_get_content_box(child);
                out.push_back({text, r.x, r.y, r.width, r.height});
            } else collect(child, out);
            aether_string_free(text);
        }
    }
    // Fragments grouped by line (equal y). `trim` drops trailing space-only fragments of a line (soft wrapped lines).
    std::vector<line> lines(const char* id, bool trim = true) {
        std::vector<line> out;
        const float origin_x = rect(id).x, origin_y = rect(id).y;
        std::vector<frag> fr = fragments(id);
        size_t i = 0;
        while (i < fr.size()) {
            size_t j = i;
            while (j < fr.size() && std::fabs(fr[j].y - fr[i].y) < 0.01f) ++j;
            size_t end = j;
            while (trim && end > i + 1 && fr[end - 1].text.find_first_not_of(' ') == std::string::npos) --end;
            line l{"", fr[i].x - origin_x, fr[i].y - origin_y, 0.f};
            for (size_t k = i; k < end; ++k) { l.text += fr[k].text; l.w += fr[k].w; }
            out.push_back(l);
            i = j;
        }
        return out;
    }
};

inline bool near(float a, float b, float tol = .05f) { return std::fabs(a - b) <= tol; }

} // namespace tbt
