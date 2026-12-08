// TT: text-transform on UTF-8 code points through the public layout ABI.
//  * synthetic advances (text_break_test_support.h: A=6 B=5 C=4 space=3, every other character 5): Chrome 159 numbers of
//    the synthetic aethersyn font for the mappings that produce ASCII text (sharp s, ligatures, long s, dotless i, Kelvin);
//  * twin tests: `text-transform:uppercase` on the source text lays out EXACTLY like the pre-transformed text (line boxes,
//    wrapping, ellipsis, letter-spacing clusters, inline element boundaries, white-space:pre);
//  * Arial advances (2048 units/em, data/arial_advances.inc; Chrome 159 sums exactly these for the strings below):
//    `Iniciar sesion` uppercase at 16px is 123.578125 wide (Chrome), 109.484375 at 12px with letter-spacing .1em.
//    Before TT the engine left the accented letter lowercase (o acute 1139 instead of O acute 1593 units: 120.03 px).
#include "text_break_test_support.h"

#include <cstring>
#include <map>

using namespace tbt;

static int failures = 0;
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }
static std::string num(float v) { char b[48]; std::snprintf(b, sizeof b, "%.4f", v); return b; }
static void expect_near(float got, float want, const std::string& what, float tol = .02f) {
    expect(near(got, want, tol), what + ": " + num(got) + " != " + num(want));
}

static float width_of(const std::string& style, const std::string& text) {
    fixture f("#p{display:inline-block;white-space:nowrap;" + style + "}", "<div id=p>" + text + "</div>");
    REQUIRE(f.status == AETHER_OK);
    return f.rect("p").width;
}

static void synthetic_rows() {
    // Chrome 159, synthetic font, 10px (work/TT/proposal.md section 4).
    expect_near(width_of("text-transform:uppercase", "\xC3\x9F"), 10, "sharp s => SS");
    expect_near(width_of("text-transform:uppercase", "stra\xC3\x9F" "e"), 36, "strasse => STRASSE");
    expect_near(width_of("text-transform:uppercase", u8({0xFB01, 0xFB02, 0xFB03, 0xFB04, 0xFB05, 0xFB06})), 70, "ligatures => FIFLFFIFFLSTST");
    expect_near(width_of("text-transform:uppercase", u8({0x17F, 0x131})), 10, "long s + dotless i => SI");
    expect_near(width_of("text-transform:uppercase", "abc\xC3\x9F"), 25, "abcSS");
    expect_near(width_of("text-transform:lowercase", u8({0x212A}) + " ABC"), 23, "Kelvin sign + ABC lowercase => k abc");
    expect_near(width_of("text-transform:capitalize", "\xC3\x9F \xC3\x9F" "ab"), 33, "capitalize: Ss Ssab");
    // letter-spacing counts clusters of the TRANSFORMED text (Chrome: 14 and 21).
    expect_near(width_of("text-transform:uppercase;letter-spacing:2px", "\xC3\x9F"), 14, "SS + 2 clusters x 2px");
    expect_near(width_of("text-transform:uppercase;letter-spacing:2px", u8({0xFB03})), 21, "FFI + 3 clusters x 2px");
    // accented letters without a length change keep their advance in the synthetic font (every non-ASCII base is 5).
    expect_near(width_of("text-transform:uppercase", "sesi\xC3\xB3n"), 30, "sesion uppercase");
    expect_near(width_of("", "SESI\xC3\x93N"), 30, "twin");
}

static std::vector<std::string> texts(fixture& f, const char* id) {
    std::vector<std::string> out;
    for (const auto& l : f.lines(id)) out.push_back(l.text);
    return out;
}
static std::string show(const std::vector<std::string>& v) { std::string s; for (const auto& x : v) s += "[" + x + "]"; return s; }

// Source text with the transform vs the transformed text without it: same fragments, same geometry.
static void twin(const std::string& css, const std::string& source, const std::string& transformed, const std::string& what, int width) {
    const std::string box = "#p{width:" + std::to_string(width) + "px;" + css + "}";
    fixture a(box + "#p{text-transform:uppercase}", "<div id=p>" + source + "</div>");
    fixture b(box, "<div id=p>" + transformed + "</div>");
    REQUIRE(a.status == AETHER_OK && b.status == AETHER_OK);
    const auto fa = a.fragments("p"), fb = b.fragments("p");
    bool same = fa.size() == fb.size();
    for (size_t i = 0; same && i < fa.size(); ++i)
        same = fa[i].text == fb[i].text && near(fa[i].x, fb[i].x) && near(fa[i].y, fb[i].y) && near(fa[i].w, fb[i].w);
    expect(same, what + " @" + std::to_string(width) + ": " + show(texts(a, "p")) + " vs " + show(texts(b, "p")));
    expect_near(a.rect("p").height, b.rect("p").height, what + " height @" + std::to_string(width));
}

static void twins() {
    const struct { const char* source; const char* transformed; } rows[] = {
        {"stra\xC3\x9F" "e", "STRASSE"},
        {"abc\xC3\x9F abc", "ABCSS ABC"},
        {"\xEF\xAC\x81nal \xEF\xAC\x83" "ce", "FINAL FFICE"},
        {"iniciar sesi\xC3\xB3n", "INICIAR SESI\xC3\x93N"},
        {"contrase\xC3\xB1" "a nueva \xC3\xBAltima", "CONTRASE\xC3\x91" "A NUEVA \xC3\x9ALTIMA"},
        {"\xC5\xBF\xC4\xB1 \xC7\x86 \xC3\xA1", "SI \xC7\x84 \xC3\x81"},
    };
    for (const auto& r : rows) {
        for (int w : {24, 26, 30, 43, 50, 100}) {
            twin("", r.source, r.transformed, std::string("wrap ") + r.transformed, w);
            twin("letter-spacing:1px", r.source, r.transformed, std::string("ls ") + r.transformed, w);
            twin("overflow:hidden;white-space:nowrap;text-overflow:ellipsis", r.source, r.transformed, std::string("ellipsis ") + r.transformed, w);
            twin("overflow-wrap:anywhere", r.source, r.transformed, std::string("anywhere ") + r.transformed, w);
        }
    }
    twin("white-space:pre", "\xC3\x9F\n\xC3\x9F  b", "SS\nSS  B", "pre", 100);
    twin("white-space:pre-wrap", "\xC3\x9F\n\xC3\x9F  b", "SS\nSS  B", "pre-wrap", 12);
    twin("white-space:pre-line", "\xC3\x9F\n\xC3\x9F  b", "SS\nSS  B", "pre-line", 100);
    // uppercase across inline elements: each text node transforms on its own.
    {
        fixture f("#p{text-transform:uppercase}", "<div id=p>\xC3\x9F<span>\xC3\xA9</span><b>\xEF\xAC\x83</b></div>");
        std::string joined;
        for (const auto& fr : f.fragments("p")) joined += fr.text + "|";
        expect(joined == "SS|\xC3\x89|FFI|", "uppercase across inline elements: " + joined);
    }
    // capitalize: a new word starts at whitespace only (engine rule, TT-2 will use ICU segmentation); the first code
    // point is titlecased, also at the start of the next inline element after a space.
    {
        fixture f("#p{text-transform:capitalize}", "<div id=p>\xC3\xA9" "clair <span>\xC3\xB1" "andu \xC3\x9F" "x</span></div>");
        std::string joined;
        for (const auto& fr : f.fragments("p")) joined += fr.text;
        expect(joined == "\xC3\x89" "clair \xC3\x91" "andu Ssx", "capitalize across inline: " + joined);
    }
}

// ---- Arial advances ---------------------------------------------------------------------------------------------
static const uint16_t arial_table[][2] =
#include "data/arial_advances.inc"
;
static float arial_advance(uint32_t cp) {
    static std::map<uint32_t, float> table;
    if (table.empty()) for (const auto& row : arial_table) table[row[0]] = row[1];
    const auto it = table.find(cp);
    REQUIRE(it != table.end());
    return it->second;
}
static aether_text_metrics_t arial_host(const char* text, const aether_computed_style_t* style, float used, float, void*) {
    const std::string s = text ? text : "";
    const float size = style && style->font_size > 0.f ? style->font_size : 16.f;
    float units = 0.f;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = c; size_t n = 1;
        if (c >= 0xE0) { cp = c & 15; n = 3; } else if (c >= 0xC0) { cp = c & 31; n = 2; }
        for (size_t k = 1; k < n && i + k < s.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        units += arial_advance(cp);
        i += n;
    }
    const float height = used > 0.f ? used : size * 1.15f;
    return {units * size / 2048.f, height, height * 0.8f};
}
static float arial_width(const std::string& css, const std::string& text) {
    fixture f("*{font-size:16px}#p{display:inline-block;white-space:nowrap;" + css + "}", "<div id=p>" + text + "</div>", 800.f, 600.f, arial_host);
    REQUIRE(f.status == AETHER_OK);
    return f.rect("p").width;
}
static void arial_rows() {
    // Chrome 159, Arial 16px, text-transform:uppercase (work/TT/proposal.md section 4; strings of the Spanish pages).
    const struct { const char* source; float width; } rows[] = {
        {"Iniciar sesi\xC3\xB3n", 123.578125f}, {"Versi\xC3\xB3n", 72.015625f}, {"Contrase\xC3\xB1" "a", 111.125f},
        {"\xC3\x8Dndice publicado", 151.140625f}, {"En l\xC3\xADnea", 72.921875f}, {"Cambiar contrase\xC3\xB1" "a", 188.46875f},
        {"2 m\xC3\xB3" "dulos / 2 cargados", 212.5f}, {"1 sesi\xC3\xB3n", 73.8125f},
    };
    for (const auto& r : rows) {
        const float got = arial_width("text-transform:uppercase", r.source);
        expect_near(got, r.width, std::string("Arial 16px uppercase ") + r.source, .02f);
    }
    // The same string with the pre-TT behaviour (accented letter left lowercase) was 3.5 px too narrow.
    const float pre_tt = arial_width("", "INICIAR SESI\xC3\xB3N");
    expect(123.578125f - pre_tt > 3.4f, "pre-TT width differs by the O acute vs o acute advance: " + num(pre_tt));
    // Arial 12px, letter-spacing .1em: 14 clusters of the transformed text (Chrome 109.484375).
    {
        fixture f("*{font-size:12px}#p{display:inline-block;white-space:nowrap;letter-spacing:.1em;text-transform:uppercase}",
                  "<div id=p>Iniciar sesi\xC3\xB3n</div>", 800.f, 600.f, arial_host);
        expect_near(f.rect("p").width, 109.484375f, "Arial 12px .1em INICIAR SESION", .02f);
    }
}

int main() {
    synthetic_rows();
    twins();
    arial_rows();
    if (failures) { std::fprintf(stderr, "%d failures\n", failures); return 1; }
    std::printf("text-transform-layout failures=0\n");
    return 0;
}
