// Ciclo 08: opacity en la sesión B0 (§4.2 del plan).
// Espejo de O1–O8 del ciclo 07, con la sesión B0SourceSession directa (C++),
// render con render_a8 + masks() (patrón test_b0_gradient.cpp, ciclo 06).
// Sin fixtures de imagen: la opacidad es procedural; el gradiente de B-O6
// es procedural. Píxeles BGRA, byte-exacto (1 LSB es defecto, no tolerancia).
// Uso: test [DejaVuSans.ttf] [DejaVuSans-Bold.ttf]. Viewport: 200x100;
// div .box en (0,0,100,40) salvo B-O5/B-O11. Cuerpo blanco (Q4).
#ifdef NDEBUG
#error Assertions required
#endif
#include "../src/rendering/html_ltr/b0_source_session.h"
#include "../src/rendering/software/software_renderer.h"
#include <aether/aether.h>
#include <aether/aether_b0_source.h>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>
namespace s = aether::rendering::software;
using namespace aether::rendering;
using namespace aether::rendering::html_ltr;

static std::vector<unsigned char> read_file(const char* path) {
    std::ifstream f(path, std::ios::binary);
    assert(f);
    return {std::istreambuf_iterator<char>(f), {}};
}
static std::string page(const std::string& box_css, const std::string& body_extra = "") {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 opacity</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block;background-color:#ffffff;" +
           body_extra +
           "}"
           ".box{display:block;" +
           box_css +
           "}</style></head><body><div class=\"box\"></div></body></html>";
}
static std::string page_with_inner(const std::string& box_css, const std::string& inner) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 opacity</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block;background-color:#ffffff}"
           ".box{display:block;" +
           box_css +
           "}</style></head><body><div class=\"box\">" +
           inner +
           "</div></body></html>";
}
static std::string levels_page(int levels) {
    std::string h = "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
                    "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
                    "<title>b0 opacity levels</title><style>"
                    "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
                    "color:#202020;white-space:nowrap}"
                    "body{display:block;background-color:#ffffff}"
                    "</style></head><body>";
    for (int k = 0; k < levels; ++k) h += "<div style=\"opacity:.5\">";
    h += "<div style=\"background-color:#ff0000;width:100px;padding-top:20px;padding-bottom:20px\"></div>";
    for (int k = 0; k < levels; ++k) h += "</div>";
    h += "</body></html>";
    return h;
}
static std::string input_page() {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 opacity input</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block;background-color:#ffffff}"
           "</style></head><body><input type=\"text\" style=\"width:100px;padding-top:20px;padding-bottom:20px;background-color:#ff0000;opacity:.5\"></body></html>";
}
static std::string html_opacity_page() {
    return "<!doctype html><html lang=\"es\" style=\"opacity:.5\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 opacity html</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block;background-color:#ffffff}"
           ".box{display:block;width:100px;padding-top:20px;padding-bottom:20px;background-color:#ff0000}"
           "</style></head><body><div class=\"box\"></div></body></html>";
}
struct Rendered {
    std::vector<uint8_t> pixels;
    uint64_t sequence = 0;
};
static Rendered render_session(B0SourceSession& session) {
    const auto& frame = session.prepare();
    FrameStore store;
    assert(store.resize({200, 100, 1}) == FrameStatus::ok);
    auto result = s::render_a8(store, frame, session.masks(), nullptr);
    assert(result.status == s::Status::ok);
    std::optional<Frame> f;
    assert(store.copy_confirmed(f) == FrameStatus::ok && f);
    return {f->pixels, f->sequence};
}
static void expect_pixel(const std::vector<uint8_t>& pixels, int x, int y, uint8_t b, uint8_t g, uint8_t r,
                         uint8_t a) {
    const auto* p = pixels.data() + (std::size_t(y) * 200 + std::size_t(x)) * 4;
    assert(p[0] == b && p[1] == g && p[2] == r && p[3] == a);
}
static void expect_b0_error(const std::string& html, const std::vector<unsigned char>& regular,
                            const std::vector<unsigned char>& bold, aether_status_t status, uint32_t stage,
                            uint32_t reason) {
    B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
    bool thrown = false;
    try {
        (void)session.prepare();
    } catch (const B0SourceError& e) {
        thrown = true;
        assert(e.status == status);
        assert(e.stage == stage);
        assert(e.reason == reason);
    }
    assert(thrown);
}

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto regular = read_file(argv[1]);
    const auto bold = read_file(argv[2]);
    const std::string box = "width:100px;padding-top:20px;padding-bottom:20px;";

    // B-O1: div rojo .5 sobre blanco -> píxeles de O1 (ciclo 07).
    {
        B0SourceSession session(page(box + "background-color:#ff0000;opacity:.5"), regular, bold,
                                Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 50, 20, 127, 127, 255, 255);
        expect_pixel(rendered.pixels, 0, 0, 127, 127, 255, 255);
        expect_pixel(rendered.pixels, 150, 50, 255, 255, 255, 255);
    }
    // B-O2: anidados .5/.5, verde #00ff00 (0,255,0), NO la keyword `green`
    // (#008000, trampa del ciclo 06). Verde 50x20 en (0,20).
    {
        B0SourceSession session(page_with_inner(
                                    box + "background-color:#ff0000;opacity:.5",
                                    "<div style=\"background-color:#00ff00;opacity:.5;width:50px;padding-top:10px;padding-bottom:10px\"></div>"),
                                regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 25, 30, 127, 191, 191, 255);
        expect_pixel(rendered.pixels, 75, 20, 127, 127, 255, 255);
    }
    // B-O3: opacity:0 -> invisible, blanco.
    {
        B0SourceSession session(page(box + "background-color:#ff0000;opacity:0"), regular, bold,
                                Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 50, 20, 255, 255, 255, 255);
    }
    // B-O4: opacity:1 identico a sin opacity (frames byte-identicos).
    {
        B0SourceSession no_opacity(page(box + "background-color:#ff0000"), regular, bold,
                                   Viewport{200, 100, 1});
        auto a = render_session(no_opacity);
        B0SourceSession one(page(box + "background-color:#ff0000;opacity:1"), regular, bold,
                            Viewport{200, 100, 1});
        auto b = render_session(one);
        assert(a.pixels == b.pixels);
        expect_pixel(b.pixels, 50, 20, 0, 0, 255, 255);
    }
    // B-O5: 8 niveles OK (254,254,255,255); 9 niveles -> -11/8/2.
    {
        B0SourceSession session(levels_page(8), regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 50, 20, 254, 254, 255, 255);
    }
    expect_b0_error(levels_page(9), regular, bold, AETHER_ERROR_LIMIT_EXCEEDED,
                    AETHER_B0_STAGE_PREPARATION, AETHER_B0_REASON_LIMIT);
    // B-O6: gradiente + opacity .5 -> centro (192,127,190,255), t=0,505
    // (igual que K8 del ciclo 07; la asimetria de 1 LSB es la interpolacion).
    {
        B0SourceSession session(page(box + "background-image:linear-gradient(in srgb 90deg, red, blue);background-repeat:no-repeat;opacity:.5"),
                                regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 50, 20, 192, 127, 190, 255);
    }
    // B-O7: texto <p> dentro del grupo -> escaneo de glifo #202020 a .5
    // (143,143,143,255), patron O6 del ciclo 07.
    {
        B0SourceSession session(page_with_inner(box + "background-color:#ff0000;opacity:.5",
                                                "<p>Correo electrónico</p>"),
                                regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        bool found = false;
        for (std::size_t i = 0; i + 3 < rendered.pixels.size(); i += 4)
            if (rendered.pixels[i] == 143 && rendered.pixels[i + 1] == 143 &&
                rendered.pixels[i + 2] == 143 && rendered.pixels[i + 3] == 255) {
                found = true;
                break;
            }
        assert(found);
    }
    // B-O8: input type="text" rojo .5 (valor derivado de P-INPUT, §2.3;
    // C lo verifica por ejecucion).
    {
        B0SourceSession session(input_page(), regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 50, 20, 127, 127, 255, 255);
        expect_pixel(rendered.pixels, 5, 5, 127, 127, 255, 255);
    }
    // B-O9: body y html con opacity -> -10/4/3 (reglas del Cambio 2b).
    expect_b0_error(page(box + "background-color:#ff0000", "opacity:.5"), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED);
    expect_b0_error(html_opacity_page(), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE,
                    AETHER_B0_REASON_UNSUPPORTED);
    // B-O10: 14 admitidos (espejo exacto de G8, Q1 CLAMP) con su pixel
    // (50,20) cada uno.
    {
        struct Case {
            const char* value;
            uint8_t b, g, r, a;
        };
        const Case admitted[] = {
            {"1", 0, 0, 255, 255},     {"2", 0, 0, 255, 255},
            {".5", 127, 127, 255, 255}, {"0.5", 127, 127, 255, 255},
            {"50%", 127, 127, 255, 255}, {"150%", 0, 0, 255, 255},
            {"-1", 255, 255, 255, 255}, {"-50%", 255, 255, 255, 255},
            {"+.5", 127, 127, 255, 255}, {"5e-1", 127, 127, 255, 255},
            {"1e-999", 255, 255, 255, 255}, {"0", 255, 255, 255, 255},
            {"0%", 255, 255, 255, 255}, {"100%", 0, 0, 255, 255},
        };
        for (const auto& c : admitted) {
            B0SourceSession session(page(box + "background-color:#ff0000;opacity:" + c.value), regular,
                                    bold, Viewport{200, 100, 1});
            auto rendered = render_session(session);
            assert(rendered.sequence == 1);
            expect_pixel(rendered.pixels, 50, 20, c.b, c.g, c.r, c.a);
        }
    }
    // B-O10: 12 rechazados -> -10/3/4 (todos en la puerta, §2.6).
    {
        const char* rejected[] = {"inherit", "initial", "unset", "NaN", "inf", "1e999",
                                  "calc(.5)", ".5 .5",   "50 %",  "5.",  ".5px", "50px"};
        for (const auto* v : rejected)
            expect_b0_error(page(box + "background-color:#ff0000;opacity:" + v), regular, bold,
                            AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    }
    // B-O10: valor vacio -> -10/3/4 (la puerta no encuentra token).
    expect_b0_error(page(box + "background-color:#ff0000;opacity:"), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    // B-O11: .box vacio sin padding ni ancho (area cero) -> rc=0, blanco
    // (comportamiento heredado del builder compartido, Cambio 6 del ciclo 03).
    {
        B0SourceSession session(page("opacity:.5"), regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 0, 0, 255, 255, 255, 255);
    }
    std::cout << "b0 opacity B-O1-B-O11 PASS\n";
    return 0;
}
